// Taking turns (the main project's core/companion/device.py: its button, its listening loop and `hear`, ported).
// While listening is on, the microphone's 20 ms frames go to the speech detector; what was said, once its end is
// heard, is recognised and replied to. Speaking over the character stops it when the microphones take its own
// voice out (echo cancellation, which the board has), and is ignored otherwise. With push to talk, the button
// starts a recording and the next press sends it. The character looks up as someone starts speaking to it and
// nods in their pauses (the stage's "heard" command, from the loudness). While nobody is talking with it, it can
// notice that someone is there (speech-like sound for a moment, from its loudness alone: nothing is recorded or
// sent), for speaking first.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "lite/core/audio.hpp"
#include "lite/core/channel.hpp"
#include "lite/core/conversation.hpp"
#include "lite/core/stage_link.hpp"

namespace lite::core {

struct ListeningSettings {
    std::string mode = "auto";      // "auto": the button turns listening on and off; "push": push to talk
    double end_silence = 0.8;       // seconds of quiet that end what was said
    double max_turn = 30.0;         // the longest it listens to one person's turn
    bool voice_interrupt = false;   // speaking over the character stops it (needs echo cancellation)
};

class Listener {
public:
    using Settings = ListeningSettings;
    static constexpr int rate = 16000;   // the microphone's samples a second
    // The words in a recording (16-bit mono at 16 kHz): a listening service, or the board's own model.
    using Recognise =
        std::function<Outcome(std::span<const int16_t> pcm, std::string& words, const std::atomic<bool>& stop)>;

    Listener(Conversation& conversation, StageLink& stage, Recognise recognise, Settings settings = {});
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    // The microphone: 20 ms of sound, from its own task.
    void frame(std::span<const int16_t> samples);
    // The button (or a tap on the screen), once.
    void button();
    // Words typed or recognised: replied to.
    void say(std::string_view text);
    // Listen a while for an answer, then stop if nothing is said (after speaking first, an alarm, the wake word).
    void listen_for_answer(double seconds);
    void set_muted(bool muted);
    void set_settings(const Settings& settings);
    // Notice someone in the room while nobody is talking with it (speaking first is on): `on_presence` then.
    void set_presence(bool watch);
    // The conversation's events, passed on by the device: they say when the character thinks and speaks.
    void conversation_event(std::string_view kind);

    bool listening() const;
    bool muted() const;
    std::string state() const;   // "idle", "listening", "thinking" or "speaking"
    // Until what was heard so far has been recognised (tests).
    void wait_heard();

    // What happens: "state" {"state": ...}, "button" {"did": ...}, "error" {"message": ...}.
    std::function<void(std::string_view kind, const std::string& data)> on_event;
    // A short tone when listening failed (the device plays it on the speaker).
    std::function<void()> notice;
    // Someone seems to be there: speech-like sound, long enough, while nobody was talking with it. From the
    // microphone's task: it must return at once.
    std::function<void()> on_presence;
    // The time, in seconds (fixed in tests).
    std::function<double()> clock;

private:
    Conversation& conversation_;
    StageLink& stage_;
    Recognise recognise_;

    mutable std::mutex mutex_;
    Settings settings_;
    Detector detector_;
    Detector presence_{0.6, 8.0};   // Standard's: an utterance ends after 0.6 s of quiet, or at 8 s
    bool presence_watch_ = false;
    std::string state_ = "idle";
    bool listening_ = false, muted_ = false;
    double answer_until_ = 0;
    std::optional<std::vector<int16_t>> recording_;   // push to talk

    Turn life_;   // stopped when the listener goes
    Channel<std::vector<int16_t>> heard_{life_};
    std::atomic<int> waiting_{0};
    std::thread hearing_;

    double now() const;
    void set_state(const std::string& state);
    void event(std::string_view kind, const std::string& data);
    void hear(const std::vector<int16_t>& pcm);
};

}  // namespace lite::core
