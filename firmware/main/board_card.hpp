// The microSD card on the board: mounted at /sdcard (FAT, long names in UTF-8) at the slot's full speed, with room for
// the files the device keeps open at once. The card's own files are at its top (backgrounds/, voice/, mocap/, the
// listening model: card/README.md); the device's own (settings, characters, memory, the live camera's certificate) in
// lite/ on it. The listening model is read into memory when the board starts, its SHA-256 checked first.
#pragma once

#include <string>

#include "lite/core/onboard.hpp"

namespace lite::firmware {

inline constexpr const char* kCardFolder = "/sdcard";
inline constexpr const char* kDataFolder = "/sdcard/lite";
inline constexpr const char* kListeningModel = "/sdcard/citrinet256_noisy_int8.mmrt";

// Mounts the card; false, with why (no card, or not one the board can read).
bool mount_card(std::string& why);
// The listening model from the card into the listener, if its SHA-256 is the one pinned (third_party/babytalk).
bool load_listening_model(core::OnBoardListener& listener, std::string& why);

}  // namespace lite::firmware
