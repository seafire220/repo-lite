#include "lite/core/voice.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "lite/json.hpp"

namespace lite::core {

namespace {

const char* const OPENAI_COMPATIBLE[][2] = {
    {"openai", "https://api.openai.com/v1"},
    {"groq", "https://api.groq.com/openai/v1"},
    {"openrouter", "https://openrouter.ai/api/v1"},
    {"gemini", "https://generativelanguage.googleapis.com/v1beta/openai"},
    {"custom", ""},
};

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string strip(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

// "Bearer KEY" unless the key already says how it is sent (as Standard's _bearer, _token and _inworld_auth).
std::string with_scheme(std::string_view key, const char* scheme, std::initializer_list<const char*> known) {
    std::string k = strip(key), l = lower(k);
    for (const char* prefix : known)
        if (l.rfind(lower(prefix), 0) == 0) return k;
    return std::string(scheme) + k;
}

std::string url_escape(std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

Outcome refused(std::string message) { return {false, std::move(message), false}; }

// Sound that comes as 16-bit little-endian samples, in pieces that may split a sample.
class Samples {
public:
    void reset() { odd_.clear(); }
    void add(std::string_view bytes, const Voice::Sink& on_sound) {
        if (bytes.empty()) return;
        buffer_.assign(odd_.begin(), odd_.end());
        buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
        size_t whole = buffer_.size() / 2;
        odd_.assign(buffer_.begin() + static_cast<std::ptrdiff_t>(2 * whole), buffer_.end());
        if (!whole) return;
        samples_.resize(whole);
        for (size_t i = 0; i < whole; ++i)
            samples_[i] = static_cast<int16_t>(static_cast<uint16_t>(static_cast<uint8_t>(buffer_[2 * i]) |
                                                                     static_cast<uint8_t>(buffer_[2 * i + 1]) << 8));
        on_sound(samples_);
    }

private:
    std::string odd_, buffer_;
    std::vector<int16_t> samples_;
};

// A service that streams raw samples: OpenAI-compatible, ElevenLabs, Cartesia, Fish Audio, Deepgram.
class RawVoice : public Voice {
public:
    void begin() override { samples_.reset(); }
    bool feed(std::string_view bytes, const Sink& on_sound) override {
        samples_.add(bytes, on_sound);
        return true;
    }
    Outcome finish(const Sink&) override { return {}; }

private:
    Samples samples_;
};

class OpenAICompatibleVoice : public RawVoice {
public:
    OpenAICompatibleVoice(std::string base_url, std::string key, std::string model, std::string voice)
        : base_url_(std::move(base_url)), key_(std::move(key)), model_(std::move(model)), voice_(std::move(voice)) {
        while (!base_url_.empty() && base_url_.back() == '/') base_url_.pop_back();
    }
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (base_url_.empty() || model_.empty() || voice_.empty())
            return why = refused("the voice needs an address, a model and a voice name"), false;
        r = Request{};
        r.url = base_url_ + "/audio/speech";
        r.headers.emplace_back("Content-Type", "application/json");
        if (!key_.empty()) r.headers.emplace_back("Authorization", "Bearer " + key_);
        r.body = "{\"model\":" + json::quote(model_) + ",\"voice\":" + json::quote(voice_) +
                 ",\"input\":" + json::quote(text) + ",\"response_format\":\"pcm\"}";
        return true;
    }

private:
    std::string base_url_, key_, model_, voice_;
};

class ElevenLabsVoice : public RawVoice {
public:
    std::string service() const override { return "ElevenLabs"; }
    ElevenLabsVoice(std::string key, std::string voice, std::string model)
        : key_(std::move(key)), voice_(std::move(voice)), model_(model.empty() ? "eleven_flash_v2_5" : std::move(model)) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no ElevenLabs key is set"), false;
        if (voice_.empty()) return why = refused("no ElevenLabs voice is chosen"), false;
        r = Request{};
        r.url = std::string(BASE) + "/text-to-speech/" + url_escape(voice_) + "/stream?output_format=pcm_24000";
        r.headers.emplace_back("Content-Type", "application/json");
        r.headers.emplace_back("xi-api-key", key_);
        r.body = "{\"text\":" + json::quote(text) + ",\"model_id\":" + json::quote(model_) + "}";
        return true;
    }
    std::vector<Request> voice_list_requests() const override {
        Request r;
        r.method = "GET";
        r.url = std::string(BASE) + "/voices";
        r.headers.emplace_back("xi-api-key", key_);
        return {r};
    }
    std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const override {
        std::vector<VoiceChoice> cloned, others;
        json::Value data;
        if (replies.empty() || !json::parse(replies[0], data)) return {};
        for (const auto& v : data["voices"].items()) {
            const std::string& id = v["voice_id"].string();
            if (id.empty()) continue;
            std::string name = v["name"].is_string() ? v["name"].string() : id;
            if (v["category"].string() == "cloned") cloned.push_back({id, name + " (cloned)"});
            else others.push_back({id, name});
        }
        cloned.insert(cloned.end(), others.begin(), others.end());
        return cloned;
    }

private:
    static constexpr const char* BASE = "https://api.elevenlabs.io/v1";
    std::string key_, voice_, model_;
};

class CartesiaVoice : public RawVoice {
public:
    std::string service() const override { return "Cartesia"; }
    CartesiaVoice(std::string key, std::string voice, std::string model)
        : key_(std::move(key)), voice_(std::move(voice)), model_(model.empty() ? "sonic-3.6" : std::move(model)) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no Cartesia key is set"), false;
        if (voice_.empty()) return why = refused("no Cartesia voice is chosen"), false;
        r = Request{};
        r.url = std::string(BASE) + "/tts/bytes";
        headers(r);
        r.headers.emplace_back("Content-Type", "application/json");
        r.body = "{\"model_id\":" + json::quote(model_) + ",\"transcript\":" + json::quote(text) +
                 ",\"voice\":" + json::quote(voice_) +
                 ",\"output_format\":{\"container\":\"raw\",\"encoding\":\"pcm_s16le\",\"sample_rate\":24000}}";
        return true;
    }
    std::vector<Request> voice_list_requests() const override {
        std::vector<Request> out;
        for (const char* query : {"is_owner=true&limit=100", "limit=100"}) {
            Request r;
            r.method = "GET";
            r.url = std::string(BASE) + "/voices?" + query;
            headers(r);
            out.push_back(r);
        }
        return out;
    }
    std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const override {
        std::vector<VoiceChoice> yours, others;
        std::vector<std::string> seen;
        for (const std::string& reply : replies) {
            json::Value data;
            if (!json::parse(reply, data)) continue;
            const json::Value& list = data.is_object() ? data["data"] : data;
            for (const auto& v : list.items()) {
                const std::string& id = v["id"].string();
                if (id.empty() || std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
                seen.push_back(id);
                std::string name = v["name"].is_string() ? v["name"].string() : id;
                if (v["is_owner"].boolean(false)) yours.push_back({id, name + " (yours)"});
                else others.push_back({id, name});
            }
        }
        yours.insert(yours.end(), others.begin(), others.end());
        return yours;
    }

private:
    static constexpr const char* BASE = "https://api.cartesia.ai";
    std::string key_, voice_, model_;
    void headers(Request& r) const {
        r.headers.emplace_back("Authorization", with_scheme(key_, "Bearer ", {"bearer "}));
        r.headers.emplace_back("Cartesia-Version", "2026-08-14");
    }
};

class FishAudioVoice : public RawVoice {
public:
    std::string service() const override { return "Fish Audio"; }
    FishAudioVoice(std::string key, std::string voice, std::string model)
        : key_(std::move(key)), voice_(std::move(voice)), model_(model.empty() ? "s2.1-pro" : std::move(model)) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no Fish Audio key is set"), false;
        if (voice_.empty()) return why = refused("no Fish Audio voice is chosen"), false;
        r = Request{};
        r.url = std::string(BASE) + "/v1/tts";
        r.headers.emplace_back("Authorization", with_scheme(key_, "Bearer ", {"bearer "}));
        r.headers.emplace_back("model", model_);
        r.headers.emplace_back("Content-Type", "application/json");
        r.body = "{\"text\":" + json::quote(text) + ",\"reference_id\":" + json::quote(voice_) +
                 ",\"format\":\"pcm\",\"sample_rate\":24000,\"latency\":\"balanced\"}";
        return true;
    }
    std::vector<Request> voice_list_requests() const override {
        std::vector<Request> out;
        for (const char* query : {"self=true&page_size=50", "page_size=50&sort_by=task_count"}) {
            Request r;
            r.method = "GET";
            r.url = std::string(BASE) + "/model?" + query;
            r.headers.emplace_back("Authorization", with_scheme(key_, "Bearer ", {"bearer "}));
            out.push_back(r);
        }
        return out;
    }
    std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const override {
        std::vector<VoiceChoice> out;
        std::vector<std::string> seen;
        for (size_t k = 0; k < replies.size(); ++k) {
            json::Value data;
            if (!json::parse(replies[k], data)) continue;
            for (const auto& item : data["items"].items()) {
                std::string id = item["_id"].is_string() ? item["_id"].string() : item["id"].string();
                if (id.empty() || std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
                seen.push_back(id);
                std::string title = item["title"].is_string() ? item["title"].string() : id;
                out.push_back({id, k == 0 ? title + " (yours)" : title});
            }
        }
        return out;
    }

private:
    static constexpr const char* BASE = "https://api.fish.audio";
    std::string key_, voice_, model_;
};

class DeepgramVoice : public RawVoice {
public:
    std::string service() const override { return "Deepgram"; }
    DeepgramVoice(std::string key, std::string voice, std::string model)
        : key_(std::move(key)), voice_(strip(!voice.empty() ? voice : !model.empty() ? model : "flux-hannah-en")) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no Deepgram key is set"), false;
        r = Request{};
        // Flux voices on its newest API, Aura-2 voices on the first.
        const char* version = voice_.rfind("flux-", 0) == 0 ? "v2" : "v1";
        r.url = std::string("https://api.deepgram.com/") + version + "/speak?model=" + url_escape(voice_) +
                "&encoding=linear16&container=none&sample_rate=24000";
        r.headers.emplace_back("Authorization", with_scheme(key_, "Token ", {"token ", "bearer "}));
        r.headers.emplace_back("Content-Type", "application/json");
        r.body = "{\"text\":" + json::quote(text) + "}";
        return true;
    }

private:
    std::string key_, voice_;
};

// Inworld AI: a line of JSON for each piece, its sound in base64; an error line ends the reply.
class InworldVoice : public Voice {
public:
    std::string service() const override { return "Inworld AI"; }
    InworldVoice(std::string key, std::string voice, std::string model)
        : key_(std::move(key)), voice_(std::move(voice)), model_(model.empty() ? "inworld-tts-2" : std::move(model)) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no Inworld AI key is set"), false;
        if (voice_.empty()) return why = refused("no Inworld AI voice is chosen"), false;
        r = Request{};
        r.url = std::string(BASE) + "/tts/v1/voice:stream";
        r.headers.emplace_back("Authorization", auth());
        r.headers.emplace_back("Content-Type", "application/json");
        r.headers.emplace_back("Accept", "application/json");
        r.body = "{\"text\":" + json::quote(text) + ",\"voiceId\":" + json::quote(voice_) + ",\"modelId\":" +
                 json::quote(model_) + ",\"audioConfig\":{\"audioEncoding\":\"PCM\",\"sampleRateHertz\":24000}}";
        return true;
    }
    void begin() override {
        lines_.clear();
        samples_.reset();
        outcome_ = {};
    }
    bool feed(std::string_view bytes, const Sink& on_sound) override {
        if (!outcome_.ok) return false;
        lines_.append(bytes);
        size_t start = 0;
        for (size_t nl; (nl = lines_.find('\n', start)) != std::string::npos; start = nl + 1)
            if (!line(std::string_view(lines_).substr(start, nl - start), on_sound)) break;
        lines_.erase(0, start);
        return outcome_.ok;
    }
    Outcome finish(const Sink& on_sound) override {
        if (outcome_.ok && !lines_.empty()) line(lines_, on_sound);
        lines_.clear();
        return outcome_;
    }
    std::vector<Request> voice_list_requests() const override {
        Request r;
        r.method = "GET";
        r.url = std::string(BASE) + "/voices/v1/voices?pageSize=500";
        r.headers.emplace_back("Authorization", auth());
        return {r};
    }
    std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const override {
        std::vector<VoiceChoice> yours, others;
        json::Value data;
        if (replies.empty() || !json::parse(replies[0], data)) return {};
        for (const auto& v : data["voices"].items()) {
            const std::string& id = v["voiceId"].string();
            if (id.empty()) continue;
            std::string name = v["displayName"].is_string() && !v["displayName"].string().empty() ? v["displayName"].string() : id;
            const std::string& source = v["source"].string();
            bool own = v["isCustom"].boolean(false) || v["owned"].boolean(false) || source == "IVC" || source == "PVC" ||
                       source == "TVD";
            if (own) yours.push_back({id, name + " (yours)"});
            else others.push_back({id, name});
        }
        yours.insert(yours.end(), others.begin(), others.end());
        return yours;
    }

private:
    static constexpr const char* BASE = "https://api.inworld.ai";
    std::string key_, voice_, model_, lines_;
    Samples samples_;
    Outcome outcome_;
    std::string auth() const { return with_scheme(key_, "Basic ", {"basic ", "bearer "}); }
    bool line(std::string_view text, const Sink& on_sound) {
        std::string l = strip(text);
        json::Value event;
        if (l.empty() || !json::parse(l, event) || !event.is_object()) return true;
        if (const json::Value* error = event.find("error"); error && !error->is_null()) {
            std::string message = error->is_object() ? (*error)["message"].string() : error->string();
            int code = static_cast<int>((*error)["code"].number(-1));
            outcome_ = {false, "Inworld AI: " + (message.empty() ? std::string("the voice failed") : message),
                        code == 8 || code == 13 || code == 14};
            return false;
        }
        const json::Value& result = event["result"].is_object() ? event["result"] : event;
        std::string pcm;
        if (result["audioContent"].is_string() && base64_decode(result["audioContent"].string(), pcm))
            samples_.add(pcm, on_sound);
        return true;
    }
};

