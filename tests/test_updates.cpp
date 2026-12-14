// Software updates (core/updates.hpp): Standard's rules for an update file, read by Lite's own reader; what
// tools/make_update.py makes is taken; the device looks for one, fetches it, installs it at night or when asked, and
// reports what became of it after the board starts again.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "check.hpp"
#include "fakes.hpp"
#include "lite/core/crypto.hpp"
#include "lite/core/device.hpp"
#include "lite/core/updates.hpp"
#include "lite/core/web.hpp"
#include "lite/json.hpp"

extern "C" {
#include "tweetnacl.h"
}

using namespace fakes;
using lite::json::Value;
namespace json = lite::json;
namespace updates = lite::core::updates;
namespace crypto = lite::core::crypto;

namespace {

std::string read_all(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

void write_all(const std::string& path, const std::string& data) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << data;
}

std::string from_hex(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
    return out;
}

std::array<uint8_t, 32> key_of(std::string_view hex) {
    std::array<uint8_t, 32> k{};
    const std::string bytes = from_hex(hex);
    std::memcpy(k.data(), bytes.data(), 32);
    return k;
}

std::string base64(const std::string& data) {
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t v = static_cast<uint8_t>(data[i]) << 16;
        if (i + 1 < data.size()) v |= static_cast<uint8_t>(data[i + 1]) << 8;
        if (i + 2 < data.size()) v |= static_cast<uint8_t>(data[i + 2]);
        out += abc[v >> 18 & 63];
        out += abc[v >> 12 & 63];
        out += i + 1 < data.size() ? abc[v >> 6 & 63] : '=';
        out += i + 2 < data.size() ? abc[v & 63] : '=';
    }
    return out;
}

// A key pair made here (TweetNaCl), for updates signed in the tests.
struct Key {
    unsigned char pk[32], sk[64];
    Key() { crypto_sign_ed25519_tweet_keypair(pk, sk); }
    std::string sign(const std::string& m) const {
        std::vector<unsigned char> sm(m.size() + 64);
        unsigned long long n = 0;
        crypto_sign_ed25519_tweet(sm.data(), &n, reinterpret_cast<const unsigned char*>(m.data()), m.size(), sk);
        return std::string(reinterpret_cast<const char*>(sm.data()), 64);
    }
    std::string pem() const {
        static const char prefix[] = {0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00};
        return "-----BEGIN PUBLIC KEY-----\n" + base64(std::string(prefix, 12) + std::string(reinterpret_cast<const char*>(pk), 32)) +
               "\n-----END PUBLIC KEY-----\n";
    }
    std::array<uint8_t, 32> raw() const {
        std::array<uint8_t, 32> k{};
        std::memcpy(k.data(), pk, 32);
        return k;
    }
};

// A firmware image as ESP-IDF builds one, as far as an update looks at it: its header, and the app description
// saying its version and project.
std::string firmware(const std::string& version, size_t size = 4096) {
    std::string image(size, '\0');
    image[0] = static_cast<char>(0xE9);
    const uint32_t magic = 0xABCD5432u;
    std::memcpy(&image[32], &magic, 4);
    std::memcpy(&image[48], version.data(), std::min<size_t>(version.size(), 32));
    std::memcpy(&image[80], "lite", 4);
    for (size_t i = 288; i < size; ++i) image[i] = static_cast<char>(i * 7);
    return image;
}

// A tar file as Python's tarfile writes one (ustar).
std::string tar_member(const std::string& name, const std::string& data, char type = '0') {
    std::string h(512, '\0');
    std::memcpy(h.data(), name.data(), std::min<size_t>(name.size(), 100));
    std::snprintf(&h[100], 8, "%07o", 0644);
    std::snprintf(&h[108], 8, "%07o", 0);
    std::snprintf(&h[116], 8, "%07o", 0);
    std::snprintf(&h[124], 12, "%011llo", static_cast<unsigned long long>(data.size()));
    std::snprintf(&h[136], 12, "%011o", 1765000000u);
    h[156] = type;
    std::memcpy(&h[257], "ustar\0" "00", 8);
    std::memset(&h[148], ' ', 8);
    unsigned sum = 0;
    for (unsigned char c : h) sum += c;
    std::snprintf(&h[148], 8, "%06o", sum);
    h[155] = ' ';
    std::string out = h + data;
    out.resize((out.size() + 511) / 512 * 512, '\0');
    return out;
}

