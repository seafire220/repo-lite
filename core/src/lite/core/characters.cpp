#include "lite/core/characters.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "lite/core/files.hpp"
#include "lite/core/zip_write.hpp"
#include "lite/core/speech_text.hpp"
#include "miniz/miniz.h"   // the pinned copy (third_party/miniz), not the chip ROM's cut-down one

namespace lite::core {

namespace {

constexpr size_t kMaxText = 256 * 1024;
constexpr double kMaxRatio = 250;   // uncompressed / compressed, per file: guards against zip bombs
constexpr int kLargestBackground = 1280;

const std::map<std::string, size_t>& allowed() {
    static const std::map<std::string, size_t> all = {
        {"manifest.json", kMaxText},        {"persona.md", kMaxText},
        {"voice.json", kMaxText},           {"behaviour.json", kMaxText},
        {"preview.png", 4u << 20},          {"visual/lite.lpup", 32u << 20},
        {"visual/puppet.map.json", kMaxText}, {"ui/background.jpg", 4u << 20},
        {"ui/background.png", 4u << 20},    {"studio/report.json", kMaxText},
    };
    return all;
}

bool fail(std::string& why, std::string text) {
    why = std::move(text);
    return false;
}

bool ends_with(std::string_view s, std::string_view p) { return s.size() >= p.size() && s.substr(s.size() - p.size()) == p; }

// Python's bytes.decode("utf-8"): no overlong forms, no surrogates, nothing past U+10FFFF.
bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        size_t n;
        uint32_t cp;
        if (c < 0x80) {
            ++i;
            continue;
        } else if ((c & 0xE0) == 0xC0) {
            n = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            n = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            n = 3;
            cp = c & 0x07;
        } else {
            return false;
        }
        for (size_t k = 1; k <= n; ++k) {
            if (i + k >= s.size()) return false;
            const auto d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) return false;
            cp = cp << 6 | (d & 0x3F);
        }
        if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000)) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += n + 1;
    }
    return true;
}

uint32_t le32(std::string_view d, size_t at) {
    return static_cast<uint32_t>(static_cast<unsigned char>(d[at])) |
           static_cast<uint32_t>(static_cast<unsigned char>(d[at + 1])) << 8 |
           static_cast<uint32_t>(static_cast<unsigned char>(d[at + 2])) << 16 |
           static_cast<uint32_t>(static_cast<unsigned char>(d[at + 3])) << 24;
}
uint32_t be(std::string_view d, size_t at, int bytes) {
    uint32_t v = 0;
    for (int k = 0; k < bytes; ++k) v = v << 8 | static_cast<unsigned char>(d[at + static_cast<size_t>(k)]);
    return v;
}

bool check_lpup(std::string_view data, std::string& why) {
    if (data.size() < 16 || data.substr(0, 4) != "LPUP") return fail(why, "visual/lite.lpup is not a Lite puppet");
    const uint32_t version = le32(data, 4), index_bytes = le32(data, 8), data_bytes = le32(data, 12);
    if (version != 2)
        return fail(why, "the Lite puppet is format " + std::to_string(version) +
                             "; this reads format 2 (make it again with Character Studio Lite)");
    if (16 + static_cast<uint64_t>(index_bytes) + data_bytes != data.size())
        return fail(why, "the Lite puppet is damaged: its sizes do not add up");
    const std::string_view index = data.substr(16, index_bytes);
    json::Value v;
    if (!valid_utf8(index) || !json::parse(index, v)) return fail(why, "the Lite puppet's index is not readable");
    if (contains_secret(index)) return fail(why, "the Lite puppet appears to contain an API key; it was refused");
    return true;
}

