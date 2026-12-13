// The character's voice: the buyer's own voice service, the same ones Standard speaks with (the main project's
// core/companion/providers.py, ported): OpenAI's speech API and any service or computer that speaks it,
// ElevenLabs, Cartesia, Fish Audio, Inworld AI, MiniMax, Deepgram and Google Cloud. Each turns a sentence into
// 16-bit mono sound at 24 kHz, streamed as it is made, so the board can play it as it comes, with no decoder.
//
// As with the language model (llm.hpp), nothing here touches the network: a voice builds the HTTP request and
// reads the reply's bytes as they arrive; the board's HTTP client (and the tests' stand-ins) carry them. The
// buyer's key goes only into a request's headers (or, for the one service that asks for it there, nowhere else).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/llm.hpp"

namespace lite::core {

// A voice to choose from a service's list.
struct VoiceChoice {
    std::string id, name;
};

class Voice {
public:
    using Sink = std::function<void(std::span<const int16_t>)>;
    static constexpr int rate = 24000;   // samples a second, every service

    virtual ~Voice() = default;
    // The request that speaks `text`; false (and why) when it cannot be made, as when no voice is chosen.
    virtual bool request(std::string_view text, Request& out, Outcome& why) const = 0;
    // A reply starts (the request was sent and the service answered 200).
    virtual void begin() = 0;
    // The reply's bytes as they arrive: sound to play goes to on_sound, in whole samples. False once it failed.
    virtual bool feed(std::string_view bytes, const Sink& on_sound) = 0;
    // The reply's end: the last sound, and how it went.
    virtual Outcome finish(const Sink& on_sound) = 0;
    // Who speaks, in the owner's messages ("ElevenLabs could not be reached ...").
    virtual std::string service() const { return "The voice service"; }

    // A voice made on the device itself (the board's own, pico_voice.hpp) sends no request: it speaks here,
    // its sound going to on_sound as it is made, until it is done or `stop` is set.
    virtual bool on_device() const { return false; }
    virtual Outcome speak_here(std::string_view text, const Sink& on_sound, const std::atomic<bool>& stop) {
        (void)text, (void)on_sound, (void)stop;
        return {false, service() + " speaks through a service", false};
    }

    // Choosing a voice: the requests that list the account's voices (none for a service whose voices are named
    // by hand), then the voices read from their replies (in the same order; an empty reply for one that failed).
    virtual std::vector<Request> voice_list_requests() const { return {}; }
    virtual std::vector<VoiceChoice> voice_list(const std::vector<std::string>& replies) const {
        (void)replies;
        return {};
    }
};

// A voice service by the name Standard's settings use for it: "openai", "groq", "openrouter", "gemini", "custom"
// (any OpenAI-compatible speech API, at base_url), "elevenlabs", "cartesia", "fishaudio", "inworld", "minimax",
// "deepgram", "google". An empty model or voice takes the service's default where it has one, as Standard does.
// nullptr for a name it does not know.
std::unique_ptr<Voice> make_voice(std::string_view service, std::string key, std::string voice, std::string model = "",
                                  std::string base_url = "");

// The services, by those names, in the order the settings list them.
const std::vector<std::string_view>& voice_services();

// Small codecs the services' replies need.
bool base64_decode(std::string_view text, std::string& out);   // false on a character that is not base64
bool hex_decode(std::string_view text, std::string& out);      // false on an odd length or a non-hex character
// The 16-bit mono samples inside a WAV file at `rate`; false (and why) when it is not one.
bool wav_samples(std::string_view wav, int rate, std::string& pcm, std::string& why);

}  // namespace lite::core
