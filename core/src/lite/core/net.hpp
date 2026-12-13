// The network, as the core uses it: an HTTP request whose reply is read as it arrives. The board's HTTP client
// carries it there, and stand-ins in the tests; the services' clients (llm.hpp, voice.hpp, listen.hpp) only build
// requests and read replies. A request can be stopped from another thread at any time (the character was
// interrupted): the network gives up soon after.
//
// The buyer's keys are in the requests' headers: a Net never logs headers, and its errors never quote them.
#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/llm.hpp"
#include "lite/core/voice.hpp"

namespace lite::core {

// How a request went: the reply's HTTP status, or 0 and why no reply came ("timed out", "no connection" ...).
struct Answer {
    int status = 0;
    std::string error;
};

class Net {
public:
    // The reply's body as it arrives, piece by piece, with its HTTP status. False stops reading.
    using Body = std::function<bool(int status, std::string_view bytes)>;

    virtual ~Net() = default;
    virtual Answer send(const Request& request, const Body& on_body, const std::atomic<bool>& stop) = 0;
};

// The language model's reply: its words go to on_text as they arrive. How it went is Standard's: the service's
// own words for an HTTP error, "... could not be reached (why)" for no reply, or how the stream failed.
Outcome stream_reply(Net& net, LanguageModel& model, std::string_view system, const std::vector<Message>& messages,
                     const std::function<void(std::string_view)>& on_text, const std::atomic<bool>& stop);

// A sentence in the character's voice: its sound goes to on_sound as it arrives (from the voice service, or as the
// board's own voice makes it).
Outcome stream_voice(Net& net, Voice& voice, std::string_view text, const Voice::Sink& on_sound,
                     const std::atomic<bool>& stop);

// A whole reply of at most `limit` bytes (a recording's words, search results): the status and the body.
Answer fetch(Net& net, const Request& request, std::string& body, const std::atomic<bool>& stop,
             size_t limit = size_t(1) << 20);

// What an HTTP error's reply body is read up to, for its message.
constexpr size_t kErrorBody = 4096;

}  // namespace lite::core