// A PNG's or JPEG's size from its header.
bool picture_size(const std::string& name, std::string_view d, int& w, int& h, std::string& why) {
    if (ends_with(name, ".png")) {
        if (d.size() < 24 || d.substr(0, 8) != std::string_view("\x89PNG\r\n\x1a\n", 8) || d.substr(12, 4) != "IHDR")
            return fail(why, name + " is not a PNG picture");
        w = static_cast<int>(be(d, 16, 4));
        h = static_cast<int>(be(d, 20, 4));
        return true;
    }
    if (d.size() < 3 || d.substr(0, 3) != "\xff\xd8\xff") return fail(why, name + " is not a JPEG picture");
    size_t at = 2;
    while (at + 9 < d.size()) {
        if (static_cast<unsigned char>(d[at]) != 0xFF) break;
        const auto marker = static_cast<unsigned char>(d[at + 1]);
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            at += 2;
            continue;
        }
        const uint32_t length = be(d, at + 2, 2);
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            w = static_cast<int>(be(d, at + 7, 2));
            h = static_cast<int>(be(d, at + 5, 2));
            return true;
        }
        at += 2 + length;
    }
    return fail(why, name + " is not a JPEG picture the board can read");
}

bool check_manifest(const json::Value& m, std::string& why) {
    if (!m.is_object() || !m["format"].is_number() || m["format"].number() != 1)
        return fail(why, "this is not a Lite character file of format 1");
    if (!m["for"].is_string() || m["for"].string() != "lite")
        return fail(why, "this character was made for the Raspberry Pi or TV box device; convert it with Character Studio Lite");
    if (!m["id"].is_string() || !Characters::valid_id(m["id"].string()))
        return fail(why, "the character id must be 1-48 lowercase letters, digits or dashes");
    const size_t name = m["name"].is_string() ? to_u32(py_strip(m["name"].string())).size() : 0;
    if (name < 1 || name > 60) return fail(why, "the character needs a name of 1 to 60 characters");
    return true;
}

bool check_movement(std::string_view text, std::string_view lpup, std::string& why) {
    json::Value settings, index;
    json::parse(text, settings);
    if (!settings.is_object()) return fail(why, "visual/puppet.map.json must be an object of controls");
    json::parse(lpup.substr(16, le32(lpup, 8)), index);
    std::vector<std::string> names;
    for (const auto& p : index["params"].items())
        if (p["name"].is_string()) names.push_back(p["name"].string());
    for (const auto& [control, target] : settings.members()) {
        if (target.is_null()) continue;
        if (!target.is_object() || !target["param"].is_string())
            return fail(why, "visual/puppet.map.json: " + control + " must name a setting (\"param\") or be null");
        if (std::find(names.begin(), names.end(), target["param"].string()) == names.end())
            return fail(why, "visual/puppet.map.json: " + control + " names a setting the puppet does not have (" +
                                 target["param"].string() + ")");
    }
    return true;
}

// ----- Standard's patterns for keys

