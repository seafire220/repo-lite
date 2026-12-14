// Cloning a voice from a recording, in the buyer's own account on the voice service they choose (the main project's
// core/companion/providers.py, ported: VOICE_CLONING_PROVIDERS, sniff_audio, clone_voice and the five services'
// own calls): ElevenLabs, Cartesia, Fish Audio, Inworld AI and MiniMax. The settings page sends the recording (or
// asks for the character file's own sample), and the character then speaks with the voice made from it.
//
// As with the voices (voice.hpp), the requests are built and their replies read here; the device's network carries
// them (`Fetch`). The buyer's key goes only into a request's headers.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/llm.hpp"
#include "lite/core/net.hpp"

namespace lite::core::cloning {

struct Service {
    std::string id, label, secret;
    size_t max_bytes;                  // the largest recording the service takes
    std::vector<std::string> formats;  // the kinds of recording it takes (sniff_audio's names)
    bool languages;                    // whether it is told the language spoken
};

// Standard's services, in its order.
const std::vector<Service>& services();
const Service* find(std::string_view id);

// The most the device sends, whatever the service takes: the recording is held in the board's memory, and Inworld's
// goes again as base64 (L-021). A minute of clear speech is under 6 MB as a WAV file, far less as MP3.
constexpr size_t kMaxSample = 8u << 20;

// A recording's kind from its first bytes ("wav", "mp3", "flac", "ogg", "webm" or "m4a") and its media type; false,
// with Standard's words, when it is none of them.
bool sniff_audio(std::string_view data, std::string& ext, std::string& type, std::string& why);

// Sends a request and gives its status and whole reply (the device's network; the tests' stand-in).
using Fetch = std::function<Answer(const Request& request, std::string& body)>;

// Clone a voice named `name` from `sample`: its id, or how it failed, in Standard's words (no key, a recording of a
// kind or size the service does not take, the service's refusal or silence). MiniMax keeps a cloned voice only once
// it has spoken, so the new voice says a word there at once (its failure is not the clone's).
Outcome clone_voice(const Service& service, std::string_view key, std::string_view name, std::string_view sample,
                    std::string_view language, const Fetch& fetch, std::string& voice_id);

// Standard's small rules, for the tests: the language Cartesia is told (a two-letter code, English when unsure),
// the one Inworld is told ("" to let it tell from the recording), and MiniMax's id for a new voice (`random` is its
// last 8 hex digits).
std::string cartesia_language(std::string_view language);
std::string inworld_language(std::string_view language);
std::string minimax_voice_id(std::string_view name, std::string_view random);

}  // namespace lite::core::cloning
