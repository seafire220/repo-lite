#include "lite/core/updates.hpp"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <span>
#include <utility>

#include "lite/core/crypto.hpp"
#include "lite/core/files.hpp"

extern "C" {
#include "tweetnacl.h"
}

// TweetNaCl asks for random bytes when it makes keys (the device never does; it only checks signatures), and its one
// file names this function: the board's hardware generator, or the computer's own.
extern "C" void randombytes(unsigned char* out, unsigned long long n) {
    lite::core::crypto::random_bytes(std::span<uint8_t>(out, static_cast<size_t>(n)));
}

namespace lite::core::updates {
namespace {

using json::Value;

// The products Standard knows, for saying whose an update is (Standard's PRODUCTS).
constexpr std::pair<const char*, const char*> kProducts[] = {{"companion", "the Raspberry Pi device"},
                                                             {"companion-tvbox", "a TV box"}};

constexpr const char* kFirmware = "firmware.bin";

// Python's str() of what a description says.
std::string py_str(const Value& v) {
    switch (v.kind()) {
        case Value::Kind::String: return v.string();
        case Value::Kind::Number: return json::number_text(v.number());
        case Value::Kind::Bool: return v.boolean() ? "True" : "False";
        case Value::Kind::Null: return "None";
        default: return json::dump(v);
    }
}

// Python's truth of a value.
bool truthy(const Value* v) {
    if (!v) return false;
    switch (v->kind()) {
        case Value::Kind::String: return !v->string().empty();
        case Value::Kind::Number: return v->number() != 0;
        case Value::Kind::Bool: return v->boolean();
        case Value::Kind::Null: return false;
        default: return v->size() > 0;
    }
}

// The value at `key`: the last given, as Python's json takes a name given twice.
const Value* last(const Value& object, std::string_view key) {
    const Value* found = nullptr;
    if (object.is_object())
        for (const auto& [name, value] : object.members())
            if (name == key) found = &value;
    return found;
}

// The value at `key`, or `fallback` when there is none (Python's dict.get).
Value get(const Value& object, std::string_view key, Value fallback = Value()) {
    const Value* v = last(object, key);
    return v ? *v : fallback;
}

// The first `n` characters of UTF-8 text (Python's text[:n]).
std::string first_chars(const std::string& text, size_t n) {
    size_t count = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80 && count++ == n) return text.substr(0, i);
    }
    return text;
}