std::string tar_of(const std::vector<std::pair<std::string, std::string>>& members) {
    std::string out;
    for (const auto& [n, d] : members) out += tar_member(n, d);
    return out + std::string(1024, '\0');
}

std::string manifest_of(const std::string& version, const std::string& image, const std::string& more = "",
                        const std::string& product = "companion-lite") {
    return "{\"format\": 1, \"product\": \"" + product + "\", \"version\": \"" + version +
           "\", \"min_version\": \"\", \"notes\": \"New things.\", \"firmware_sha256\": \"" +
           crypto::hex(crypto::sha256(image)) + "\"" + more + "}";
}

// An update signed by `key`: its manifest, then its members as they are unless one is named in `members`.
std::string update_of(const Key& key, const std::string& manifest, const std::string& image,
                      std::vector<std::pair<std::string, std::string>> members = {}) {
    if (members.empty()) members = {{"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)}, {"firmware.bin", image}};
    return tar_of(members);
}

struct UpdateFolder {
    std::string folder;
    explicit UpdateFolder(const std::string& name) : folder(check::scratch(name)) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
    }
    ~UpdateFolder() { std::filesystem::remove_all(folder); }
    std::string file(const std::string& name, const std::string& data) {
        const std::string path = folder + "/" + name;
        write_all(path, data);
        return path;
    }
};

// The board's two slots, kept in memory.
struct FakeInstaller : updates::Installer {
    std::mutex mutex;
    std::string firmware, other_version, refuse;
    size_t offset = 0, size = 0;
    std::atomic<int> installs{0}, kept{0}, gone_back{0};
    bool install(const std::string& path, size_t off, size_t n, std::string& why) override {
        std::lock_guard lock(mutex);
        if (!refuse.empty()) {
            why = refuse;
            return false;
        }
        offset = off;
        size = n;
        firmware = read_all(path).substr(off, n);
        ++installs;
        return true;
    }
    std::string other() override {
        std::lock_guard lock(mutex);
        return other_version;
    }
    bool go_back(std::string&) override {
        ++gone_back;
        return true;
    }
    void keep() override { ++kept; }
};

// A local time of day on 15 December 2026, whatever the computer's time zone.
double local_time(int hour, int day = 15) {
    std::tm tm{};
    tm.tm_year = 2026 - 1900;
    tm.tm_mon = 11;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_isdst = -1;
    return static_cast<double>(std::mktime(&tm));
}

const char* kAddress = "https://updates.example/lite/latest.json";

}  // namespace

TEST(updates_versions_compare_as_standards_version_key) {
    using updates::newer;
    using updates::version_key;
    CHECK((version_key("2026.11.21.2") == std::vector<long long>{2026, 11, 21, 2}));
    CHECK((version_key("2026.11.21.0") == std::vector<long long>{2026, 11, 21}));
    CHECK((version_key("") == std::vector<long long>{0}));
    CHECK((version_key("1-2+3") == std::vector<long long>{1, 2, 3}));
    CHECK((version_key("2026.x.1") == std::vector<long long>{2026, 0, 1}));
    CHECK((version_key("1593d60-dirty") == std::vector<long long>{0}));   // an untagged build counts as 0
    CHECK(newer("2026.11.21.2", "2026.11.21"));
    CHECK(!newer("2026.11.21.0", "2026.11.21"));
    CHECK(newer("2026.12.1", "2026.11.30"));
    CHECK(newer("2026.12.1", "0"));
    CHECK(!newer("0", "0"));
    CHECK(newer("2026.10.10", "2026.9.30"));   // numbers, not text
}

