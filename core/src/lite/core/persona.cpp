#include "lite/core/persona.hpp"

#include <algorithm>
#include <vector>

#include "lite/core/speech_text.hpp"

namespace lite::core::persona {

namespace {

constexpr const char* kSpoken =
    "Your replies are spoken aloud, so keep them short and natural: one to three sentences unless asked for more. No "
    "lists, headings or emoji.";

}  // namespace

json::Value names() {
    json::Value out = json::Value::make_array();
    for (const auto& f : kFields) out.push(json::Value::make_string(f.name));
    return out;
}

bool clean(const json::Value& form, json::Value& out, std::string& why) {
    if (!form.is_object()) return why = "the form must be a set of answers", false;
    std::vector<std::string> unknown;
    for (const auto& [name, value] : form.members()) {
        (void)value;
        if (std::none_of(kFields.begin(), kFields.end(), [&](const Field& f) { return name == f.name; })) unknown.push_back(name);
    }
    if (!unknown.empty()) {
        std::sort(unknown.begin(), unknown.end());
        std::string list;
        for (size_t i = 0; i < unknown.size(); ++i) list += (i ? ", " : "") + unknown[i];
        return why = "unknown questions: " + list, false;
    }
    out = json::Value::make_object();
    for (const auto& f : kFields) {
        const json::Value* given = form.find(f.name);
        std::string value;
        if (given) {
            if (!given->is_string()) return why = std::string(f.name) + " must be text", false;
            value = given->string();
        }
        const std::string_view name = f.name;
        value = name == "name" || name == "greeting" ? py_words(value) : py_strip(value);
        if (to_u32(value).size() > f.limit)
            return why = std::string(f.name) + " is too long (at most " + std::to_string(f.limit) + " characters)", false;
        out.set(f.name, json::Value::make_string(value));
    }
    if (out["name"].string().empty()) return why = "the character needs a name", false;
    return true;
}

bool build(const json::Value& form, std::string& text, std::string& why) {
    json::Value f;
    if (!clean(form, f, why)) return false;
    auto get = [&](const char* name) { return f[name].string(); };
    const std::string name = get("name");
    const std::string first =
        "You are " + name + ", a character who lives on a small screen on the user's desk and talks with them by voice.";
    std::vector<std::string> parts = {"# " + name, first + (get("personality").empty() ? "" : " " + get("personality"))};
    if (!get("story").empty()) parts.insert(parts.end(), {"## Your story", get("story")});
    if (!get("relationship").empty()) parts.insert(parts.end(), {"## You and the person you talk with", get("relationship")});
    if (!get("likes").empty() || !get("dislikes").empty()) {
        std::string lines;
        if (!get("likes").empty()) lines += "You like: " + get("likes");
        if (!get("dislikes").empty()) lines += (lines.empty() ? "" : "\n") + std::string("You dislike: ") + get("dislikes");
        parts.insert(parts.end(), {"## What you like and dislike", lines});
    }
    parts.insert(parts.end(), {"## How you speak", (get("speaking").empty() ? "" : get("speaking") + "\n\n") + kSpoken});
    if (!get("never").empty()) parts.insert(parts.end(), {"## Never", get("never")});
    if (!get("greeting").empty()) parts.insert(parts.end(), {"## Greeting", get("greeting")});
    text.clear();
    for (size_t i = 0; i < parts.size(); ++i) text += (i ? "\n\n" : "") + parts[i];
    text += "\n";
    return true;
}

}  // namespace lite::core::persona