// Python's int() of the size in latest.json (0 when it is not a number).
double whole_number(const Value& v) {
    if (v.is_number() && std::isfinite(v.number())) return std::max(0.0, std::trunc(v.number()));
    if (v.is_bool()) return v.boolean() ? 1 : 0;
    if (v.is_string()) {
        const std::string& s = v.string();
        if (!s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return std::strtod(s.c_str(), nullptr);
    }
    return 0;
}

// urllib.parse.urljoin for the addresses an update address names: a whole address, one from the server's root, or
// one beside latest.json.
std::string url_join(const std::string& base, const std::string& url) {
    const size_t scheme_end = url.find("://");
    if (scheme_end != std::string::npos && url.find('/') > scheme_end) return url;
    const size_t base_scheme = base.find("://");
    if (base_scheme == std::string::npos) return url;
    if (url.rfind("//", 0) == 0) return base.substr(0, base_scheme + 1) + url;
    const size_t host_end = base.find('/', base_scheme + 3);
    const std::string root = base.substr(0, host_end);
    if (url.empty()) return base;
    if (url[0] == '/') return root + url;
    std::string folder = host_end == std::string::npos ? root + "/" : base.substr(0, base.rfind('/') + 1);
    std::string rest = url;
    for (;;) {   // "./" and "../" as a browser takes them
        if (rest.rfind("./", 0) == 0) {
            rest.erase(0, 2);
        } else if (rest.rfind("../", 0) == 0) {
            rest.erase(0, 3);
            if (folder.size() > root.size() + 1) folder.erase(folder.rfind('/', folder.size() - 2) + 1);
        } else {
            break;
        }
    }
    return folder + rest;
}

std::string version_for_name(const std::string& version) {
    std::string out;
    for (char c : version)
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-') out += c;
    return out;
}

// ----- the tar file an update is (as Python's tarfile reads it: ustar, with pax and GNU long names)

struct Member {
    std::string name;
    bool file = true;
    size_t offset = 0, size = 0;
};

// Python's nti for a numeric field (octal text, or base-256 when its first byte says so).
bool number_field(const unsigned char* p, size_t n, uint64_t& out) {
    if (p[0] == 0x80 || p[0] == 0xFF) {
        if (p[0] == 0xFF) return false;   // negative: no size or checksum is
        uint64_t v = 0;
        for (size_t i = 1; i < n; ++i) {
            if (v >> 56) return false;
            v = v << 8 | p[i];
        }
        out = v;
        return true;
    }
    size_t end = 0;
    while (end < n && p[end] != 0) ++end;
    size_t a = 0, b = end;
    while (a < b && std::isspace(p[a])) ++a;
    while (b > a && std::isspace(p[b - 1])) --b;
    uint64_t v = 0;
    for (size_t i = a; i < b; ++i) {
        if (p[i] < '0' || p[i] > '7' || (v >> 60)) return false;
        v = v * 8 + (p[i] - '0');
    }
    out = v;
    return true;
}

std::string text_field(const unsigned char* p, size_t n) {
    size_t end = 0;
    while (end < n && p[end] != 0) ++end;
    return std::string(reinterpret_cast<const char*>(p), end);
}

bool read_at(std::FILE* f, size_t offset, size_t size, std::string& out) {
    out.assign(size, '\0');
    if (std::fseek(f, static_cast<long>(offset), SEEK_SET) != 0) return false;
    return size == 0 || std::fread(out.data(), 1, size, f) == size;
}

// The members, in order. False when the file does not start as a tar file (Python's "not an update file"); a broken
// header later ends the list, as Python's tarfile takes it.
bool tar_members(std::FILE* f, size_t total, std::vector<Member>& out) {
    size_t offset = 0;
    std::string long_name;
    bool have_long_name = false;
    uint64_t pax_size = 0;
    bool have_pax_size = false;
    for (;;) {
        unsigned char h[512];
        const bool first = offset == 0;
        if (offset + 512 > total || std::fseek(f, static_cast<long>(offset), SEEK_SET) != 0 ||
            std::fread(h, 1, 512, f) != 512)
            return !first;   // an empty or cut-short first header: not a tar file
        if (std::all_of(std::begin(h), std::end(h), [](unsigned char c) { return c == 0; })) return true;
        uint64_t checksum = 0, size = 0;
        long unsigned_sum = 256, signed_sum = 256;
        for (size_t i = 0; i < 512; ++i) {
            if (i >= 148 && i < 156) continue;
            unsigned_sum += h[i];
            signed_sum += static_cast<signed char>(h[i]);
        }
        if (!number_field(h + 148, 8, checksum) ||
            (static_cast<long>(checksum) != unsigned_sum && static_cast<long>(checksum) != signed_sum) ||
            !number_field(h + 124, 12, size))
            return !first;
        const char type = static_cast<char>(h[156]);
        std::string name = text_field(h, 100);
        const std::string prefix = text_field(h + 345, 155);
        const bool ustar = std::memcmp(h + 257, "ustar\0", 6) == 0;
        const size_t data = offset + 512;
        const size_t next = data + static_cast<size_t>((size + 511) / 512 * 512);
        if (size > total) return !first;
        if (type == 'L') {   // a GNU long name, for the member after it
            std::string raw;
            if (!read_at(f, data, static_cast<size_t>(size), raw)) return !first;
            long_name = raw.substr(0, raw.find('\0'));
            have_long_name = true;
            offset = next;
            continue;
        }
        if (type == 'x' || type == 'g') {   // pax records ("27 path=a/long/name\n"), for the next member (x) or all (g)
            std::string raw;
            if (!read_at(f, data, static_cast<size_t>(size), raw)) return !first;
            for (size_t pos = 0; pos < raw.size();) {
                const size_t space = raw.find(' ', pos);
                if (space == std::string::npos) break;
                const size_t length = static_cast<size_t>(std::strtoul(raw.c_str() + pos, nullptr, 10));
                if (length == 0 || pos + length > raw.size()) break;
                const std::string record = raw.substr(space + 1, pos + length - space - 2);
                const size_t eq = record.find('=');
                if (type == 'x' && eq != std::string::npos) {
                    const std::string key = record.substr(0, eq), value = record.substr(eq + 1);
                    if (key == "path") {
                        long_name = value;
                        have_long_name = true;
                    } else if (key == "size") {
                        pax_size = std::strtoull(value.c_str(), nullptr, 10);
                        have_pax_size = true;
                    }
                }
                pos += length;
            }
            offset = next;
            continue;
        }
        if (!prefix.empty() && ustar) name = prefix + "/" + name;
        if (have_long_name) name = long_name;
        if (have_pax_size) size = pax_size;
        have_long_name = have_pax_size = false;
        Member m;
        m.file = (type == '0' || type == '7' || (type == '\0' && (name.empty() || name.back() != '/')));
        if (!m.file) {
            while (name.size() > 1 && name.back() == '/') name.pop_back();
        }
        m.name = name;
        m.offset = data;
        m.size = static_cast<size_t>(size);
        if (m.file && data + m.size > total) return !first;   // cut short
        offset = m.file ? data + (m.size + 511) / 512 * 512 : next;
        out.push_back(std::move(m));
    }
}

}  // namespace