TEST(updates_ed25519_checked_as_rfc8032s_examples_and_the_makers_key_read) {
    // RFC 8032, section 7.1, tests 1 to 3 (Standard's ed25519.py gives the same).
    const struct {
        const char *key, *message, *signature;
    } examples[] = {
        {"d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
         "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
        {"3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
         "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
        {"fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
         "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"},
    };
    for (const auto& e : examples) {
        const auto key = key_of(e.key);
        const std::string message = from_hex(e.message), signature = from_hex(e.signature);
        CHECK(updates::verify(message, signature, key));
        std::string changed = signature;
        changed[10] ^= 1;
        CHECK(!updates::verify(message, changed, key));
        CHECK(!updates::verify(message + "x", signature, key));
        CHECK(!updates::verify(message, signature.substr(0, 63), key));
    }
    // The key Standard's updates are signed with, as the firmware has it.
    std::array<uint8_t, 32> maker{};
    REQUIRE(updates::public_key(read_all(std::string(LITE_SHARED) + "/device/config/update-key.pem"), maker));
    CHECK(maker == key_of("9d1400930f76d0c78012203a2c6b5ab2c2cd26d803b0039a3d4a68a306e7e5f5"));
    std::array<uint8_t, 32> none{};
    CHECK(!updates::public_key("-----BEGIN PUBLIC KEY-----\nMCowBQYDK2VuAyEA\n-----END PUBLIC KEY-----\n", none));
    CHECK(!updates::public_key("not a key", none));
}

TEST(updates_what_make_update_makes_is_taken_and_refused_without_its_key) {
    const std::string path = check::fixture("updates/companion-lite-2026.12.14.update");
    std::array<uint8_t, 32> test_key{}, maker{};
    REQUIRE(updates::public_key(read_all(check::fixture("updates/test-key.pem")), test_key));
    REQUIRE(updates::public_key(read_all(std::string(LITE_SHARED) + "/device/config/update-key.pem"), maker));
    updates::Checked c;
    std::string why;
    REQUIRE(updates::read_update(path, &test_key, "0", c, why));
    CHECK(c.version == "2026.12.14");
    CHECK(c.notes == "A test update.");
    CHECK(c.size == read_all(path).size());
    const std::string image = read_all(path).substr(c.firmware_offset, c.firmware_size);
    CHECK(c.firmware_size == 4096);
    CHECK(updates::firmware_version(image) == "2026.12.14");
    CHECK(!updates::read_update(path, &maker, "0", c, why));
    CHECK(why == "the update is not signed by this device's maker; it was refused");
    CHECK(!updates::read_update(path, nullptr, "0", c, why));
    CHECK(why == "the update is not signed by this device's maker; it was refused");
    CHECK(!updates::read_update(path, &test_key, "2026.12.14", c, why));
    CHECK(why == "the update (2026.12.14) is not newer than this software (2026.12.14)");
    // latest.json beside it, as the update address gives it.
    Value latest;
    REQUIRE(json::parse(read_all(check::fixture("updates/latest.json")), latest));
    CHECK(latest["url"].string() == "companion-lite-2026.12.14.update");
    CHECK(latest["sha256"].string() == crypto::hex(crypto::sha256(read_all(path))));
}

TEST(updates_what_is_refused_in_standards_words) {
    UpdateFolder s("updates-refused");
    const Key key, other;
    const auto raw = key.raw();
    const std::string image = firmware("2026.12.14");
    const std::string manifest = manifest_of("2026.12.14", image);
    auto refused = [&](const std::string& data, const std::string& installed = "2026.12.1") {
        updates::Checked c;
        std::string why;
        if (updates::read_update(s.file("u.update", data), &raw, installed, c, why)) return std::string("taken");
        return why;
    };
    CHECK(refused(update_of(key, manifest, image)) == "taken");
    updates::Checked c;
    std::string why;
    CHECK(!updates::read_update(s.folder + "/none.update", &raw, "0", c, why));
    CHECK(why == "the update file is missing");
    CHECK(refused(std::string(updates::kMaxUpdate + 1, 'x')) == "the update file is too large");
    CHECK(refused("") == "this is not an update file");
    CHECK(refused("hello, this is not a tar file at all") == "this is not an update file");
    CHECK(refused(std::string(1024, '\0')) == "the update file is incomplete");
    CHECK(refused(update_of(key, manifest, image, {{"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)},
                                                   {"firmware.bin", image}, {"extra.txt", "hi"}})) ==
          "the update file holds something it should not (extra.txt)");
    CHECK(refused(tar_of({{"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)}}) ) ==
          "the update file is incomplete");
    CHECK(refused(tar_of({{"firmware.bin", image}, {"manifest.json", manifest}}) ) == "the update file is incomplete");
    CHECK(refused(tar_of({{"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)}, {"firmware.bin", image},
                          {"payload.tar.gz", "x"}})) == "the update file is incomplete");
    std::string dir = tar_member("firmware.bin", "", '5');
    CHECK(refused(dir + std::string(1024, '\0')) == "the update file holds something it should not (firmware.bin)");
    CHECK(refused(update_of(key, manifest, image, {{"manifest.json", manifest}, {"manifest.sig", std::string(2000, 's')},
                                                   {"firmware.bin", image}})) ==
          "the update file is not laid out as an update");
    CHECK(refused(update_of(key, manifest, image, {{"manifest.json", manifest}, {"manifest.sig", other.sign(manifest)},
                                                   {"firmware.bin", image}})) ==
          "the update is not signed by this device's maker; it was refused");
    const std::string garbled = "{not json";
    CHECK(refused(update_of(key, garbled, image, {{"manifest.json", garbled}, {"manifest.sig", key.sign(garbled)},
                                                  {"firmware.bin", image}})) == "the update's description cannot be read");
    auto signed_as = [&](const std::string& m) { return update_of(key, m, image); };
    CHECK(refused(signed_as("[1, 2]")) == "the update is not for this device");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, ", \"format\": 2"))) == "the update is not for this device");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, ", \"kind\": \"system\""))) ==
          "the update is not laid out as its description says; it was refused");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, "", "companion"))) ==
          "the update is for the Raspberry Pi device, not this device");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, "", "companion-tvbox"))) == "the update is for a TV box, not this device");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, "", "toaster"))) == "the update is not for this device");
    // Standard's own update (its software, for its product) reaches the product check, so it is named as Standard's.
    const std::string standard = manifest_of("2026.12.14", image, "", "companion");
    CHECK(refused(tar_of({{"manifest.json", standard}, {"manifest.sig", key.sign(standard)}, {"payload.tar.gz", image}})) ==
          "the update is for the Raspberry Pi device, not this device");
    CHECK(refused(tar_of({{"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)}, {"payload.tar.gz", image}})) ==
          "the update is not laid out as its description says; it was refused");
    CHECK(refused(signed_as(manifest)) == "taken");
    CHECK(refused(signed_as(manifest), "2026.12.14") == "the update (2026.12.14) is not newer than this software (2026.12.14)");
    CHECK(refused(signed_as(manifest), "2027.1.1") == "the update (2026.12.14) is not newer than this software (2027.1.1)");
    const std::string unnamed = "{\"format\": 1, \"product\": \"companion-lite\"}";
    CHECK(refused(signed_as(unnamed)) == "the update (?) is not newer than this software (2026.12.1)");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, ", \"min_version\": \"2026.12.5\""))) ==
          "this update needs version 2026.12.5 or later installed first");
    CHECK(refused(signed_as(manifest_of("2026.12.14", image, ", \"min_version\": \"2026.12.1\""))) == "taken");
    const std::string other_image = firmware("2026.12.14", 5000);
    CHECK(refused(update_of(key, manifest, image, {{"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)},
                                                   {"firmware.bin", other_image}})) ==
          "the update's contents do not match its signed description; it was refused");
    // The firmware must say it is the version described (the board reports that once it runs).
    const std::string mislabelled = firmware("2026.12.15");
    CHECK(refused(update_of(key, manifest_of("2026.12.14", mislabelled), mislabelled)) ==
          "the update is not laid out as its description says; it was refused");
    const std::string not_firmware(4096, 'z');
    CHECK(refused(update_of(key, manifest_of("2026.12.14", not_firmware), not_firmware)) ==
          "the update is not laid out as its description says; it was refused");
    // A member named again: the last one counts (as Python's tarfile has it).
    CHECK(refused(tar_of({{"manifest.json", "{}"}, {"manifest.json", manifest}, {"manifest.sig", key.sign(manifest)},
                          {"firmware.bin", image}})) == "taken");
}