bool word(char32_t c) { return py_is_letter(c) || (c >= '0' && c <= '9') || c == '_'; }
bool alnum_ascii(char32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool key_char(char32_t c) { return alnum_ascii(c) || c == '_' || c == '-'; }
bool hex_lower(char32_t c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
char32_t lower(char32_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

size_t run(const std::u32string& u, size_t at, bool (*ok)(char32_t)) {
    size_t n = 0;
    while (at + n < u.size() && ok(u[at + n])) ++n;
    return n;
}
bool at_word_start(const std::u32string& u, size_t at) { return at == 0 || !word(u[at - 1]); }
bool literal(const std::u32string& u, size_t at, std::u32string_view text, bool fold = false) {
    if (at + text.size() > u.size()) return false;
    for (size_t k = 0; k < text.size(); ++k)
        if ((fold ? lower(u[at + k]) : u[at + k]) != text[k]) return false;
    return true;
}
bool space(char32_t c) { return is_space(c); }

}  // namespace

bool contains_secret(std::string_view text) {
    const std::u32string u = to_u32(text);
    for (size_t i = 0; i < u.size(); ++i) {
        // sk-(ant-|proj-)?[A-Za-z0-9_\-]{20,}   (the optional part is itself made of those characters)
        if (literal(u, i, U"sk-") && run(u, i + 3, key_char) >= 20) return true;
        if (at_word_start(u, i)) {
            if (literal(u, i, U"sk_car_") && run(u, i + 7, key_char) >= 16) return true;
            if (literal(u, i, U"sk_") && run(u, i + 3, hex_lower) >= 32) return true;
            if (literal(u, i, U"AIza") && run(u, i + 4, key_char) >= 30) return true;
            if (literal(u, i, U"gsk_") && run(u, i + 4, alnum_ascii) >= 20) return true;
            if (literal(u, i, U"xai-") && run(u, i + 4, alnum_ascii) >= 20) return true;
            for (std::u32string_view a : {U"sk_", U"pk_"})
                for (std::u32string_view b : {U"live_", U"test_"})
                    if (literal(u, i, a) && literal(u, i + 3, b) && run(u, i + 3 + b.size(), alnum_ascii) >= 16) return true;
            // (?i)\b(api[_-]?key|xi-api-key)\s*[:=]\s*[A-Za-z0-9_\-]{16,}
            for (std::u32string_view name : {U"apikey", U"api_key", U"api-key", U"xi-api-key"}) {
                if (!literal(u, i, name, true)) continue;
                size_t k = i + name.size();
                k += run(u, k, space);
                if (k < u.size() && (u[k] == U':' || u[k] == U'=')) {
                    ++k;
                    k += run(u, k, space);
                    if (run(u, k, key_char) >= 16) return true;
                }
            }
        }
        // (?i)"(api[_-]?key|secret|token|password|authorization)"\s*:\s*"[^"]{8,}"
        if (u[i] == U'"') {
            for (std::u32string_view name : {U"apikey", U"api_key", U"api-key", U"secret", U"token", U"password", U"authorization"}) {
                if (!literal(u, i + 1, name, true) || !literal(u, i + 1 + name.size(), U"\"")) continue;
                size_t k = i + 2 + name.size();
                k += run(u, k, space);
                if (k >= u.size() || u[k] != U':') continue;
                ++k;
                k += run(u, k, space);
                if (k >= u.size() || u[k] != U'"') continue;
                size_t n = 0;
                while (k + 1 + n < u.size() && u[k + 1 + n] != U'"') ++n;
                if (n >= 8 && k + 1 + n < u.size()) return true;
            }
        }
    }
    return false;
}

bool check_character(const std::map<std::string, std::string>& files, std::string& why) {
    for (const auto& [name, data] : files) {
        auto limit = allowed().find(name);
        if (limit == allowed().end()) return fail(why, "a Lite character holds no file called " + name);
        if (data.size() > limit->second) return fail(why, name + " is too large");
        if (ends_with(name, ".json") || ends_with(name, ".md")) {
            if (!valid_utf8(data)) return fail(why, name + " is not UTF-8 text");
            if (contains_secret(data)) return fail(why, name + " appears to contain an API key or password; it was refused");
            json::Value v;
            std::string error;
            if (ends_with(name, ".json") && !json::parse(data, v, &error))
                return fail(why, name + " is not valid JSON (" + error + ")");
        }
    }
    for (const char* name : {"manifest.json", "persona.md", "visual/lite.lpup"})
        if (!files.count(name)) return fail(why, std::string("a Lite character needs ") + name);
    json::Value manifest;
    json::parse(files.at("manifest.json"), manifest);
    if (!check_manifest(manifest, why) || !check_lpup(files.at("visual/lite.lpup"), why)) return false;
    const bool jpg = files.count("ui/background.jpg") > 0, png = files.count("ui/background.png") > 0;
    if (jpg && png) return fail(why, "a Lite character has one picture behind it, not two");
    for (const char* name : {"ui/background.jpg", "ui/background.png"}) {
        auto it = files.find(name);
        if (it == files.end()) continue;
        int w = 0, h = 0;
        if (!picture_size(name, it->second, w, h, why)) return false;
        if (!(1 <= w && w <= kLargestBackground && 1 <= h && h <= kLargestBackground))
            return fail(why, std::string(name) + " is " + std::to_string(w) + " x " + std::to_string(h) + " pixels; at most " +
                                 std::to_string(kLargestBackground) + " on a side (Character Studio Lite makes it smaller)");
    }
    if (auto it = files.find("visual/puppet.map.json"); it != files.end())
        return check_movement(it->second, files.at("visual/lite.lpup"), why);
    return true;
}

bool open_character_file(std::string_view data, std::map<std::string, std::string>& files, std::string& why) {
    files.clear();
    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof zip);
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0))
        return fail(why, "this is not a character file (not a zip file)");
    bool ok = true;
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; ok && i < count; ++i) {
        if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) {
            ok = fail(why, "the character file is damaged");
            break;
        }
        const std::string name = st.m_filename;
        auto limit = allowed().find(name);
        if (limit == allowed().end()) {
            ok = fail(why, "a Lite character holds no file called " + name);
        } else if (st.m_uncomp_size > limit->second) {
            ok = fail(why, name + " is too large");
        } else if (st.m_comp_size &&
                   static_cast<double>(st.m_uncomp_size) / static_cast<double>(std::max<mz_uint64>(st.m_comp_size, 1)) > kMaxRatio) {
            ok = fail(why, name + " is suspiciously compressed; it was refused");
        } else {
            std::string bytes(static_cast<size_t>(st.m_uncomp_size), '\0');
            if (!mz_zip_reader_extract_to_mem(&zip, i, bytes.data(), bytes.size(), 0))   // its CRC-32 is checked
                ok = fail(why, name + " is damaged in the character file");
            else
                files[name] = std::move(bytes);
        }
    }
    mz_zip_reader_end(&zip);
    return ok && check_character(files, why);
}