std::vector<long long> version_key(std::string_view version) {
    if (version.empty()) version = "0";
    std::vector<long long> parts;
    size_t start = 0;
    for (size_t i = 0; i <= version.size(); ++i) {
        if (i < version.size() && version[i] != '.' && version[i] != '-' && version[i] != '+') continue;
        const std::string_view piece = version.substr(start, i - start);
        long long n = 0;
        const bool digits = !piece.empty() && std::all_of(piece.begin(), piece.end(), [](char c) { return c >= '0' && c <= '9'; });
        if (digits) {
            for (char c : piece) n = n > (LLONG_MAX - 9) / 10 ? LLONG_MAX : n * 10 + (c - '0');
        }
        parts.push_back(digits ? n : 0);
        start = i + 1;
    }
    while (parts.size() > 1 && parts.back() == 0) parts.pop_back();
    return parts;
}

bool newer(std::string_view version, std::string_view than) { return version_key(version) > version_key(than); }

bool public_key(std::string_view pem, std::array<uint8_t, 32>& out) {
    constexpr std::string_view begin = "-----BEGIN PUBLIC KEY-----", end = "-----END PUBLIC KEY-----";
    const size_t a = pem.find(begin);
    if (a == std::string_view::npos) return false;
    const size_t b = pem.find(end, a + begin.size());
    if (b == std::string_view::npos) return false;
    std::string der;
    if (!crypto::base64_decode(pem.substr(a + begin.size(), b - a - begin.size()), der)) return false;
    // SubjectPublicKeyInfo for Ed25519 (RFC 8410): the algorithm 1.3.101.112, then the key's 32 bytes.
    static constexpr unsigned char kPrefix[] = {0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00};
    if (der.size() != sizeof kPrefix + 32 || std::memcmp(der.data(), kPrefix, sizeof kPrefix) != 0) return false;
    std::memcpy(out.data(), der.data() + sizeof kPrefix, 32);
    return true;
}

bool verify(std::string_view message, std::string_view signature, const std::array<uint8_t, 32>& key) {
    if (signature.size() != 64 || message.size() > kMaxManifest) return false;   // (only manifests are checked)
    std::vector<unsigned char> signed_message(64 + message.size()), opened(64 + message.size());
    std::copy(signature.begin(), signature.end(), signed_message.begin());
    std::copy(message.begin(), message.end(), signed_message.begin() + 64);
    unsigned long long length = 0;
    return crypto_sign_ed25519_tweet_open(opened.data(), &length, signed_message.data(), signed_message.size(),
                                          key.data()) == 0;
}

std::string firmware_version(std::string_view image) {
    if (image.size() < 80) return "";
    const auto* b = reinterpret_cast<const unsigned char*>(image.data());
    // The image's header (magic 0xE9) and its first segment's, then the app description (magic 0xABCD5432) with the
    // version at 16 bytes in.
    const uint32_t magic = b[32] | b[33] << 8 | b[34] << 16 | static_cast<uint32_t>(b[35]) << 24;
    if (b[0] != 0xE9 || magic != 0xABCD5432u) return "";
    const std::string_view field = image.substr(48, 32);
    return std::string(field.substr(0, field.find('\0')));
}

