#include "lite/core/cloning.hpp"

#include <algorithm>
#include <array>

#include "lite/core/crypto.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/json.hpp"

namespace lite::core::cloning {

using json::Value;

namespace {

constexpr const char* kElevenLabs = "https://api.elevenlabs.io/v1";
constexpr const char* kCartesia = "https://api.cartesia.ai";
constexpr const char* kCartesiaVersion = "2026-08-14";
constexpr const char* kFishAudio = "https://api.fish.audio";
constexpr const char* kInworld = "https://api.inworld.ai";
constexpr const char* kMiniMax = "https://api.minimax.io/v1";

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string upper_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}

bool starts_with(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// Standard's _bearer and _inworld_auth: the key as given when it already says how it is sent.
std::string bearer(std::string_view key) {
    const std::string k = py_strip(key);
    return starts_with(lower_ascii(k), "bearer ") ? k : "Bearer " + k;
}

std::string inworld_auth(std::string_view key) {
    const std::string k = py_strip(key), l = lower_ascii(k);
    return starts_with(l, "basic ") || starts_with(l, "bearer ") ? k : "Basic " + k;
}

// Python's (name or "Voice")[:100].
std::string voice_name(std::string_view name) {
    std::u32string n = to_u32(name.empty() ? std::string_view("Voice") : name);
    if (n.size() > 100) n.resize(100);
    return to_utf8(n);
}

std::string base64(std::string_view data) {
    static constexpr char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        const uint32_t v = static_cast<uint8_t>(data[i]) << 16 | static_cast<uint8_t>(data[i + 1]) << 8 | static_cast<uint8_t>(data[i + 2]);
        for (int s : {18, 12, 6, 0}) out += abc[(v >> s) & 63];
    }
    if (i < data.size()) {
        uint32_t v = static_cast<uint8_t>(data[i]) << 16;
        if (i + 1 < data.size()) v |= static_cast<uint8_t>(data[i + 1]) << 8;
        out += abc[(v >> 18) & 63];
        out += abc[(v >> 12) & 63];
        out += i + 1 < data.size() ? abc[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

// A form as the services take a recording (multipart/form-data, as aiohttp's FormData sends it): text fields, and
// the recording among them.
struct Part {
    std::string name, value, filename, type;   // a file when filename is set
};

void form(Request& r, const std::vector<Part>& parts) {
    std::string boundary;
    for (int tries = 0;; ++tries) {   // one that the recording does not hold
        boundary = "LiteFormBoundary" + crypto::random_token(12);
        bool inside = false;
        for (const auto& p : parts) inside = inside || p.value.find(boundary) != std::string::npos;
        if (!inside || tries > 8) break;
    }
    std::string body;
    size_t size = 0;
    for (const auto& p : parts) size += p.value.size() + 200;
    body.reserve(size);
    for (const auto& p : parts) {
        body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + p.name + "\"";
        if (!p.filename.empty()) body += "; filename=\"" + p.filename + "\"\r\nContent-Type: " + p.type;
        body += "\r\n\r\n";
        body += p.value;
        body += "\r\n";
    }
    body += "--" + boundary + "--\r\n";
    r.headers.emplace_back("Content-Type", "multipart/form-data; boundary=" + boundary);
    r.body = std::move(body);
}

// How a request went, as Standard's: no answer, a refusal in the service's words, or the reply read as JSON (null
// when it is not).
Outcome answered(const std::string& label, const Fetch& fetch, const Request& r, Value& data) {
    std::string body;
    const Answer a = fetch(r, body);
    if (a.status == 0) return {false, label + " could not be reached (" + a.error + ")", true};
    if (a.status != 200 && a.status != 201) return status_error(label, a.status, body);
    if (!json::parse(body, data)) data = Value();
    return {};
}

// MiniMax refuses inside a reply of 200, with base_resp's status code (Standard's _minimax_check).
Outcome minimax_check(const Value& data) {
    if (!data.is_object()) return {};
    const Value& base = data["base_resp"];
    const Value& code = base["status_code"];
    if (!code.is_number() || code.number() == 0) return {};
    const Value& said = base["status_msg"];
    const std::string message = said.is_string() && !said.string().empty() ? said.string() : "request failed";
    const std::string c = json::number_text(code.number());
    const double n = code.number();
    if (n == 1004 || n == 2049) return {false, "MiniMax refused the key (" + message + "). Check the key in Settings.", false};
    if (n == 1000 || n == 1001 || n == 1002 || n == 1039) return {false, "MiniMax is busy or rate-limiting (" + c + ": " + message + ")", true};
    return {false, "MiniMax refused the request (" + c + ": " + message + ")", false};
}

const std::string* text_at(const Value& v, std::string_view key) {
    const Value* found = v.is_object() ? v.find(key) : nullptr;
    return found && found->is_string() && !found->string().empty() ? &found->string() : nullptr;
}

}  // namespace

const std::vector<Service>& services() {
    static const std::vector<Service> all = {
        {"elevenlabs", "ElevenLabs", "elevenlabs", 20u << 20, {"wav", "mp3", "m4a", "ogg", "flac", "webm"}, false},
        {"cartesia", "Cartesia", "cartesia", 16u << 20, {"wav", "mp3", "ogg", "flac", "webm"}, true},
        // The formats Fish Audio documents for voice samples.
        {"fishaudio", "Fish Audio", "fishaudio", 20u << 20, {"wav", "mp3", "flac"}, false},
        // Inworld's API takes WAV and MP3 samples (its web page takes WebM too), and uses the first 30 s.
        {"inworld", "Inworld AI", "inworld", 12u << 20, {"wav", "mp3"}, true},
        {"minimax", "MiniMax", "minimax", 20u << 20, {"wav", "mp3", "m4a"}, false},
    };
    return all;
}

const Service* find(std::string_view id) {
    for (const auto& s : services())
        if (s.id == id) return &s;
    return nullptr;
}

bool sniff_audio(std::string_view d, std::string& ext, std::string& type, std::string& why) {
    const auto set = [&](const char* e, const char* t) {
        ext = e;
        type = t;
        return true;
    };
    const auto byte = [&](size_t i) { return static_cast<uint8_t>(d[i]); };
    if (d.size() < 4) return why = "send a WAV, MP3, M4A, OGG, FLAC or WebM audio recording", false;
    if (d.substr(0, 4) == "RIFF") {
        if (d.size() >= 12 && d.substr(8, 4) != "WAVE" && d.substr(8, 4) != std::string_view("\0\0\0\0", 4))
            return why = "that RIFF file is not a WAV audio recording", false;
        return set("wav", "audio/wav");
    }
    if (d.substr(0, 3) == "ID3" || (byte(0) == 0xFF && (byte(1) & 0xE0) == 0xE0)) return set("mp3", "audio/mpeg");
    if (d.substr(0, 4) == "fLaC") return set("flac", "audio/flac");
    if (d.substr(0, 4) == "OggS") return set("ogg", "audio/ogg");
    if (d.substr(0, 4) == "\x1a\x45\xdf\xa3") return set("webm", "audio/webm");
    if (d.size() >= 12 && d.substr(4, 4) == "ftyp") return set("m4a", "audio/mp4");
    return why = "send a WAV, MP3, M4A, OGG, FLAC or WebM audio recording", false;
}

std::string cartesia_language(std::string_view language) {
    std::string code = lower_ascii(py_strip(language.empty() ? std::string_view("en") : language));
    std::replace(code.begin(), code.end(), '_', '-');
    code = code.substr(0, code.find('-'));
    const bool two = code.size() == 2 && std::all_of(code.begin(), code.end(), [](char c) { return c >= 'a' && c <= 'z'; });
    return two ? code : "en";
}

std::string inworld_language(std::string_view language) {
    std::string raw = py_strip(language.empty() ? std::string_view("en") : language);
    std::replace(raw.begin(), raw.end(), '_', '-');
    if (raw.empty() || lower_ascii(raw) == "auto") return "";
    std::vector<std::string> parts;
    for (size_t at = 0;;) {
        const size_t dash = raw.find('-', at);
        parts.push_back(raw.substr(at, dash == std::string::npos ? std::string::npos : dash - at));
        if (dash == std::string::npos) break;
        at = dash + 1;
    }
    const std::string& first = parts[0];
    const bool letters = first.size() >= 2 && first.size() <= 3 &&
                         std::all_of(first.begin(), first.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
    if (!letters) return "";
    std::string out = lower_ascii(first);
    for (size_t i = 1; i < parts.size(); ++i) {
        std::string p = parts[i];
        if (to_u32(p).size() == 2)
            for (char& c : p)
                if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        out += "-" + p;
    }
    return out;
}

std::string minimax_voice_id(std::string_view name, std::string_view random) {
    // Standard's: re.sub(r"[^A-Za-z0-9_-]+", "_", name or "voice").strip("_-")[:32], then a letter first.
    const std::u32string n = to_u32(name.empty() ? std::string_view("voice") : name);
    std::string slug;
    bool run = false;
    for (char32_t c : n) {
        const bool ok = (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') || (c >= U'0' && c <= U'9') || c == U'_' || c == U'-';
        if (ok) {
            slug += static_cast<char>(c);
            run = false;
        } else if (!run) {
            slug += '_';
            run = true;
        }
    }
    const size_t first = slug.find_first_not_of("_-");
    slug = first == std::string::npos ? "" : slug.substr(first, slug.find_last_not_of("_-") - first + 1);
    slug = slug.substr(0, 32);
    const bool letter = !slug.empty() && ((slug[0] >= 'A' && slug[0] <= 'Z') || (slug[0] >= 'a' && slug[0] <= 'z'));
    if (!letter) slug = slug.empty() ? "voice" : "v_" + slug;
    return "c_" + slug + "_" + std::string(random);
}

Outcome clone_voice(const Service& s, std::string_view key, std::string_view name, std::string_view sample,
                    std::string_view language, const Fetch& fetch, std::string& voice_id) {
    voice_id.clear();
    // As Standard's clone_voice: the key, then the recording's kind and size, before anything is sent.
    if (key.empty()) return {false, "set a " + s.label + " key first (under AI services)", false};
    std::string ext, type, why;
    if (!sniff_audio(sample, ext, type, why)) return {false, why, false};
    if (std::find(s.formats.begin(), s.formats.end(), ext) == s.formats.end()) {
        std::string kinds;
        for (const auto& f : s.formats) kinds += (kinds.empty() ? "" : ", ") + upper_ascii(f);
        return {false, s.label + " accepts " + kinds + " recordings for voice cloning (got " + upper_ascii(ext) + ")", false};
    }
    if (sample.size() > s.max_bytes)
        return {false, s.label + " accepts recordings up to " + std::to_string(s.max_bytes >> 20) + " MB", false};
    const std::string file = "sample." + ext, title = voice_name(name);
    Request r;
    Value data;
    if (s.id == "elevenlabs") {
        r.url = std::string(kElevenLabs) + "/voices/add";
        r.headers.emplace_back("xi-api-key", py_strip(key));
        form(r, {{"name", title, "", ""}, {"files", std::string(sample), file, type}});
        if (Outcome o = answered(s.label, fetch, r, data); !o.ok) return o;
        const std::string* id = text_at(data, "voice_id");
        if (!id) return {false, "ElevenLabs did not return a voice id", false};
        voice_id = *id;
    } else if (s.id == "cartesia") {
        r.url = std::string(kCartesia) + "/voices/clone";
        r.headers.emplace_back("Authorization", bearer(key));
        r.headers.emplace_back("Cartesia-Version", kCartesiaVersion);
        form(r, {{"clip", std::string(sample), file, type}, {"name", title, "", ""}, {"language", cartesia_language(language), "", ""},
                 {"access", "private", "", ""}});
        if (Outcome o = answered(s.label, fetch, r, data); !o.ok) return o;
        const std::string* id = text_at(data, "id");
        if (!id) return {false, "Cartesia did not return a voice id", false};
        voice_id = *id;
    } else if (s.id == "fishaudio") {
        r.url = std::string(kFishAudio) + "/model";
        r.headers.emplace_back("Authorization", bearer(key));
        form(r, {{"type", "tts", "", ""}, {"title", title, "", ""}, {"train_mode", "fast", "", ""}, {"visibility", "private", "", ""},
                 {"enhance_audio_quality", "true", "", ""}, {"voices", std::string(sample), file, type}});
        if (Outcome o = answered(s.label, fetch, r, data); !o.ok) return o;
        const std::string* id = text_at(data, "_id");
        if (!id) id = text_at(data, "id");
        if (!id) return {false, "Fish Audio did not return a voice id", false};
        voice_id = *id;
    } else if (s.id == "inworld") {
        r.url = std::string(kInworld) + "/voices/v1/voices:clone";
        r.headers.emplace_back("Authorization", inworld_auth(key));
        r.headers.emplace_back("Content-Type", "application/json");
        const std::string code = inworld_language(language);
        std::string audio = base64(sample);
        r.body.reserve(audio.size() + 300);
        r.body = "{\"displayName\":" + json::quote(title) + ",\"voiceSamples\":[{\"audioData\":\"";
        r.body += audio;
        audio.clear();
        audio.shrink_to_fit();
        r.body += "\"}],\"audioProcessingConfig\":{\"removeBackgroundNoise\":false}";
        if (!code.empty()) r.body += ",\"languageCode\":" + json::quote(code);
        r.body += "}";
        if (Outcome o = answered(s.label, fetch, r, data); !o.ok) return o;
        const std::string* id = data.is_object() && data["voice"].is_object() ? text_at(data["voice"], "voiceId") : nullptr;
        if (!id) id = text_at(data, "voiceId");
        if (!id) return {false, "Inworld AI did not return a voice id", false};
        voice_id = *id;
    } else if (s.id == "minimax") {
        // The recording is uploaded, then cloned from; then the new voice says a word, so MiniMax keeps it (it
        // deletes a cloned voice that has not spoken within 7 days). That word's failure is not the clone's.
        r.url = std::string(kMiniMax) + "/files/upload";
        r.headers.emplace_back("Authorization", bearer(key));
        form(r, {{"purpose", "voice_clone", "", ""}, {"file", std::string(sample), file, type}});
        if (Outcome o = answered(s.label, fetch, r, data); !o.ok) return o;
        if (Outcome o = minimax_check(data); !o.ok) return o;
        const Value* file_id = data.is_object() && data["file"].is_object() ? data["file"].find("file_id") : nullptr;
        if (!file_id || file_id->is_null() || (file_id->is_string() && file_id->string().empty()) ||
            (file_id->is_number() && file_id->number() == 0))
            return {false, "MiniMax did not return a file id for the uploaded sample", false};
        const std::string id = minimax_voice_id(name, crypto::random_token(4));
        Request clone;
        clone.url = std::string(kMiniMax) + "/voice_clone";
        clone.headers.emplace_back("Authorization", bearer(key));
        clone.headers.emplace_back("Content-Type", "application/json");
        clone.body = "{\"file_id\":" + json::dump(*file_id) + ",\"voice_id\":" + json::quote(id) +
                     ",\"need_noise_reduction\":true,\"need_volume_normalization\":true}";
        if (Outcome o = answered(s.label, fetch, clone, data); !o.ok) return o;
        if (Outcome o = minimax_check(data); !o.ok) return o;
        Request first;
        first.url = std::string(kMiniMax) + "/t2a_v2";
        first.headers = clone.headers;
        first.body = "{\"model\":\"speech-2.8-turbo\",\"text\":\"Hello.\",\"stream\":false,\"voice_setting\":{\"voice_id\":" +
                     json::quote(id) + "},\"audio_setting\":{\"sample_rate\":24000,\"format\":\"pcm\",\"channel\":1}}";
        std::string ignored;
        fetch(first, ignored);
        voice_id = id;
    } else {
        return {false, "unknown voice cloning service: " + s.id, false};
    }
    return {};
}

}  // namespace lite::core::cloning
