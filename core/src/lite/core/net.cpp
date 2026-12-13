#include "lite/core/net.hpp"

namespace lite::core {

namespace {

// An HTTP error's body, kept for its message.
bool keep(std::string& body, std::string_view bytes) {
    if (body.size() < kErrorBody) body.append(bytes.substr(0, kErrorBody - body.size()));
    return body.size() < kErrorBody;
}

const Outcome kStopped{false, "stopped", false};

}  // namespace

Outcome stream_reply(Net& net, LanguageModel& model, std::string_view system, const std::vector<Message>& messages,
                     const std::function<void(std::string_view)>& on_text, const std::atomic<bool>& stop) {
    const Request request = model.request(system, messages);
    std::string refusal;
    bool begun = false;
    const Answer answer = net.send(
        request,
        [&](int status, std::string_view bytes) {
            if (status != 200) return keep(refusal, bytes);
            if (!begun) {
                model.begin();
                begun = true;
            }
            return model.feed(bytes, on_text) && !stop.load();
        },
        stop);
    if (stop.load()) return kStopped;
    if (answer.status == 0) return model.unreachable(answer.error);
    if (answer.status != 200) return model.refused(answer.status, refusal);
    if (!begun) model.begin();
    return model.finish(on_text);
}

Outcome stream_voice(Net& net, Voice& voice, std::string_view text, const Voice::Sink& on_sound,
                     const std::atomic<bool>& stop) {
    if (voice.on_device()) return voice.speak_here(text, on_sound, stop);
    Request request;
    Outcome why;
    if (!voice.request(text, request, why)) return why;
    std::string refusal;
    bool begun = false;
    const Answer answer = net.send(
        request,
        [&](int status, std::string_view bytes) {
            if (status != 200) return keep(refusal, bytes);
            if (!begun) {
                voice.begin();
                begun = true;
            }
            return voice.feed(bytes, on_sound) && !stop.load();
        },
        stop);
    if (stop.load()) return kStopped;
    if (answer.status == 0) return {false, voice.service() + " could not be reached (" + answer.error + ")", true};
    if (answer.status != 200) return status_error(voice.service(), answer.status, refusal);
    if (!begun) voice.begin();
    return voice.finish(on_sound);
}

Answer fetch(Net& net, const Request& request, std::string& body, const std::atomic<bool>& stop, size_t limit) {
    body.clear();
    return net.send(
        request,
        [&](int, std::string_view bytes) {
            if (body.size() + bytes.size() > limit) return false;
            body.append(bytes);
            return !stop.load();
        },
        stop);
}

}  // namespace lite::core