bool read_update(const std::string& path, const std::array<uint8_t, 32>* key, std::string_view installed, Checked& out,
                 std::string& why) {
    out = Checked{};
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        why = "the update file is missing";
        return false;
    }
    struct Close {
        std::FILE* f;
        ~Close() { std::fclose(f); }
    } close{f};
    long total = -1;
    if (std::fseek(f, 0, SEEK_END) == 0) total = std::ftell(f);
    if (total < 0) {
        why = "the update file is missing";
        return false;
    }
    if (static_cast<size_t>(total) > kMaxUpdate) {
        why = "the update file is too large";
        return false;
    }
    std::vector<Member> list;
    if (!tar_members(f, static_cast<size_t>(total), list)) {
        why = "this is not an update file";
        return false;
    }
    // What an update holds: its description, its signature, and its contents (Lite's firmware; Standard's software or
    // whole system, so that one of those is refused as Standard's rather than as broken).
    std::map<std::string, Member> members;
    for (const Member& m : list) {
        if ((m.name != "manifest.json" && m.name != "manifest.sig" && m.name != kFirmware && m.name != "payload.tar.gz" &&
             m.name != "system.tar.xz") ||
            !m.file) {
            why = "the update file holds something it should not (" + m.name + ")";
            return false;
        }
        members[m.name] = m;
    }
    const bool system = members.count("system.tar.xz") > 0;
    const std::string contents = system ? "system.tar.xz" : members.count("payload.tar.gz") ? "payload.tar.gz" : kFirmware;
    if (members.size() != 3 || !members.count("manifest.json") || !members.count("manifest.sig") || !members.count(contents)) {
        why = "the update file is incomplete";
        return false;
    }
    if (members["manifest.json"].size > kMaxManifest || members["manifest.sig"].size > 1024) {
        why = "the update file is not laid out as an update";
        return false;
    }
    std::string manifest_bytes, signature;
    if (!read_at(f, members["manifest.json"].offset, members["manifest.json"].size, manifest_bytes) ||
        !read_at(f, members["manifest.sig"].offset, members["manifest.sig"].size, signature)) {
        why = "the update file is incomplete";
        return false;
    }
    if (!key || !verify(manifest_bytes, signature, *key)) {
        why = "the update is not signed by this device's maker; it was refused";
        return false;
    }
    Value manifest;
    if (!json::parse(manifest_bytes, manifest)) {
        why = "the update's description cannot be read";
        return false;
    }
    const Value format = get(manifest, "format");
    if (!manifest.is_object() || !((format.is_number() && format.number() == 1) || (format.is_bool() && format.boolean()))) {
        why = "the update is not for this device";
        return false;
    }
    const Value kind = get(manifest, "kind");
    if ((kind.is_string() && kind.string() == "system") != system) {
        why = "the update is not laid out as its description says; it was refused";
        return false;
    }
    const Value product = get(manifest, "product");
    if (!(product.is_string() && product.string() == kProduct)) {
        for (const auto& [name, label] : kProducts) {
            if (product.is_string() && product.string() == name) {
                why = std::string("the update is for ") + label + ", not this device";
                return false;
            }
        }
        why = "the update is not for this device";
        return false;
    }
    if (contents != kFirmware) {   // Lite's product, with Standard's contents
        why = "the update is not laid out as its description says; it was refused";
        return false;
    }
    const std::string version = py_str(get(manifest, "version", Value::make_string("")));
    if (!newer(version, installed)) {
        why = "the update (" + (version.empty() ? std::string("?") : version) + ") is not newer than this software (" +
              std::string(installed) + ")";
        return false;
    }
    const Value* min_version = last(manifest, "min_version");
    if (truthy(min_version) && newer(py_str(*min_version), installed)) {
        why = "this update needs version " + py_str(*min_version) + " or later installed first";
        return false;
    }
    const Member& firmware = members[kFirmware];
    crypto::Sha256 digest;
    std::string start;
    if (std::fseek(f, static_cast<long>(firmware.offset), SEEK_SET) != 0) {
        why = "the update file is incomplete";
        return false;
    }
    std::vector<char> buffer(16 * 1024);
    for (size_t left = firmware.size; left > 0;) {
        const size_t n = std::fread(buffer.data(), 1, std::min(left, buffer.size()), f);
        if (n == 0) {
            why = "the update file is incomplete";
            return false;
        }
        digest.update(std::string_view(buffer.data(), n));
        if (start.size() < 256) start.append(buffer.data(), std::min(n, 256 - start.size()));
        left -= n;
    }
    const Value expected = get(manifest, "firmware_sha256");
    if (!expected.is_string() || crypto::hex(digest.finish()) != expected.string()) {
        why = "the update's contents do not match its signed description; it was refused";
        return false;
    }
    // The firmware says which version it is, and the board reports that once it runs: it must be the one described.
    if (firmware_version(start) != version) {
        why = "the update is not laid out as its description says; it was refused";
        return false;
    }
    out.version = version;
    out.notes = first_chars(py_str(get(manifest, "notes", Value::make_string(""))), 2000);
    out.size = static_cast<size_t>(total);
    out.firmware_offset = firmware.offset;
    out.firmware_size = firmware.size;
    return true;
}