TEST(updates_looking_fetching_installing_and_what_became_of_it) {
    UpdateFolder s("updates-flow");
    const std::string update = read_all(check::fixture("updates/companion-lite-2026.12.14.update"));
    const std::string latest = read_all(check::fixture("updates/latest.json"));
    const std::string pem = read_all(check::fixture("updates/test-key.pem"));
    FakeNet net;
    std::string served_latest = latest;
    int latest_status = 200;
    net.set([&](const Request& r) {
        FakeNet::Canned c;
        if (r.url == kAddress) {
            c.status = latest_status;
            c.pieces = {served_latest};
        } else if (r.url == "https://updates.example/lite/companion-lite-2026.12.14.update") {
            c.pieces = cut(update, 1000);
        } else {
            c.status = 404;
        }
        return c;
    });
    FakeInstaller installer;
    const std::atomic<bool> going{false};
    auto made = [&](const std::string& version) {
        return std::make_unique<updates::Updates>(s.folder + "/updates", version, kAddress, pem, &net, &installer);
    };
    auto u = made("2026.12.1");
    Value status = u->status();
    CHECK(status["version"].string() == "2026.12.1");
    CHECK(status["can_update"].boolean(false));
    CHECK(status["online"].boolean(false));
    CHECK(status["found"].is_null() && status["ready"].is_null() && status["checked"].is_null());
    CHECK(!status["previous"].boolean(true));

    // Looking: nothing published yet (GitHub's 404), an answer that is not one, a newer version.
    Value found;
    std::string why;
    latest_status = 404;
    REQUIRE(u->check(1000, found, why, going));
    CHECK(found.is_null());
    CHECK(u->status()["checked"].number() == 1000);
    latest_status = 500;
    CHECK(!u->check(1001, found, why, going));
    CHECK(why == "the update address answered 500");
    latest_status = 200;
    served_latest = "<html>";
    CHECK(!u->check(1002, found, why, going));
    CHECK(why == "the update address did not describe an update");
    served_latest = latest;
    REQUIRE(u->check(1003, found, why, going));
    REQUIRE(found.is_object());
    CHECK(found["version"].string() == "2026.12.14");
    CHECK(found["url"].string() == "https://updates.example/lite/companion-lite-2026.12.14.update");
    CHECK(found["size"].number() == static_cast<double>(update.size()));
    CHECK(found["kind"].string() == "software");
    CHECK(u->status()["found"]["version"].string() == "2026.12.14");
    // Already that version: nothing found.
    auto same = made("2026.12.14");
    Value none;
    REQUIRE(same->check(1004, none, why, going));
    CHECK(none.is_null());
    same.reset();
    REQUIRE(u->check(1005, found, why, going));

    // Fetching: damaged on the way, then whole.
    Value damaged = found;
    damaged.set("sha256", Value::make_string(std::string(64, '0')));
    updates::Checked c;
    CHECK(!u->download(damaged, going, c, why));
    CHECK(why == "the downloaded update is damaged");
    Value missing = found;
    missing.set("url", Value::make_string("https://updates.example/lite/gone.update"));
    CHECK(!u->download(missing, going, c, why));
    CHECK(why == "the update could not be downloaded (404)");
    REQUIRE(u->download(found, going, c, why));
    CHECK(c.version == "2026.12.14");
    status = u->status();
    CHECK(status["ready"]["version"].string() == "2026.12.14");
    CHECK(status["ready"]["notes"].string() == "A test update.");
    CHECK(status["ready"]["kind"].string() == "software");
    CHECK(status["error"].is_null());
    const std::string kept = s.folder + "/updates/companion-lite-2026.12.14.update";
    CHECK(read_all(kept) == update);
    CHECK(!std::filesystem::exists(s.folder + "/updates/download.part"));

    // Installing: checked again, then written into the other slot; the board starts again on it.
    installer.refuse = "the flash would not take it";
    std::string version;
    CHECK(!u->install(2000, version, why));
    CHECK(why == "the update could not be installed: the flash would not take it");
    CHECK(u->installer_status()["state"].string() == "failed");
    installer.refuse.clear();
    REQUIRE(u->install(2001, version, why));
    CHECK(version == "2026.12.14");
    CHECK(installer.installs == 1);
    CHECK(updates::firmware_version(installer.firmware) == "2026.12.14");
    CHECK(installer.firmware == update.substr(installer.offset, installer.size));
    Value st = u->installer_status();
    CHECK(st["state"].string() == "installing");
    CHECK(st["version"].string() == "2026.12.14");
    CHECK(st["previous"].string() == "2026.12.1");
    u.reset();

    // It started, and ran properly: kept, said so, and its file gone.
    {
        auto after = made("2026.12.14");
        after->started(3000);
        CHECK(after->installer_status()["state"].string() == "installing");   // not yet: until it has run a while
        after->running(3030);
        CHECK(installer.kept == 1);
        st = after->installer_status();
        CHECK(st["state"].string() == "installed");
        CHECK(st["message"].string() == "Updated from 2026.12.1 to 2026.12.14.");
        CHECK(!std::filesystem::exists(kept));
        CHECK(after->status()["ready"].is_null());
        // The version before is in the other slot: it can be gone back to.
        installer.other_version = "2026.12.1";
        CHECK(after->status()["previous"].boolean(false));
        CHECK(after->status()["previous_version"].string() == "2026.12.1");
        REQUIRE(after->go_back(3100, why));
        CHECK(installer.gone_back == 1);
        CHECK(after->installer_status()["message"].string() == "Going back to version 2026.12.1…");
    }
    {
        auto back = made("2026.12.1");   // it started on the version before
        installer.other_version = "2026.12.14";
        CHECK(!back->status()["previous"].boolean(true));   // the other slot is newer: nothing to go back to
        std::string no;
        CHECK(!back->go_back(3200, no));
        CHECK(no == "there is no earlier version to go back to");
        back->started(3200);
        back->running(3230);
        st = back->installer_status();
        CHECK(st["state"].string() == "installed");
        CHECK(st["message"].string() == "Went back to version 2026.12.1.");
    }

    // An update that did not start: the board went back by itself, and says so.
    {
        auto again = made("2026.12.1");
        REQUIRE(again->accept(s.file("given.update", update), c, why));
        REQUIRE(again->install(4000, version, why));
    }
    {
        auto after = made("2026.12.1");   // the board started the old one again
        after->started(4100);
        st = after->installer_status();
        CHECK(st["state"].string() == "rolled back");
        CHECK(st["message"].string() ==
              "Version 2026.12.14 did not start properly (it stopped before it was running), so the device went back to 2026.12.1.");
        CHECK(after->status()["ready"]["version"].string() == "2026.12.14");   // still there, to try again by hand
    }
    // A going back that did not start: the newer one kept.
    {
        auto now_on = made("2026.12.14");
        installer.other_version = "2026.12.1";
        REQUIRE(now_on->go_back(5000, why));
    }
    {
        auto still = made("2026.12.14");
        still->started(5100);
        CHECK(still->installer_status()["message"].string() ==
              "the earlier version did not start properly (it stopped before it was running); kept this one");
    }

    // An update file refused is removed, and the problem said.
    auto u2 = made("2026.12.14");
    const std::string given = s.file("old.update", update);
    CHECK(!u2->accept(given, c, why));
    CHECK(why == "the update (2026.12.14) is not newer than this software (2026.12.14)");
    CHECK(!std::filesystem::exists(given));
    CHECK(u2->status()["error"].string() == why);
    // A computer (no installer) cannot install, and a copy without the key cannot either.
    updates::Updates computer(s.folder + "/computer", "0", kAddress, pem, &net, nullptr);
    CHECK(!computer.status()["can_update"].boolean(true));
    CHECK(!computer.check(1, found, why, going));
    CHECK(why == "this copy of the software cannot be updated from here");
    updates::Updates keyless(s.folder + "/keyless", "0", kAddress, "", &net, &installer);
    CHECK(!keyless.status()["can_update"].boolean(true));
    CHECK(!keyless.accept(s.file("k.update", update), c, why));
    CHECK(why == "the update is not signed by this device's maker; it was refused");
}