// MiniMax: server-sent events, each with a piece of the sound in hex (or, from some accounts, one JSON reply).
class MiniMaxVoice : public Voice {
public:
    std::string service() const override { return "MiniMax"; }
    MiniMaxVoice(std::string key, std::string voice, std::string model)
        : key_(std::move(key)), voice_(std::move(voice)), model_(model.empty() ? "speech-2.8-turbo" : std::move(model)) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no MiniMax key is set"), false;
        if (voice_.empty()) return why = refused("no MiniMax voice is chosen"), false;
        r = Request{};
        r.url = std::string(BASE) + "/t2a_v2";
        r.headers.emplace_back("Authorization", with_scheme(key_, "Bearer ", {"bearer "}));
        r.headers.emplace_back("Content-Type", "application/json");
        r.body = "{\"model\":" + json::quote(model_) + ",\"text\":" + json::quote(text) +
                 ",\"stream\":true,\"stream_options\":{\"exclude_aggregated_audio\":true},\"voice_setting\":{\"voice_id\":" +
                 json::quote(voice_) + ",\"speed\":1.0,\"vol\":1.0,\"pitch\":0},\"audio_setting\":{\"sample_rate\":24000,"
                 "\"format\":\"pcm\",\"channel\":1},\"output_format\":\"hex\"}";
        return true;
    }
    void begin() override {
        sse_ = SseReader();
        whole_.clear();
        mode_ = Mode::Unknown;
        emitted_ = false;
        samples_.reset();
        outcome_ = {};
    }
    bool feed(std::string_view bytes, const Sink& on_sound) override {
        if (!outcome_.ok) return false;
        if (mode_ == Mode::Unknown) {
            whole_.append(bytes);
            size_t first = whole_.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) return true;
            mode_ = whole_[first] == '{' ? Mode::Json : Mode::Events;
            if (mode_ == Mode::Json) return true;
            std::string pending;
            pending.swap(whole_);
            sse_.feed(pending, [&](std::string_view d) { event(d, on_sound); });
            return outcome_.ok;
        }
        if (mode_ == Mode::Json) {
            whole_.append(bytes);
            return true;
        }
        sse_.feed(bytes, [&](std::string_view d) { event(d, on_sound); });
        return outcome_.ok;
    }
    Outcome finish(const Sink& on_sound) override {
        if (!outcome_.ok) return outcome_;
        if (mode_ == Mode::Json) {
            event(whole_, on_sound);
        } else {
            sse_.finish([&](std::string_view d) { event(d, on_sound); });
        }
        return outcome_;
    }
    std::vector<Request> voice_list_requests() const override {
        Request r;
        r.url = std::string(BASE) + "/get_voice";
        r.headers.emplace_back("Authorization", with_scheme(key_, "Bearer ", {"bearer "}));
        r.headers.emplace_back("Content-Type", "application/json");
        r.body = "{\"voice_type\":\"all\"}";
        return {r};
    }
    std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const override {
        std::vector<VoiceChoice> out;
        json::Value data;
        if (replies.empty() || !json::parse(replies[0], data)) return {};
        const std::pair<const char*, const char*> groups[] = {
            {"voice_cloning", " (cloned)"}, {"voice_generation", " (designed)"}, {"system_voice", ""}};
        for (const auto& [group, tag] : groups) {
            for (const auto& v : data[group].items()) {
                const std::string& id = v["voice_id"].string();
                if (id.empty()) continue;
                std::string name = v["voice_name"].is_string() && !v["voice_name"].string().empty() ? v["voice_name"].string() : id;
                out.push_back({id, name + tag});
            }
        }
        return out;
    }

