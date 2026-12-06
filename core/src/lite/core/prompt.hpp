// The language model's instructions for a reply (the main project's conversation.system_prompt, ported): the
// persona, family-safe mode's rules if it is on, how to speak (the gestures this character can make, and web search
// if the model may ask for it), the time, what is special about today, what the character remembers for this
// reply, and family-safe mode's reminder last.
#pragma once

#include <ctime>
#include <string>
#include <vector>

namespace lite::core {

std::string system_prompt(const std::string& persona, const std::string& remembered, const std::tm& now,
                          bool search_tag, const std::vector<std::string>& gestures, bool family_safe,
                          const std::string& today);

// "Sunday 06 December 2026, 18:30", as Python's strftime("%A %d %B %Y, %H:%M") writes it.
std::string written_time(const std::tm& now);

}  // namespace lite::core
