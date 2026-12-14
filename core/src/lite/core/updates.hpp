// Software updates, as Standard's (the main project's core/companion/updates.py, docs/32-updates.md): the device
// looks for an update twice a day at its update address (a latest.json naming the version and its file), downloads it
// to the card, and installs it at night or when the owner asks; or the owner gives it an update file. An update must
// be signed with the maker's key: a tar holding manifest.json, manifest.sig (the maker's Ed25519 signature of the
// manifest) and, on Lite, firmware.bin (the new firmware), the manifest naming the firmware's SHA-256 and the product,
// so a signed manifest vouches for every byte and one kind of device refuses another's updates. The key is the one
// Standard's updates are signed with (shared/device/config/update-key.pem); Lite's product is "companion-lite".
//
// Installing is the board's (an Installer): the firmware is written into the slot not running (the board has two),
// which it then starts from. The new version is kept once it has started properly; if it stops before that, the
// board's start-up goes back to the version before by itself, and the page says so.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/net.hpp"
#include "lite/json.hpp"

namespace lite::core::updates {

inline constexpr const char* kProduct = "companion-lite";
// Where Lite's updates are published (Standard's Raspberry Pi device's are at seafire220/update-repo, a TV box's at
// update-repo-tv): the latest release's latest.json. Until the first is published GitHub answers 404: up to date.
inline constexpr const char* kAddress =
    "https://github.com/seafire220/update-repo-lite/releases/latest/download/latest.json";
inline constexpr size_t kMaxUpdate = 8u << 20;   // bytes in one update file (a firmware slot holds 7.5 MB)
inline constexpr size_t kMaxManifest = 64 * 1024;
inline constexpr double kCheckEvery = 12 * 3600;   // Standard's UPDATE_CHECK_EVERY

// Standard's version_key and newer: "2026.11.21.2" as numbers to compare, trailing zeros dropped; anything that is
// not a number counts as 0 ("0" is a development copy, older than every release).
std::vector<long long> version_key(std::string_view version);
bool newer(std::string_view version, std::string_view than);

// The 32 bytes of an Ed25519 public key in PEM (SubjectPublicKeyInfo, as OpenSSL and Standard's ed25519.py write it);
// false when it is not one.
bool public_key(std::string_view pem, std::array<uint8_t, 32>& out);
// Whether `signature` is the key's Ed25519 signature of `message` (TweetNaCl, third_party/tweetnacl).
bool verify(std::string_view message, std::string_view signature, const std::array<uint8_t, 32>& key);
// The version an ESP-IDF firmware image says it is (its app description, 32 bytes in), from its first 80 bytes or
// more; "" when it is not such an image.
std::string firmware_version(std::string_view image_start);

// An update file that passed: its version, notes and size, and where the firmware lies in it.
struct Checked {
    std::string version, notes;
    size_t size = 0, firmware_offset = 0, firmware_size = 0;
};
// Standard's read_update, for Lite's files: signed by the key, for this product, newer than `installed`, holding only
// what an update holds, the firmware the one the signed manifest names (and saying it is that version). False, with
// why in Standard's words. No key: nothing is signed by the maker.
bool read_update(const std::string& path, const std::array<uint8_t, 32>* key, std::string_view installed, Checked& out,
                 std::string& why);

// The board's side: its two firmware slots.
class Installer {
public:
    virtual ~Installer() = default;
    // Write the firmware (`size` bytes from `offset` in the file at `path`) into the slot not running, and start from
    // it next time.
    virtual bool install(const std::string& path, size_t offset, size_t size, std::string& why) = 0;
    // The version in the other slot, if it holds one that can start ("" if none).
    virtual std::string other() = 0;
    // Start from the other slot next time.
    virtual bool go_back(std::string& why) = 0;
    // This version started properly: keep it. (Until then, the board's start-up would go back to the other slot.)
    virtual void keep() = 0;
};

// The device's side of updates (Standard's Updates), keeping its files in `folder` (data/updates): state.json (when it
// last looked, what it found, what is ready, the last problem), status.json (what installing last did, which Standard's
// installer writes) and the update waiting to be installed.
class Updates {
public:
    // `version`: this firmware's ("0": a development copy); `address`: latest.json's ("" none); `key`: the maker's
    // public key, PEM (none, or not a key: nothing can be installed); `installer`: the board's (none on a computer).
    Updates(std::string folder, std::string version, std::string address, std::string_view key, Net* net,
            Installer* installer);

    const std::string& folder() const { return folder_; }
    const std::string& version() const { return version_; }
    bool can_update() const { return has_key_ && installer_ != nullptr; }
    bool online() const { return can_update() && !address_.empty() && net_ != nullptr; }

    // Standard's status: {"version", "can_update", "online", "checked", "found", "ready", "error", "installer",
    // "previous"}, and the version that would be gone back to ("previous_version").
    json::Value status();
    // Ask the update address for the latest version: what was found, or null when up to date. False, with why.
    bool check(double now, json::Value& found, std::string& why, const std::atomic<bool>& stop);
    // Fetch what was found and check it: then it is ready to install.
    bool download(const json::Value& found, const std::atomic<bool>& stop, Checked& out, std::string& why);
    // An update file (downloaded, or given by the owner) checked and kept, ready to install; removed if refused.
    bool accept(const std::string& path, Checked& out, std::string& why);
    // Install the update that is ready (checked again first, as Standard's installer does): then the board restarts.
    bool install(double now, std::string& version, std::string& why);
    // Start from the version before next time (when the other slot holds an earlier one).
    bool go_back(double now, std::string& why);
    // At start-up: an update or a going back that did not start properly is reported as such.
    void started(double now);
    // This version has been running properly for a while: kept, and an update or going back reported done.
    void running(double now);
    json::Value installer_status();
    void forget_error();

private:
    std::string folder_, version_, address_;
    bool has_key_ = false;
    std::array<uint8_t, 32> key_{};
    Net* net_;
    Installer* installer_;
    std::mutex mutex_;   // guards the files' state
    json::Value load(const char* name);
    void store(const char* name, const json::Value& value);
    void save(std::initializer_list<std::pair<const char*, json::Value>> changes);
    void set_status(double now, const char* state, std::initializer_list<std::pair<const char*, json::Value>> more);
    std::string previous();
};

}  // namespace lite::core::updates