private:
    enum class Mode : uint8_t { Unknown, Json, Events };
    static constexpr const char* BASE = "https://api.minimax.io/v1";
    std::string key_, voice_, model_, whole_;
    SseReader sse_;
    Mode mode_ = Mode::Unknown;
    bool emitted_ = false;
    Samples samples_;
    Outcome outcome_;

    // MiniMax reports a refusal inside a 200 reply, as base_resp's status code.
    bool check(const json::Value& data) {
        const json::Value& base = data["base_resp"];
        double code = base["status_code"].number(0);
        if (!base.is_object() || code == 0) return true;
        std::string message = base["status_msg"].is_string() ? base["status_msg"].string() : "request failed";
        int c = static_cast<int>(code);
        if (c == 1004 || c == 2049) outcome_ = {false, "MiniMax refused the key (" + message + "). Check the key in Settings.", false};
        else if (c == 1000 || c == 1001 || c == 1002 || c == 1039)
            outcome_ = {false, "MiniMax is busy or rate-limiting (" + std::to_string(c) + ": " + message + ")", true};
        else outcome_ = {false, "MiniMax refused the request (" + std::to_string(c) + ": " + message + ")", false};
        return false;
    }
    void event(std::string_view text, const Sink& on_sound) {
        if (!outcome_.ok || text.empty() || text == "[DONE]") return;
        json::Value data;
        if (!json::parse(text, data) || !data.is_object() || !check(data)) return;
        const json::Value& piece = data["data"];
        // Without exclude_aggregated_audio, the last event repeats all the sound: it is not played twice.
        if (piece["status"].number(0) == 2 && emitted_) return;
        std::string pcm;
        if (piece["audio"].is_string() && !piece["audio"].string().empty() && hex_decode(piece["audio"].string(), pcm)) {
            emitted_ = true;
            samples_.add(pcm, on_sound);
        }
    }
};