namespace {

struct UpdateRig {
    UpdateFolder scratch;
    FakeNet net;
    Lines lines;
    StageLink stage;
    Speaker speaker{nullptr, kOutputLatency, false};
    std::unique_ptr<FileSecrets> secrets;
    FakeInstaller installer;
    std::unique_ptr<Device> device;
    std::unique_ptr<Web> web;
    std::string cookie;
    std::atomic<int> restarts{0};
    std::string update = read_all(check::fixture("updates/companion-lite-2026.12.14.update"));

    explicit UpdateRig(const std::string& version) : scratch("updates-device") {
        stage.set_send(lines.sender());
        secrets = std::make_unique<FileSecrets>(scratch.folder + "/secrets.json");
        net.set([this](const Request& r) {
            FakeNet::Canned c;
            if (r.url == kAddress) c.pieces = {read_all(check::fixture("updates/latest.json"))};
            else if (r.url == "https://updates.example/lite/companion-lite-2026.12.14.update") c.pieces = cut(update, 4096);
            else c.status = 404;
            return c;
        });
        Device::Parts parts{scratch.folder + "/data", secrets.get(), &net, &speaker, &stage, nullptr};
        parts.version = version;
        parts.installer = &installer;
        parts.update_key = read_all(check::fixture("updates/test-key.pem"));
        parts.update_address = kAddress;
        device = std::make_unique<Device>(std::move(parts));
        device->restart = [this] { ++restarts; };
        device->button_timing.restart_after = 0.05;
        device->update_timing = {1000, 0, 1000, 0.05};
        web = std::make_unique<Web>(*device, scratch.folder + "/data", [](const std::string&, std::string&) { return false; },
                                    version);
        REQUIRE(call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    }
    ~UpdateRig() {
        web.reset();
        device.reset();
    }
    HttpResponse call(const std::string& method, const std::string& path, const std::string& body = "",
                      const std::string& body_file = "") {
        HttpRequest r;
        r.method = method;
        r.path = path;
        r.body = body;
        r.body_file = body_file;
        r.remote = "192.168.1.20";
        r.headers["x-companion"] = "1";
        if (!cookie.empty()) r.headers["cookie"] = std::string(Web::kSessionCookie) + "=" + cookie;
        HttpResponse out = web->handle(r);
        for (const auto& [n, v] : out.headers)
            if (n == "Set-Cookie") cookie = v.substr(v.find('=') + 1, v.find(';') - v.find('=') - 1);
        return out;
    }
    Value json_of(const HttpResponse& r) {
        Value v;
        json::parse(r.body, v);
        return v;
    }
    bool wait_for(const std::function<bool()>& done, double seconds = 5) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (std::chrono::steady_clock::now() < end) {
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return done();
    }
};

}  // namespace

TEST(updates_the_pages_routes_and_installing_when_the_owner_asks) {
    UpdateRig rig("2026.12.1");
    Value u = rig.json_of(rig.call("GET", "/api/update"));
    CHECK(u["version"].string() == "2026.12.1");
    CHECK(u["can_update"].boolean(false) && u["online"].boolean(false));
    CHECK(u["settings"]["check"].boolean(false) && u["settings"]["auto_install"].boolean(false));
    CHECK(!u["busy"].boolean(true));
    CHECK(rig.call("POST", "/api/update/install").body == "there is no update to install");
    // Settings: Standard's checks and words.
    CHECK(rig.call("PUT", "/api/update/settings", "{\"check\": \"yes\"}").body == "send check and auto_install as true or false");
    CHECK(rig.call("PUT", "/api/update/settings", "[]").status == 400);
    u = rig.json_of(rig.call("PUT", "/api/update/settings", "{\"auto_install\": false}"));
    CHECK(u["settings"]["check"].boolean(false));
    CHECK(!u["settings"]["auto_install"].boolean(true));
    // Looking, through the page.
    u = rig.json_of(rig.call("POST", "/api/update/check"));
    CHECK(u["found"]["version"].string() == "2026.12.14");
    // A file the owner gives (here as the board's server leaves it: written to the card as it came).
    const std::string spool = rig.web->spool([&] {
        HttpRequest head;
        head.method = "PUT";
        head.path = "/api/update/file";
        head.remote = "192.168.1.20";
        head.headers["x-companion"] = "1";
        head.headers["cookie"] = std::string(Web::kSessionCookie) + "=" + rig.cookie;
        return head;
    }());
    CHECK(spool == rig.scratch.folder + "/data/updates/upload.part");
    HttpRequest stranger;
    stranger.method = "PUT";
    stranger.path = "/api/update/file";
    stranger.remote = "192.168.1.20";
    stranger.headers["x-companion"] = "1";
    CHECK(rig.web->spool(stranger).empty());   // not logged in: nothing is written for it
    write_all(spool, "not an update");
    CHECK(rig.call("PUT", "/api/update/file", "", spool).body == "this is not an update file");
    CHECK(!std::filesystem::exists(spool));
    write_all(spool, rig.update);
    Value given = rig.json_of(rig.call("PUT", "/api/update/file", "", spool));
    CHECK(given["version"].string() == "2026.12.14");
    CHECK(given["notes"].string() == "A test update.");
    CHECK(given["kind"].string() == "software");
    CHECK(rig.json_of(rig.call("GET", "/api/update"))["ready"]["version"].string() == "2026.12.14");
    // In memory too (lite-host's server, before it learnt to write it out).
    CHECK(rig.json_of(rig.call("PUT", "/api/update/file", rig.update))["version"].string() == "2026.12.14");

    // Installing when asked: on the updates' own thread, the card on the screen, then the board starts again.
    rig.device->start();
    REQUIRE(rig.wait_for([&] { return rig.installer.kept.load() == 1; }));   // this version kept, once running a while
    REQUIRE(rig.call("POST", "/api/update/install").status == 200);
    REQUIRE(rig.wait_for([&] { return rig.restarts.load() == 1; }));
    CHECK(rig.installer.installs == 1);
    CHECK(rig.json_of(rig.call("GET", "/api/update"))["installer"]["state"].string() == "installing");
    // Going back is refused while nothing older is in the other slot.
    CHECK(rig.call("POST", "/api/update/rollback").body == "there is no earlier version to go back to");
    {
        std::lock_guard lock(rig.installer.mutex);
        rig.installer.other_version = "2026.12.0";
    }
    REQUIRE(rig.call("POST", "/api/update/rollback").status == 200);
    REQUIRE(rig.wait_for([&] { return rig.restarts.load() == 2; }));
}

TEST(updates_looked_for_twice_a_day_and_installed_at_night_when_quiet) {
    UpdateRig rig("2026.12.1");
    Device& d = *rig.device;
    CHECK(d.update_step(1000) == "");   // the clock is not set yet
    // In the afternoon: found and fetched, not installed.
    CHECK(d.update_step(local_time(14)) == "downloaded");
    CHECK(rig.json_of(rig.call("GET", "/api/update"))["ready"]["version"].string() == "2026.12.14");
    CHECK(rig.installer.installs == 0);
    CHECK(d.update_step(local_time(15)) == "waiting");   // looked at an hour ago: not again
    // Owners who turned it off: nothing.
    rig.call("PUT", "/api/update/settings", "{\"check\": false}");
    CHECK(d.update_step(local_time(3, 16)) == "");
    rig.call("PUT", "/api/update/settings", "{\"check\": true, \"auto_install\": false}");
    CHECK(d.update_step(local_time(3, 16)) == "found");
    rig.call("PUT", "/api/update/settings", "{\"auto_install\": true}");
    // At 3 am, nobody talking: installed.
    CHECK(d.update_step(local_time(3, 16)) == "installing");
    CHECK(rig.installer.installs == 1);
}

TEST(updates_a_version_that_did_not_start_is_not_installed_again_by_itself) {
    UpdateRig rig("2026.12.1");
    Device& d = *rig.device;
    CHECK(d.update_step(local_time(14)) == "downloaded");
    std::string why;
    REQUIRE(d.install_update(why));
    // The board went back: the next start finds the old version running.
    rig.web.reset();
    rig.device.reset();
    Device::Parts parts{rig.scratch.folder + "/data", rig.secrets.get(), &rig.net, &rig.speaker, &rig.stage, nullptr};
    parts.version = "2026.12.1";
    parts.installer = &rig.installer;
    parts.update_key = read_all(check::fixture("updates/test-key.pem"));
    parts.update_address = kAddress;
    rig.device = std::make_unique<Device>(std::move(parts));
    rig.device->updates().started(local_time(15));
    CHECK(rig.device->updates().installer_status()["state"].string() == "rolled back");
    CHECK(rig.device->update_step(local_time(3, 16)) == "waiting");
    CHECK(rig.installer.installs == 1);
    // The owner can still install it by hand.
    REQUIRE(rig.device->install_update(why));
    CHECK(rig.installer.installs == 2);
}
