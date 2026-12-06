#include "lite/core/prompt.hpp"

#include <cstdio>

#include "lite/core/speech_text.hpp"

namespace lite::core {

namespace {

std::string trimmed(const std::string& s) {
    // Python's strip(): the speech text module's own idea of white space.
    const std::u32string u = to_u32(s);
    size_t a = 0, b = u.size();
    auto space = [](char32_t c) {
        return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
               (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
    };
    while (a < b && space(u[a])) ++a;
    while (b > a && space(u[b - 1])) --b;
    return to_utf8(std::u32string_view(u).substr(a, b - a));
}

}  // namespace

std::string written_time(const std::tm& now) {
    static const char* const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char* const months[] = {"January", "February", "March",     "April",   "May",      "June",
                                         "July",    "August",   "September", "October", "November", "December"};
    char out[64];
    std::snprintf(out, sizeof out, "%s %02d %s %04d, %02d:%02d", days[((now.tm_wday % 7) + 7) % 7], now.tm_mday,
                  months[((now.tm_mon % 12) + 12) % 12], now.tm_year + 1900, now.tm_hour, now.tm_min);
    return out;
}

std::string system_prompt(const std::string& persona, const std::string& remembered, const std::tm& now,
                          bool search_tag, const std::vector<std::string>& gestures, bool family_safe,
                          const std::string& today) {
    const std::string body = split_persona(persona).first;
    std::string rules = speech_rules(gestures);
    if (search_tag) rules += std::string("\n") + kSearchRule;
    const std::string parts[] = {body,
                                 family_safe ? kFamilyRules : "",
                                 rules,
                                 "It is now " + written_time(now) + ".",
                                 trimmed(today),
                                 trimmed(remembered),
                                 family_safe ? kFamilyReminder : ""};
    std::string out;
    for (const auto& p : parts) {
        if (p.empty()) continue;
        if (!out.empty()) out += "\n\n";
        out += p;
    }
    return out;
}

}  // namespace lite::core
