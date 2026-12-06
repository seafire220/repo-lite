#include "lite/core/listen.hpp"

#include "lite/json.hpp"

namespace lite::core {

namespace {

// A boundary no recording or field can contain by chance (checked when the body is built).
const char* const BOUNDARY = "lite-recording-7f3a91c2e5d84b06";

class OpenAICompatibleTranscriber : public Transcriber {
public:
    OpenAICompatibleTranscriber(std::string base_url, std::string key, std::string model, std::string language,
                                std::string service)
        : base_url_(std::move(base_url)),
          key_(std::move(key)),
          model_(std::move(model)),
          language_(std::move(language)),
          service_(std::move(service)) {
        while (!base_url_.empty() && base_url_.back() == '/') base_url_.pop_back();
    }

    bool request(std::span<const int16_t> samples, int rate, Request& r, Outcome& why) const override {
        if (base_url_.empty() || model_.empty())
            return why = {false, "speech recognition needs an address and a model", false}, false;
        std::string wav = wav_file(samples, rate);
        if (wav.find(BOUNDARY) != std::string::npos)
            return why = {false, "the recording could not be sent", false}, false;
        r = Request{};
        r.url = base_url_ + "/audio/transcriptions";
        r.headers.emplace_back("Content-Type", std::string("multipart/form-data; boundary=") + BOUNDARY);
        if (!key_.empty()) r.headers.emplace_back("Authorization", "Bearer " + key_);
        auto field = [&](const char* name, std::string_view value) {
            r.body += std::string("--") + BOUNDARY + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n";
            r.body.append(value);
            r.body += "\r\n";
        };
        r.body += std::string("--") + BOUNDARY +
                  "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"speech.wav\"\r\nContent-Type: audio/wav\r\n\r\n";
        r.body += wav;
        r.body += "\r\n";
        field("model", model_);
        if (!language_.empty()) field("language", language_);
        field("response_format", "json");
        r.body += std::string("--") + BOUNDARY + "--\r\n";
        return true;
    }

    Outcome read(int status, std::string_view body, std::string& words) const override {
        words.clear();
        if (status != 200) return status_error(service_, status, body);
        json::Value data;
        if (!json::parse(body, data) || !data.is_object()) return {false, service_ + " sent a reply it could not read", true};
        std::string_view text = data["text"].string();
        while (!text.empty() && (text.front() == ' ' || text.front() == '\n')) text.remove_prefix(1);
        while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.remove_suffix(1);
        words = std::string(text);
        return {};
    }

private:
    std::string base_url_, key_, model_, language_, service_;
};

}  // namespace

const std::vector<ListeningService>& listening_services() {
    // Standard's addresses (OPENAI_COMPATIBLE) and its settings page's hints.
    static const std::vector<ListeningService> all = {
        {"groq", "Groq (free key)", "https://api.groq.com/openai/v1", "whisper-large-v3-turbo",
         "Get a free key at console.groq.com → API keys."},
        {"openai", "OpenAI", "https://api.openai.com/v1", "gpt-4o-mini-transcribe",
         "Get a key at platform.openai.com → API keys."},
        {"openrouter", "OpenRouter", "https://openrouter.ai/api/v1", "", "Get a key at openrouter.ai → Keys."},
        {"gemini", "Google Gemini", "https://generativelanguage.googleapis.com/v1beta/openai", "",
         "Get a key at aistudio.google.com → Get API key (has a free tier)."},
        {"custom", "Your own computer, or another service", "", "",
         "The key for the service at the address below, if it needs one (a Whisper server on your own computer "
         "needs none)."},
    };
    return all;
}

std::unique_ptr<Transcriber> make_transcriber(std::string_view service, std::string key, std::string model,
                                              std::string base_url, std::string language) {
    for (const ListeningService& s : listening_services()) {
        if (service != s.name) continue;
        return std::make_unique<OpenAICompatibleTranscriber>(base_url.empty() ? std::string(s.base_url) : std::move(base_url),
                                                             std::move(key), std::move(model), std::move(language),
                                                             service == "custom" ? "Speech recognition on your computer"
                                                                                 : "Speech recognition");
    }
    return nullptr;
}

std::string wav_file(std::span<const int16_t> samples, int rate) {
    std::string out;
    auto u32 = [&](uint32_t v) {
        for (int k = 0; k < 4; ++k) out += static_cast<char>((v >> (8 * k)) & 255);
    };
    auto u16 = [&](uint32_t v) {
        out += static_cast<char>(v & 255);
        out += static_cast<char>((v >> 8) & 255);
    };
    const uint32_t data = static_cast<uint32_t>(samples.size() * 2);
    out.reserve(44 + data);
    out += "RIFF";
    u32(36 + data);
    out += "WAVEfmt ";
    u32(16);
    u16(1);                                    // PCM
    u16(1);                                    // mono
    u32(static_cast<uint32_t>(rate));
    u32(static_cast<uint32_t>(rate) * 2);      // bytes a second
    u16(2);                                    // bytes a frame
    u16(16);                                   // bits a sample
    out += "data";
    u32(data);
    for (int16_t s : samples) u16(static_cast<uint16_t>(s));
    return out;
}

}  // namespace lite::core