// ----- the device's side

Updates::Updates(std::string folder, std::string version, std::string address, std::string_view key, Net* net,
                 Installer* installer)
    : folder_(std::move(folder)), version_(std::move(version)), address_(std::move(address)), net_(net),
      installer_(installer) {
    if (version_.empty()) version_ = "0";
    has_key_ = public_key(key, key_);
    files::make_dirs(folder_);
}

Value Updates::load(const char* name) {
    std::string text;
    Value v;
    if (files::read(files::join(folder_, name), text) && json::parse(text, v) && v.is_object()) return v;
    return Value::make_object();
}

void Updates::store(const char* name, const Value& value) { files::write(files::join(folder_, name), json::dump(value)); }

void Updates::save(std::initializer_list<std::pair<const char*, Value>> changes) {
    Value state = load("state.json");
    for (const auto& [k, v] : changes) state.set(k, v);
    store("state.json", state);
}

void Updates::set_status(double now, const char* state, std::initializer_list<std::pair<const char*, Value>> more) {
    Value status = Value::make_object();
    for (const auto& [k, v] : more) status.set(k, v);
    status.set("state", Value::make_string(state));
    status.set("time", Value::make_number(std::floor(now)));
    store("status.json", status);
}

Value Updates::installer_status() {
    std::lock_guard lock(mutex_);
    return load("status.json");
}

void Updates::forget_error() {
    std::lock_guard lock(mutex_);
    save({{"error", Value()}});
}

std::string Updates::previous() {
    if (!installer_) return "";
    const std::string other = installer_->other();
    return !other.empty() && newer(version_, other) ? other : "";
}

Value Updates::status() {
    std::lock_guard lock(mutex_);
    const Value state = load("state.json");
    Value ready = get(state, "ready");
    const Value path = get(ready, "path");
    if (ready.is_object() &&
        !(path.is_string() && files::exists(path.string()) && newer(py_str(get(ready, "version")), version_)))
        ready = Value();
    Value found = get(state, "found");
    if (found.is_object() && !newer(py_str(get(found, "version")), version_)) found = Value();
    Value out = Value::make_object();
    out.set("version", Value::make_string(version_));
    out.set("can_update", Value::make_bool(can_update()));
    out.set("online", Value::make_bool(online()));
    out.set("checked", get(state, "checked"));
    out.set("found", found.is_object() ? found : Value());
    if (ready.is_object()) {
        Value r = Value::make_object();
        for (const char* k : {"version", "notes", "kind", "size"})
            r.set(k, get(ready, k, std::string_view(k) == "kind" ? Value::make_string("software") : Value()));
        out.set("ready", r);
    } else {
        out.set("ready", Value());
    }
    out.set("error", get(state, "error"));
    out.set("installer", load("status.json"));
    const std::string back = previous();
    out.set("previous", Value::make_bool(!back.empty()));
    out.set("previous_version", back.empty() ? Value() : Value::make_string(back));
    return out;
}

