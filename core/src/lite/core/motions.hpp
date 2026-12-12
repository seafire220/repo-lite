// Gestures and idle actions changed or added on the device, with the settings page's editor or a phone (the main
// project's core/companion/motions.py, ported, and checked against it: tools/record_standard/record_motions.py).
//
// Each is kept as the stage's library writes it, checked here the way the stage checks its own library, and given
// to the stage when it starts: a changed one replaces the built-in one; an added gesture can be asked for by the
// language model, with the words that say what it means. They stay on the device, apart from any character.
#pragma once

#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "lite/json.hpp"

namespace lite::core::motions {

// The stage's controls and channels (stage/src/lite/director/motion.cpp: kKeyNames, kChannelNames), in its order.
extern const std::array<const char*, 21> kControls;
extern const std::array<const char*, 9> kChannels;
constexpr std::string_view kTry = "_try";   // the name a clip is tried under, never kept
constexpr double kMaxSeconds = 30.0;
constexpr size_t kMaxKeys = 200;

// A name is lower-case letters and _, 1 to 40 of them.
bool good_name(std::string_view name);
// A clip from the editor, checked: as Standard keeps it, or false with what is wrong, in Standard's words.
bool clean(const json::Value& name, const json::Value& entry, json::Value& out, std::string& why);
bool clean(std::string_view name, const json::Value& entry, json::Value& out, std::string& why);

// The clips changed or added on this device, in one file.
class CustomMotions {
public:
    explicit CustomMotions(std::string path);
    json::Value all() const;   // name -> entry, as kept
    // Keep a clip (checked first): false, with why, when it is refused.
    bool set(const std::string& name, const json::Value& entry, json::Value& kept, std::string& why);
    bool remove(const std::string& name);   // false when there was none
    // The added gestures the language model may ask for, with what each means.
    std::map<std::string, std::string> words() const;

private:
    std::string path_;
    bool write(const json::Value& all);
};

}  // namespace lite::core::motions