// Google Cloud: one JSON reply, the sound in base64 (a WAV file, whose samples are taken).
class GoogleVoice : public Voice {
public:
    std::string service() const override { return "Google Cloud"; }
    GoogleVoice(std::string key, std::string voice)
        : key_(std::move(key)), voice_(strip(voice.empty() ? std::string("en-US-Chirp3-HD-Aoede") : voice)) {}
    bool request(std::string_view text, Request& r, Outcome& why) const override {
        if (key_.empty()) return why = refused("no Google Cloud key is set"), false;
        r = Request{};
        r.url = std::string(BASE) + "/text:synthesize";
        r.headers.emplace_back("X-Goog-Api-Key", strip(key_));
        r.headers.emplace_back("Content-Type", "application/json");
        // The language is the voice name's first two parts ("en-US-Chirp3-HD-Aoede": en-US).
        size_t first = voice_.find('-'), second = first == std::string::npos ? first : voice_.find('-', first + 1);
        std::string language = second == std::string::npos ? std::string("en-US") : voice_.substr(0, second);
        r.body = "{\"input\":{\"text\":" + json::quote(text) + "},\"voice\":{\"languageCode\":" + json::quote(language) +
                 ",\"name\":" + json::quote(voice_) + "},\"audioConfig\":{\"audioEncoding\":\"LINEAR16\",\"sampleRateHertz\":24000}}";
        return true;
    }
    void begin() override { whole_.clear(); }
    bool feed(std::string_view bytes, const Sink&) override {
        whole_.append(bytes);
        return true;
    }
    Outcome finish(const Sink& on_sound) override {
        json::Value data;
        std::string audio, pcm, why;
        if (!json::parse(whole_, data) || !data["audioContent"].is_string() || !base64_decode(data["audioContent"].string(), audio))
            return refused("Google Cloud's audio could not be read");
        if (audio.compare(0, 4, "RIFF") == 0) {
            if (!wav_samples(audio, rate, pcm, why)) return refused(why);
        } else {
            pcm = std::move(audio);
        }
        Samples samples;
        for (size_t at = 0; at < pcm.size(); at += 4800) samples.add(std::string_view(pcm).substr(at, 4800), on_sound);
        return {};
    }
    std::vector<Request> voice_list_requests() const override {
        Request r;
        r.method = "GET";
        r.url = std::string(BASE) + "/voices?languageCode=en";
        r.headers.emplace_back("X-Goog-Api-Key", strip(key_));
        return {r};
    }
    std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const override {
        struct Ranked {
            int rank;
            VoiceChoice choice;
        };
        std::vector<Ranked> out;
        json::Value data;
        if (replies.empty() || !json::parse(replies[0], data)) return {};
        for (const auto& v : data["voices"].items()) {
            const std::string& name = v["name"].string();
            if (name.empty()) continue;
            std::vector<std::string> parts;
            for (size_t at = 0;;) {
                size_t dash = name.find('-', at);
                parts.push_back(name.substr(at, dash == std::string::npos ? std::string::npos : dash - at));
                if (dash == std::string::npos) break;
                at = dash + 1;
            }
            std::string kind;
            for (size_t k = 2; parts.size() > 3 && k + 1 < parts.size(); ++k) kind += (kind.empty() ? "" : " ") + parts[k];
            const std::string& gender = v["ssmlGender"].string();
            std::string who = gender == "FEMALE" ? "woman" : gender == "MALE" ? "man" : "voice";
            std::string where = parts.size() >= 2 ? parts[0] + "-" + parts[1] : parts[0];
            std::string label = parts.back() + " (" + where + " " + who + (kind.empty() ? "" : ", " + kind) + ")";
            int rank = name.find("Chirp3") != std::string::npos ? 0
                       : (name.find("Chirp") != std::string::npos || name.find("Studio") != std::string::npos) ? 1 : 2;
            out.push_back({rank, {name, label}});
        }
        std::stable_sort(out.begin(), out.end(), [](const Ranked& a, const Ranked& b) {
            return a.rank != b.rank ? a.rank < b.rank : a.choice.id < b.choice.id;
        });
        std::vector<VoiceChoice> list;
        for (auto& r : out) list.push_back(std::move(r.choice));
        return list;
    }

private:
    static constexpr const char* BASE = "https://texttospeech.googleapis.com/v1";
    std::string key_, voice_, whole_;
};

}  // namespace

