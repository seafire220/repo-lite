// The device's settings and the buyer's keys (the main project's core/companion/store.py, ported).
//
// Settings are ordinary choices (which AI service, which voice, the volume, the owner's day), kept in settings.json
// on the card and merged over the defaults; every change is checked before it is kept, with Standard's names and
// limits, so the settings page and Character Studio work with both. Keys are apart: kept where only the device reads
// them (on the board, its encrypted flash; on a computer, a file only its user may read), never given back (only
// whether each is set), and taken out of anything logged or shown.
#pragma once

#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "lite/json.hpp"

namespace lite::core {

// Where keys are kept.
class Secrets {
public:
    virtual ~Secrets() = default;
    virtual std::string get(std::string_view name) = 0;
    virtual bool put(std::string_view name, std::string_view value) = 0;   // an empty value removes it
};

// Keys in a file only its user may read (a computer; the board keeps them in encrypted flash).
class FileSecrets : public Secrets {
public:
    explicit FileSecrets(std::string path) : path_(std::move(path)) {}
    std::string get(std::string_view name) override;
    bool put(std::string_view name, std::string_view value) override;

private:
    std::string path_;
    std::mutex mutex_;
};

// The keys the device takes: one per service.
extern const std::vector<std::string> kSecretNames;
// A key set, after checking its name and that it looks like a key; empty removes it.
bool set_secret(Secrets& secrets, std::string_view name, std::string_view value, std::string& why);
// Which keys are set, without their values.
json::Value secret_status(Secrets& secrets);
// Text with every kept key taken out ("[openai key]"), before it is logged or shown.
std::string redact(std::string text, Secrets& secrets);

class Settings {
public:
    explicit Settings(std::string folder);

    json::Value get();   // the defaults, with what was chosen over them
    // Changes merged in and kept; false, and why in the owner's words, if one is refused (then nothing changes).
    bool update(const json::Value& changes, json::Value& merged, std::string& why);
    static const json::Value& defaults();

private:
    std::string path_;
    std::mutex mutex_;
};

}  // namespace lite::core