// ----- the characters on the card

Characters::Characters(std::string folder) : folder_(std::move(folder)) { files::make_dirs(folder_); }

bool Characters::valid_id(std::string_view id) {
    if (id.empty() || id.size() > 48) return false;
    auto ok = [](char c, bool first) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (!first && c == '-'); };
    for (size_t i = 0; i < id.size(); ++i)
        if (!ok(id[i], i == 0)) return false;
    return true;
}

std::string Characters::dir(const std::string& id) const { return files::join(folder_, id); }

std::string Characters::file(const std::string& id, const std::string& name) const {
    return dir(id) + "/package/" + name;
}

std::vector<std::string> Characters::ids() {
    std::vector<std::string> out;
    for (const auto& name : files::list(folder_))
        if (valid_id(name) && files::exists(file(name, "manifest.json"))) out.push_back(name);
    return out;
}

bool Characters::manifest(const std::string& id, json::Value& out) {
    std::string text;
    return valid_id(id) && files::read(file(id, "manifest.json"), text) && json::parse(text, out) && out.is_object();
}

bool Characters::read(const std::string& id, const std::string& name, std::string& out) {
    return valid_id(id) && allowed().count(name) && files::read(file(id, name), out);
}

std::string Characters::stamp(const std::string& id, const std::string& name) {
    return valid_id(id) && allowed().count(name) ? files::stamp(file(id, name)) : "";
}

bool Characters::export_file(const std::string& id, std::string& out) {
    if (!valid_id(id) || !files::exists(file(id, "manifest.json"))) return false;
    ZipInMemory zip;   // a character at a time: the largest is a few MB
    std::string bytes;
    for (const auto& [name, limit] : allowed()) {
        (void)limit;
        if (files::read(file(id, name), bytes)) zip.add(name, bytes);
    }
    out = zip.finish();
    return true;
}

