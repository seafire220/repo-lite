// The characters on the microSD card (the main project's core/companion/characters.py, and Character Studio Lite's
// studio/lite_package.py, ported). Each arrives as a Lite character file (a zip; docs/03-character-file.md),
// is checked as Character Studio Lite checks it (names and sizes, its compression against zip bombs, a manifest for
// Lite, JSON and text that read, nothing that looks like an API key, the puppet's header, the picture's size, the
// movement settings naming the puppet's own settings), and is unpacked into its own folder:
//
//     characters/<id>/package/...   the files from the character file
//     characters/<id>/device.json   what is chosen for it on this device (its voice, the day it arrived),
//                                   never put back into a character file
//
// What it remembers is kept apart (memory/<id>/, memory.hpp).
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "lite/json.hpp"

namespace lite::core {

// Whether text looks like it holds an API key or a password (Standard's own patterns).
bool contains_secret(std::string_view text);

// A character file's files, checked: name -> bytes. False, and why in the owner's words, when it is refused.
bool open_character_file(std::string_view zip, std::map<std::string, std::string>& files, std::string& why);
bool check_character(const std::map<std::string, std::string>& files, std::string& why);

class Characters {
public:
    explicit Characters(std::string folder);

    std::vector<std::string> ids();
    // As Standard's list: id, name, kind, author, capabilities, licence, and whether it has a preview.
    std::vector<json::Value> list();
    bool manifest(const std::string& id, json::Value& out);
    std::string file(const std::string& id, const std::string& name) const;   // a path inside its package
    bool read(const std::string& id, const std::string& name, std::string& out);
    std::string stamp(const std::string& id, const std::string& name);   // files::stamp of one of its files
    // The character as a character file again (its persona as it is now), for a backup or a copy.
    bool export_file(const std::string& id, std::string& out);
    std::string persona(const std::string& id);
    bool set_persona(const std::string& id, std::string_view text, std::string& why);

    // Install a character file (replacing one with its id only if asked): its id, or false and why. What was
    // chosen for it on this device stays; the day it arrived is kept from the first time.
    bool install(std::string_view data, bool replace, std::string& id, std::string& why, std::string_view today);
    bool remove(const std::string& id);

    json::Value device_settings(const std::string& id);
    json::Value set_device_settings(const std::string& id, const json::Value& changes);

    static bool valid_id(std::string_view id);

private:
    std::string folder_;
    std::string dir(const std::string& id) const;
};

}  // namespace lite::core