bool Updates::check(double now, Value& found, std::string& why, const std::atomic<bool>& stop) {
    found = Value();
    if (!installer_) {
        why = "this copy of the software cannot be updated from here";
        return false;
    }
    if (address_.empty() || !has_key_ || !net_) {
        why = "this software has no update address set";
        return false;
    }
    Request request;
    request.method = "GET";
    request.url = address_;
    std::string body;
    const Answer answer = fetch(*net_, request, body, stop, 256 * 1024);
    if (answer.status == 404) {
        // Nothing published there yet (a GitHub repository's latest release answers 404 until its first): up to date.
        std::lock_guard lock(mutex_);
        save({{"checked", Value::make_number(std::floor(now))}, {"found", Value()}, {"error", Value()}});
        return true;
    }
    if (answer.status == 0) {
        why = "the update address could not be reached (" + answer.error + ")";
        return false;
    }
    if (answer.status != 200) {
        why = "the update address answered " + std::to_string(answer.status);
        return false;
    }
    Value latest;
    if (!json::parse(body, latest) || !latest.is_object() || !last(latest, "version") || !last(latest, "url")) {
        why = "the update address did not describe an update";
        return false;
    }
    const std::string version = py_str(get(latest, "version"));
    if (newer(version, version_)) {
        found = Value::make_object();
        found.set("version", Value::make_string(version));
        found.set("url", Value::make_string(url_join(address_, py_str(get(latest, "url")))));
        found.set("sha256", Value::make_string(py_str(get(latest, "sha256", Value::make_string("")))));
        found.set("size", Value::make_number(truthy(last(latest, "size")) ? whole_number(get(latest, "size")) : 0));
        found.set("notes", Value::make_string(first_chars(py_str(get(latest, "notes", Value::make_string(""))), 2000)));
        const Value kind = get(latest, "kind");
        found.set("kind", Value::make_string(kind.is_string() && kind.string() == "system" ? "system" : "software"));
    }
    std::lock_guard lock(mutex_);
    save({{"checked", Value::make_number(std::floor(now))}, {"found", found}, {"error", Value()}});
    return true;
}

bool Updates::download(const Value& found, const std::atomic<bool>& stop, Checked& out, std::string& why) {
    if (!net_) {
        why = "this software has no update address set";
        return false;
    }
    const double size = get(found, "size").number(0);
    if (size > 0 && size > static_cast<double>(kMaxUpdate)) {
        why = "the update is too large";
        return false;
    }
    const std::string part = files::join(folder_, "download.part");
    std::FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) {
        why = "the download failed (the card could not be written)";
        return false;
    }
    crypto::Sha256 digest;
    size_t got = 0;
    bool too_large = false, unwritten = false;
    Request request;
    request.method = "GET";
    request.url = get(found, "url").is_string() ? found["url"].string() : std::string();
    const Answer answer = net_->send(
        request,
        [&](int status, std::string_view bytes) {
            if (status != 200) return false;   // (the body of a refusal is not kept)
            got += bytes.size();
            if (got > kMaxUpdate) {
                too_large = true;
                return false;
            }
            digest.update(bytes);
            if (std::fwrite(bytes.data(), 1, bytes.size(), f) != bytes.size()) {
                unwritten = true;
                return false;
            }
            return !stop.load();
        },
        stop);
    const bool closed = std::fclose(f) == 0;
    auto fail = [&](std::string message) {
        files::remove(part);
        why = std::move(message);
        return false;
    };
    if (too_large) return fail("the update is too large");
    if (answer.status == 0) return fail("the download failed (" + answer.error + ")");
    if (answer.status != 200) return fail("the update could not be downloaded (" + std::to_string(answer.status) + ")");
    if (unwritten || !closed) return fail("the download failed (the card could not be written)");
    if (stop.load()) return fail("the download failed (stopped)");
    const Value sha = get(found, "sha256");
    if (truthy(&sha) && crypto::hex(digest.finish()) != py_str(sha)) return fail("the downloaded update is damaged");
    return accept(part, out, why);
}

bool Updates::accept(const std::string& path, Checked& out, std::string& why) {
    std::lock_guard lock(mutex_);
    if (!read_update(path, has_key_ ? &key_ : nullptr, version_, out, why)) {
        files::remove(path);
        save({{"error", Value::make_string(why)}});
        return false;
    }
    const std::string target = files::join(folder_, "companion-lite-" + version_for_name(out.version) + ".update");
    for (const std::string& name : files::list(folder_)) {   // one waiting update at a time
        const std::string other = files::join(folder_, name);
        if (name.size() > 7 && name.compare(name.size() - 7, 7, ".update") == 0 && other != target) files::remove(other);
    }
    if (target != path) {
        if (files::exists(target)) files::remove(target);
        if (!files::rename(path, target)) {
            files::remove(path);
            why = "the update could not be kept on the card";
            save({{"error", Value::make_string(why)}});
            return false;
        }
    }
    Value ready = Value::make_object();
    ready.set("path", Value::make_string(target));
    ready.set("version", Value::make_string(out.version));
    ready.set("notes", Value::make_string(out.notes));
    ready.set("kind", Value::make_string("software"));
    ready.set("size", Value::make_number(static_cast<double>(out.size)));
    save({{"ready", ready}, {"error", Value()}});
    return true;
}