const std::vector<std::string_view>& voice_services() {
    static const std::vector<std::string_view> all = {"elevenlabs", "cartesia", "fishaudio", "inworld", "minimax",
                                                       "deepgram", "google", "openai", "groq", "openrouter",
                                                       "gemini", "custom"};
    return all;
}

std::unique_ptr<Voice> make_voice(std::string_view service, std::string key, std::string voice, std::string model,
                                  std::string base_url) {
    if (service == "elevenlabs") return std::make_unique<ElevenLabsVoice>(std::move(key), std::move(voice), std::move(model));
    if (service == "cartesia") return std::make_unique<CartesiaVoice>(std::move(key), std::move(voice), std::move(model));
    if (service == "fishaudio") return std::make_unique<FishAudioVoice>(std::move(key), std::move(voice), std::move(model));
    if (service == "inworld") return std::make_unique<InworldVoice>(std::move(key), std::move(voice), std::move(model));
    if (service == "minimax") return std::make_unique<MiniMaxVoice>(std::move(key), std::move(voice), std::move(model));
    if (service == "deepgram") return std::make_unique<DeepgramVoice>(std::move(key), std::move(voice), std::move(model));
    if (service == "google") return std::make_unique<GoogleVoice>(std::move(key), std::move(voice));
    for (const auto& [name, url] : OPENAI_COMPATIBLE) {
        if (service != name) continue;
        // As Standard: OpenAI's own speech model unless another is named.
        if (model.empty() && service == "openai") model = "gpt-4o-mini-tts";
        return std::make_unique<OpenAICompatibleVoice>(base_url.empty() ? std::string(url) : std::move(base_url),
                                                       std::move(key), std::move(model), std::move(voice));
    }
    return nullptr;
}