std::vector<json::Value> Characters::list() {
    std::vector<json::Value> out;
    for (const auto& id : ids()) {
        json::Value m;
        if (!manifest(id, m)) continue;
        json::Value c = json::Value::make_object();
        c.set("id", json::Value::make_string(id));
        c.set("name", m["name"].is_string() ? m["name"] : json::Value::make_string(id));
        c.set("kind", m["kind"]);
        c.set("author", m["author"].is_string() ? m["author"] : json::Value::make_string(""));
        c.set("capabilities", m["capabilities"].is_object() ? m["capabilities"] : json::Value::make_object());
        c.set("licence", m["licence"].is_string() ? m["licence"] : json::Value::make_string(""));
        c.set("licence_note", m["licence_note"].is_string() ? m["licence_note"] : json::Value::make_string(""));
        c.set("drawing", json::Value::make_string("lite"));
        c.set("preview", json::Value::make_bool(files::exists(file(id, "preview.png"))));
        out.push_back(std::move(c));
    }
    return out;
}

std::string Characters::persona(const std::string& id) {
    std::string text;
    return read(id, "persona.md", text) ? text : "";
}

bool Characters::set_persona(const std::string& id, std::string_view text, std::string& why) {
    if (!valid_id(id) || !files::exists(file(id, "manifest.json"))) return fail(why, "no such character");
    if (text.size() > kMaxText) return fail(why, "the persona is too long");
    if (contains_secret(text)) return fail(why, "the persona appears to contain an API key; it was not saved");
    return files::write(file(id, "persona.md"), text) || fail(why, "the persona could not be saved");
}

bool Characters::install(std::string_view data, bool replace, std::string& id, std::string& why, std::string_view today) {
    std::map<std::string, std::string> package;
    if (!open_character_file(data, package, why)) return false;
    json::Value m;
    json::parse(package.at("manifest.json"), m);
    id = m["id"].string();
    const std::string target = dir(id), staging = files::join(folder_, ".install-" + id), old = target + ".old";
    const bool present = files::exists(file(id, "manifest.json"));
    if (present && !replace) return fail(why, "a character with the id '" + id + "' is already installed");
    files::remove_tree(staging);
    bool ok = true;
    for (const auto& [name, bytes] : package) {
        const std::string path = staging + "/package/" + name;
        ok = ok && files::make_dirs(path.substr(0, path.rfind('/'))) && files::write(path, bytes);
    }
    // What was chosen for it on this device stays.
    std::string kept;
    if (ok && files::read(target + "/device.json", kept)) ok = files::write(staging + "/device.json", kept);
    if (ok) {
        files::remove_tree(old);
        if (files::is_dir(target)) ok = files::rename(target, old);
        ok = ok && files::rename(staging, target);
        files::remove_tree(old);
    }
    if (!ok) {
        files::remove_tree(staging);
        return fail(why, "the character could not be written to the card");
    }
    if (!device_settings(id)["arrived"].is_string()) {
        // The day it arrived, for its anniversaries; a restored backup brings the first one.
        json::Value arrived = json::Value::make_object();
        arrived.set("arrived", json::Value::make_string(std::string(today)));
        set_device_settings(id, arrived);
    }
    return true;
}

bool Characters::remove(const std::string& id) { return valid_id(id) && files::remove_tree(dir(id)); }

json::Value Characters::device_settings(const std::string& id) {
    std::string text;
    json::Value v;
    if (valid_id(id) && files::read(dir(id) + "/device.json", text) && json::parse(text, v) && v.is_object()) return v;
    return json::Value::make_object();
}

json::Value Characters::set_device_settings(const std::string& id, const json::Value& changes) {
    json::Value current = device_settings(id);
    for (const auto& [k, v] : changes.members()) current.set(k, v);
    if (valid_id(id)) files::write(dir(id) + "/device.json", json::dump(current));
    return current;
}

}  // namespace lite::core
