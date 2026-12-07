// A character's persona from a few plain questions, for owners who would rather not write a prompt: the main
// project's core/companion/persona.py, checked against a recording of it (fixtures/persona.json).
//
// The answers become the same persona text owners can write by hand: second person ("You are..."), headed sections,
// and a "## Greeting" section that the conversation reads. Empty answers are left out.
#pragma once

#include <array>
#include <string>
#include <string_view>

#include "lite/json.hpp"

namespace lite::core::persona {

struct Field {
    const char* name;
    const char* heading;   // its heading in the persona (none: written in another way)
    size_t limit;          // its longest answer, in characters
};
inline constexpr std::array<Field, 9> kFields = {{
    {"name", nullptr, 60},
    {"personality", nullptr, 600},
    {"story", "Your story", 1500},
    {"relationship", "You and the person you talk with", 600},
    {"likes", nullptr, 400},
    {"dislikes", nullptr, 400},
    {"speaking", "How you speak", 600},
    {"never", "Never", 600},
    {"greeting", "Greeting", 300},
}};

// The form's answers as trimmed text (an object of them all); false, and why, for anything unusable.
bool clean(const json::Value& form, json::Value& out, std::string& why);
// Persona text from the form's answers; false, and why, as clean().
bool build(const json::Value& form, std::string& out, std::string& why);
// The questions' names, in order (for the page).
json::Value names();

}  // namespace lite::core::persona