bool Updates::install(double now, std::string& version, std::string& why) {
    if (!installer_) {
        why = "this copy of the software cannot be updated from here";
        return false;
    }
    std::unique_lock lock(mutex_);
    const Value ready = get(load("state.json"), "ready");
    const std::string path = get(ready, "path").is_string() ? ready["path"].string() : std::string();
    if (!ready.is_object() || path.empty() || !files::exists(path)) {
        why = "no update is ready to install";
        return false;
    }
    // Checked again just before it goes in (as Standard's installer does): the card may have changed since.
    Checked c;
    std::string refused;
    if (!read_update(path, has_key_ ? &key_ : nullptr, version_, c, refused)) {
        files::remove(path);
        save({{"ready", Value()}, {"error", Value::make_string(refused)}});
        why = "the update was refused: " + refused;
        set_status(now, "failed", {{"message", Value::make_string(why)}});
        return false;
    }
    lock.unlock();   // (writing the firmware takes a while: the page can still ask how it is going)
    std::string failed;
    const bool installed = installer_->install(path, c.firmware_offset, c.firmware_size, failed);
    lock.lock();
    if (!installed) {
        why = "the update could not be installed: " + failed;
        set_status(now, "failed", {{"version", Value::make_string(c.version)}, {"message", Value::make_string(why)}});
        return false;
    }
    set_status(now, "installing", {{"version", Value::make_string(c.version)}, {"previous", Value::make_string(version_)}});
    version = c.version;
    return true;
}

bool Updates::go_back(double now, std::string& why) {
    std::lock_guard lock(mutex_);
    const std::string back = previous();
    if (back.empty()) {
        why = "there is no earlier version to go back to";
        return false;
    }
    std::string failed;
    if (!installer_->go_back(failed)) {
        why = "the device could not go back to version " + back + " (" + failed + ")";
        return false;
    }
    set_status(now, "installing", {{"kind", Value::make_string("rollback")},
                                   {"version", Value::make_string(back)},
                                   {"previous", Value::make_string(version_)},
                                   {"message", Value::make_string("Going back to version " + back + "…")}});
    return true;
}

void Updates::started(double now) {
    std::lock_guard lock(mutex_);
    const Value status = load("status.json");
    if (get(status, "state").string() != "installing") return;
    const std::string wanted = py_str(get(status, "version")), before = py_str(get(status, "previous"));
    if (wanted == version_) return;   // started: kept once it has run properly a while (running)
    // The board started the version before again: the one installed stopped before it was running.
    constexpr const char* kWhy = "it stopped before it was running";
    if (get(status, "kind").string() == "rollback") {
        set_status(now, "failed", {{"message", Value::make_string(std::string("the earlier version did not start properly (") +
                                                                  kWhy + "); kept this one")}});
    } else {
        set_status(now, "rolled back",
                   {{"version", Value::make_string(wanted)},
                    {"previous", Value::make_string(before)},
                    {"message", Value::make_string("Version " + wanted + " did not start properly (" + kWhy +
                                                   "), so the device went back to " + version_ + ".")}});
    }
}

void Updates::running(double now) {
    if (installer_) installer_->keep();
    std::lock_guard lock(mutex_);
    const Value status = load("status.json");
    if (get(status, "state").string() != "installing" || py_str(get(status, "version")) != version_) return;
    const std::string before = py_str(get(status, "previous"));
    if (get(status, "kind").string() == "rollback") {
        set_status(now, "installed", {{"version", Value::make_string(version_)},
                                      {"message", Value::make_string("Went back to version " + version_ + ".")}});
        return;
    }
    set_status(now, "installed", {{"version", Value::make_string(version_)},
                                  {"previous", Value::make_string(before)},
                                  {"message", Value::make_string("Updated from " + before + " to " + version_ + ".")}});
    // The update is in: its file goes (as Standard's installer removes it).
    const Value ready = get(load("state.json"), "ready");
    if (ready.is_object() && get(ready, "path").is_string() && !newer(py_str(get(ready, "version")), version_)) {
        files::remove(ready["path"].string());
        save({{"ready", Value()}});
    }
}

}  // namespace lite::core::updates
