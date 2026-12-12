// Backups, as Standard makes them (the main project's core/companion/backup.py), for what Lite has: everything the
// owner made on the device in one file, to keep, or to move to another device. In it: each character (as a
// character file again, its persona as it is now), its choices on this device, everything it remembers, and the
// settings. Never in it: the keys, the settings page's password, Wi-Fi.
//
// A restore goes through the same checks as adding things by hand: each character is installed as an upload is,
// memory files are accepted only by their exact names, and settings only through the settings' own checks. So a
// backup, even a tampered one, can do no more than the settings page can. A Lite backup says it is Lite's
// ("companion-lite"): Standard refuses it, as Lite refuses Standard's (their characters differ).
#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "lite/json.hpp"

namespace lite::core {

class Device;

namespace backup {

constexpr int kFormat = 1;
constexpr size_t kMaxBackup = 48u << 20;          // what the page can send in one go
constexpr size_t kMaxMemoryFile = 16u << 20;

// The backup (a zip), sent to `sink` a piece at a time as it is made, and what is in it. False if the sink stopped
// taking it (the page went away).
bool make(Device& device, json::Value& info, const std::function<bool(std::string_view)>& sink);
// Its contents put on the device: {"characters": [{"id", "memory_files"}], "skipped": [why...]}. False, and why,
// when it is not a Lite backup or holds what a backup does not.
bool restore(Device& device, std::string_view zip, json::Value& done, std::string& why);

}  // namespace backup
}  // namespace lite::core
