#include "lite/core/temperament.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "lite/core/speech_text.hpp"

namespace lite::core::temperament {
namespace {

using json::Value;

constexpr const char* kLively[] = {"energetic", "bubbly", "cheerful", "excitable", "hyper", "hyperactive", "playful",
                                   "outgoing", "loud", "enthusiastic", "peppy", "spirited", "lively", "boisterous",
                                   "restless", "sporty", "mischievous", "chaotic", "spunky", "upbeat", "vivacious",
                                   "fidgety", "impulsive", "adventurous"};
constexpr const char* kCalm[] = {"calm", "quiet", "gentle", "serene", "soft-spoken", "softspoken", "laid-back", "laidback",
                                 "sleepy", "lazy", "mellow", "composed", "patient", "relaxed", "tranquil", "stoic",
                                 "lethargic", "placid", "unhurried", "dignified", "elegant", "graceful"};
constexpr const char* kExpressive[] = {"dramatic", "expressive", "animated", "theatrical", "emotional", "flamboyant",
                                       "passionate", "bubbly", "excitable", "outgoing", "affectionate", "touchy", "silly",
                                       "goofy", "over-the-top", "sassy", "flirty", "demonstrative", "warm", "cheerful"};
constexpr const char* kReserved[] = {"reserved", "shy", "stoic", "cold", "aloof", "introverted", "introvert", "timid",
                                     "serious", "deadpan", "withdrawn", "awkward", "bashful", "quiet", "stern", "distant",
                                     "cool", "guarded", "taciturn", "formal", "tsundere", "kuudere", "dandere"};

// Python's round(x, 2): the exact value of the double, to the hundredth, a tie to the even one (as printf rounds).
double round2(double x) {
    char text[64];
    std::snprintf(text, sizeof text, "%.2f", x);
    const double v = std::strtod(text, nullptr);
    return v == 0 ? 0.0 : v;   // (no -0)
}

// The code point that starts at `i` in UTF-8 text, and where the next starts.
char32_t at(const std::u32string& text, size_t i) { return text[i]; }

// Whether a character is one of Python's \w in a str pattern: a letter or digit of any script, or the underscore.
bool word_char(char32_t c) {
    if (c == U'_' || (c >= U'0' && c <= U'9')) return true;
    return py_is_letter(c);
}

// How many times `word` stands on its own in `text` (Python's len(re.findall(r"\bword\b", text))).
int count(const std::u32string& text, const std::u32string& word) {
    int n = 0;
    for (size_t pos = text.find(word); pos != std::u32string::npos;) {
        const size_t end = pos + word.size();
        const bool starts = pos == 0 || word_char(at(text, pos - 1)) != word_char(word.front());
        const bool ends = end == text.size() || word_char(at(text, end)) != word_char(word.back());
        if (starts && ends) {
            ++n;
            pos = text.find(word, end);
        } else {
            pos = text.find(word, pos + 1);
        }
    }
    return n;
}

template <size_t N>
int count_all(const std::u32string& text, const char* const (&words)[N]) {
    int n = 0;
    for (const char* w : words) n += count(text, to_u32(w));
    return n;
}

double lean(int up, int down) {
    if (up == down) return 0.5;
    return round2(std::max(0.15, std::min(0.85, 0.5 + 0.15 * (up - down))));
}

// Python's float() of a value from the page, or nothing.
bool as_number(const Value& v, double& out) {
    if (v.is_number()) {
        out = v.number();
        return true;
    }
    if (v.is_bool()) {
        out = v.boolean() ? 1.0 : 0.0;
        return true;
    }
    if (v.is_string()) {
        const std::string s = py_strip(v.string());
        if (s.empty()) return false;
        char* end = nullptr;
        out = std::strtod(s.c_str(), &end);
        return end && *end == '\0';
    }
    return false;
}

}  // namespace

Values suggest(std::string_view personality) {
    std::u32string text = to_u32(personality);
    for (auto& c : text) c = py_lower(c);
    return {lean(count_all(text, kLively), count_all(text, kCalm)), lean(count_all(text, kExpressive), count_all(text, kReserved))};
}

Values clean(const Value& values) {
    Values out;
    for (auto [key, field] : {std::pair{"liveliness", &out.liveliness}, std::pair{"expressiveness", &out.expressiveness}}) {
        const Value* v = values.is_object() ? values.find(key) : nullptr;
        double x = 0.5;
        if (v && !as_number(*v, x)) continue;
        // Python's max(0.0, min(1.0, x)): min(1.0, nan) is 1.0.
        const double low = std::isnan(x) ? 1.0 : std::min(1.0, x);
        *field = round2(std::max(0.0, low));
    }
    return out;
}

std::pair<double, double> for_stage(const Value& values) {
    const Values v = clean(values);
    return {round2(0.6 + 0.8 * v.liveliness), round2(0.6 + 0.8 * v.expressiveness)};
}

Value to_json(const Values& v) {
    Value out = Value::make_object();
    out.set("liveliness", Value::make_number(v.liveliness));
    out.set("expressiveness", Value::make_number(v.expressiveness));
    return out;
}

}  // namespace lite::core::temperament
