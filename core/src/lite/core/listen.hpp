// Listening: what the buyer said, as words. As on Standard, a recording (16-bit mono) goes to a speech
// recogniser and its words come back (the main project's core/companion/providers.py, OpenAICompatibleSTT,
// ported): any OpenAI-compatible transcription service. Groq's is free with the buyer's own free key; OpenAI's
// takes theirs; a Whisper server on the buyer's own computer takes none. Recognition on the board itself is the
// other way Lite listens (decision L-010), behind the same interface.
//
// As with the language model (llm.hpp), nothing here touches the network; the buyer's key goes only into the
// request's headers.
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/llm.hpp"

namespace lite::core {

class Transcriber {
public:
    virtual ~Transcriber() = default;
    // The request that sends the recording (samples at `rate` a second); false (and why) when it cannot be made.
    virtual bool request(std::span<const int16_t> samples, int rate, Request& out, Outcome& why) const = 0;
    // The words, from the service's whole reply (its HTTP status and body).
    virtual Outcome read(int status, std::string_view body, std::string& words) const = 0;
};

// A listening service by the name Standard's settings use: "groq", "openai", "openrouter", "gemini", or "custom"
// (any OpenAI-compatible transcription API at base_url: a Whisper server on the buyer's computer, for one).
// nullptr for a name it does not know.
std::unique_ptr<Transcriber> make_transcriber(std::string_view service, std::string key, std::string model,
                                              std::string base_url = "", std::string language = "en");

// What the settings page suggests for each service: its address, a model to start with, and where its key comes
// from (Standard's own hints).
struct ListeningService {
    std::string_view name, label, base_url, model, key_hint;
};
const std::vector<ListeningService>& listening_services();

// A recording as a WAV file (16-bit mono).
std::string wav_file(std::span<const int16_t> samples, int rate);

}  // namespace lite::core