bool base64_decode(std::string_view text, std::string& out) {
    out.clear();
    out.reserve(text.size() * 3 / 4);
    uint32_t bits = 0;
    int count = 0;
    for (char c : text) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        else return false;
        bits = bits << 6 | static_cast<uint32_t>(v);
        count += 6;
        if (count >= 8) {
            count -= 8;
            out += static_cast<char>((bits >> count) & 255);
        }
    }
    return true;
}

bool hex_decode(std::string_view text, std::string& out) {
    out.clear();
    if (text.size() % 2) return false;
    out.reserve(text.size() / 2);
    auto nibble = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < text.size(); i += 2) {
        int hi = nibble(text[i]), lo = nibble(text[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out += static_cast<char>(hi << 4 | lo);
    }
    return true;
}

bool wav_samples(std::string_view wav, int rate, std::string& pcm, std::string& why) {
    auto le16 = [&](size_t at) { return static_cast<uint32_t>(static_cast<uint8_t>(wav[at]) | static_cast<uint8_t>(wav[at + 1]) << 8); };
    auto le32 = [&](size_t at) { return le16(at) | le16(at + 2) << 16; };
    if (wav.size() < 12 || wav.compare(0, 4, "RIFF") != 0 || wav.compare(8, 4, "WAVE") != 0)
        return why = "the voice service's audio could not be read", false;
    uint32_t channels = 0, sample_rate = 0, bits = 0;
    bool format = false;
    for (size_t at = 12; at + 8 <= wav.size();) {
        std::string_view id = wav.substr(at, 4);
        uint32_t size = le32(at + 4);
        size_t body = at + 8, left = wav.size() - body;
        if (id == "fmt " && left >= 16) {
            channels = le16(body + 2);
            sample_rate = le32(body + 4);
            bits = le16(body + 14);
            format = true;
        } else if (id == "data") {
            if (!format) break;
            if (channels != 1 || bits != 16 || static_cast<int>(sample_rate) != rate)
                return why = "the voice service sent " + std::to_string(channels) + "-channel " + std::to_string(bits) +
                             "-bit audio at " + std::to_string(sample_rate) + " Hz, not 16-bit mono at " +
                             std::to_string(rate) + " Hz", false;
            pcm.assign(wav.substr(body, std::min<size_t>(left, size)));  // a size past the end: the rest
            return true;
        }
        // Sizes are compared with what is left, never added first: on the 32-bit chip a garbled size near 4 GB
        // would wrap the sum round to an earlier chunk, and the search would never end.
        if (size >= left) break;
        at = body + size + (size & 1);
    }
    return why = "the voice service's audio could not be read", false;
}

}  // namespace lite::core
