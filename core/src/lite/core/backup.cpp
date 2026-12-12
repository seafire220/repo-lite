#include "lite/core/backup.hpp"

#include <algorithm>
#include <ctime>
#include <map>
#include <vector>

#include "lite/core/device.hpp"
#include "lite/core/files.hpp"
#include "lite/core/zip_write.hpp"
#include "miniz/miniz.h"   // the pinned copy (third_party/miniz), not the chip ROM's cut-down one

namespace lite::core::backup {

namespace {

using json::Value;

bool digits(std::string_view s, size_t n) {
    if (s.size() != n) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// Standard's MEMORY_FILES: (history|sessions|memories|diary).jsonl, notes.md, state.json, archive/YYYY-MM.jsonl.
bool memory_file(std::string_view rel) {
    for (const char* name : {"history.jsonl", "sessions.jsonl", "memories.jsonl", "diary.jsonl", "notes.md", "state.json"})
        if (rel == name) return true;
    if (rel.rfind("archive/", 0) == 0 && rel.size() == 8 + 13 && rel.substr(8 + 7) == ".jsonl") {
        const std::string_view month = rel.substr(8, 7);
        return digits(month.substr(0, 4), 4) && month[4] == '-' && digits(month.substr(5, 2), 2);
    }
    return false;
}

// Standard's ID: [a-z0-9][a-z0-9-]{0,47}
bool valid_id(std::string_view id) {
    if (id.empty() || id.size() > 48) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (i > 0 && c == '-');
        if (!ok) return false;
    }
    return true;
}

std::vector<std::string> walk(const std::string& folder, const std::string& prefix = "") {
    std::vector<std::string> out;
    for (const auto& name : files::list(folder)) {
        const std::string path = files::join(folder, name);
        if (files::is_dir(path)) {
            for (auto& inner : walk(path, prefix + name + "/")) out.push_back(std::move(inner));
        } else {
            out.push_back(prefix + name);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// What a backup may hold: backup.json, settings.json, custom-motions.json, characters/ID.char,
// characters/ID/device.json, and memory/ID/ with the memory's own names, for its characters only.
bool allowed(const std::string& name, const std::vector<std::string>& characters) {
    if (name == "backup.json" || name == "settings.json" || name == "custom-motions.json") return true;
    auto ours = [&](std::string_view id) { return std::find(characters.begin(), characters.end(), id) != characters.end(); };
    if (name.rfind("characters/", 0) == 0) {
        const std::string rest = name.substr(11);
        if (rest.size() > 5 && rest.substr(rest.size() - 5) == ".char") return ours(rest.substr(0, rest.size() - 5));
        const size_t slash = rest.find('/');
        return slash != std::string::npos && rest.substr(slash) == "/device.json" && ours(rest.substr(0, slash));
    }
    if (name.rfind("memory/", 0) == 0) {
        const std::string rest = name.substr(7);
        const size_t slash = rest.find('/');
        return slash != std::string::npos && ours(rest.substr(0, slash)) && memory_file(rest.substr(slash + 1));
    }
    return false;
}

}  // namespace

bool make(Device& device, Value& info, const std::function<bool(std::string_view)>& sink) {
    info = Value::make_object();
    info.set("format", Value::make_number(kFormat));
    info.set("product", Value::make_string("companion-lite"));
    char created[32];
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(created, sizeof created, "%Y-%m-%dT%H:%M:%S", &tm);
    info.set("created", Value::make_string(created));
    info.set("active", Value::make_string(device.active_id()));
    Value characters = Value::make_array();
    ZipWriter zip(sink);
    for (const auto& id : device.characters.ids()) {
        std::string bytes;
        if (!device.characters.export_file(id, bytes)) continue;
        if (!zip.add("characters/" + id + ".char", bytes)) return false;
        zip.add("characters/" + id + "/device.json", json::dump(device.characters.device_settings(id)));
        const std::string memory = files::join(files::join(device.data_folder(), "memory"), id);
        int remembered = 0;
        for (const auto& rel : walk(memory)) {
            if (!memory_file(rel) || !files::read(files::join(memory, rel), bytes)) continue;
            zip.add("memory/" + id + "/" + rel, bytes);
            ++remembered;
        }
        Value m;
        device.characters.manifest(id, m);
        Value one = Value::make_object();
        one.set("id", Value::make_string(id));
        one.set("name", m["name"].is_string() ? m["name"] : Value::make_string(id));
        one.set("memory_files", Value::make_number(remembered));
        characters.push(one);
    }
    info.set("characters", characters);
    zip.add("settings.json", json::dump(device.settings.get()));
    // The gestures changed or added on this device, if any (Standard's).
    if (const Value custom = device.motions().all(); custom.size()) zip.add("custom-motions.json", json::dump(custom));
    zip.add("backup.json", json::dump(info));
    return zip.finish();
}

bool restore(Device& device, std::string_view data, Value& done, std::string& why) {
    mz_zip_archive zip{};
    if (data.size() > kMaxBackup || !mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) {
        why = data.size() > kMaxBackup ? "the backup is too large" : "this is not a backup file";
        return false;
    }
    struct Closer {
        mz_zip_archive* z;
        ~Closer() { mz_zip_reader_end(z); }
    } closer{&zip};
    auto read = [&](const std::string& name, std::string& out) {
        const int index = mz_zip_reader_locate_file(&zip, name.c_str(), nullptr, 0);
        if (index < 0) return false;
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(index), &st)) return false;
        out.assign(static_cast<size_t>(st.m_uncomp_size), '\0');
        return mz_zip_reader_extract_to_mem(&zip, static_cast<mz_uint>(index), out.data(), out.size(), 0) != 0;
    };
    std::string text;
    Value info;
    if (!read("backup.json", text) || !json::parse(text, info)) return why = "this is not a backup file (it has no backup.json)", false;
    if (!info.is_object() || !info["product"].is_string() || info["product"].string() != "companion-lite" ||
        !info["format"].is_number() || info["format"].number() != kFormat)
        return why = "this backup is not from this kind of device, or is from a newer one", false;
    std::vector<std::string> characters;
    for (const auto& c : info["characters"].items())
        if (c.is_object() && c["id"].is_string() && valid_id(c["id"].string())) characters.push_back(c["id"].string());
    // Everything in it checked before anything is put on the device.
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    uint64_t total = 0;
    std::vector<std::string> names;
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) return why = "this is not a backup file", false;
        if (st.m_is_directory) continue;
        total += st.m_uncomp_size;
        const std::string name = st.m_filename;
        if (!allowed(name, characters)) return why = "the backup holds something a backup does not (" + name.substr(0, 80) + "); it was refused", false;
        if (st.m_comp_size && st.m_uncomp_size / std::max<uint64_t>(st.m_comp_size, 1) > 500)
            return why = "the backup is suspiciously compressed; it was refused", false;
        names.push_back(name);
    }
    if (total > 4 * kMaxBackup) return why = "the backup is too large", false;
    done = Value::make_object();
    Value restored = Value::make_array(), skipped = Value::make_array();
    char today[16];
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(today, sizeof today, "%Y-%m-%d", &tm);
    for (const auto& cid : characters) {
        std::string bytes, installed, problem;
        if (!read("characters/" + cid + ".char", bytes)) {
            skipped.push(Value::make_string(cid + ": its character file is missing"));
            continue;
        }
        if (!device.characters.install(bytes, true, installed, problem, today)) {
            skipped.push(Value::make_string(cid + ": " + problem));
            continue;
        }
        Value choices;
        if (read("characters/" + cid + "/device.json", bytes) && json::parse(bytes, choices) && choices.is_object())
            device.characters.set_device_settings(installed, choices);
        // Its memory files, replacing what it remembers now.
        const std::string prefix = "memory/" + cid + "/";
        int remembered = 0;
        std::vector<std::string> mine;
        for (const auto& n : names)
            if (n.rfind(prefix, 0) == 0) mine.push_back(n);
        if (!mine.empty()) {
            const std::string folder = files::join(files::join(device.data_folder(), "memory"), installed);
            files::remove_tree(folder);
            for (const auto& n : mine) {
                if (!read(n, bytes) || bytes.size() > kMaxMemoryFile) continue;
                const std::string target = files::join(folder, n.substr(prefix.size()));
                files::make_dirs(target.substr(0, target.rfind('/')));
                if (files::write(target, bytes)) ++remembered;
            }
        }
        Value one = Value::make_object();
        one.set("id", Value::make_string(installed));
        one.set("memory_files", Value::make_number(remembered));
        restored.push(one);
    }
    // The settings, through their own checks (and only those this device knows).
    std::string settings_text;
    Value settings;
    if (read("settings.json", settings_text) && json::parse(settings_text, settings) && settings.is_object()) {
        const Value known = device.settings.get();
        Value change = Value::make_object(), merged;
        for (const auto& [k, v] : settings.members())
            if (known.find(k)) change.set(k, v);
        std::string problem;
        if (change.size() && !device.settings.update(change, merged, problem)) skipped.push(Value::make_string("settings: " + problem));
    }
    // The gestures changed or added, each through the store's own checks (Standard's).
    std::string custom_text;
    if (read("custom-motions.json", custom_text)) {
        Value custom;
        if (!json::parse(custom_text, custom) || !custom.is_object()) {
            skipped.push(Value::make_string("the changed gestures could not be read"));
        } else {
            for (const auto& [name, entry] : custom.members()) {
                Value kept;
                std::string problem;
                if (!device.motions().set(name, entry, kept, problem)) skipped.push(Value::make_string("gesture " + name + ": " + problem));
            }
            device.use_custom_motions();
        }
    }
    const std::string active = info["active"].is_string() ? info["active"].string() : "";
    const auto ids = device.characters.ids();
    if (!active.empty() && std::find(ids.begin(), ids.end(), active) != ids.end()) {
        Value change = Value::make_object(), merged;
        change.set("active_character", Value::make_string(active));
        std::string problem;
        device.settings.update(change, merged, problem);
    }
    done.set("characters", restored);
    done.set("skipped", skipped);
    return true;
}

}  // namespace lite::core::backup
