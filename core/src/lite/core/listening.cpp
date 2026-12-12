#include "lite/core/listening.hpp"

#include <chrono>

#include "lite/core/day.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/threads.hpp"
#include "lite/json.hpp"

namespace lite::core {

namespace {

std::string did(std::string_view what) { return "{\"did\":" + json::quote(what) + "}"; }

}  // namespace

Listener::Listener(Conversation& conversation, StageLink& stage, Recognise recognise, Settings settings)
    : conversation_(conversation),
      stage_(stage),
      recognise_(std::move(recognise)),
      settings_(settings),
      detector_(settings.end_silence, settings.max_turn) {
    hearing_ = start_thread("hearing", kNetStack, [this] {
        for (;;) {
            std::vector<int16_t> pcm;
            const auto got = heard_.take(pcm, after(3600));
            if (got == Channel<std::vector<int16_t>>::Got::Closed) return;
            if (got == Channel<std::vector<int16_t>>::Got::Item) {
                hear(pcm);
                --waiting_;
            }
        }
    });
    // The wake word's own: the model takes a moment over an utterance, and the microphone's task must not wait.
    spotting_ = start_thread("wake word", kNetStack, [this] {
        for (;;) {
            std::vector<int16_t> pcm;
            const auto got = spot_.take(pcm, after(3600));
            if (got == Channel<std::vector<int16_t>>::Got::Closed) return;
            if (got == Channel<std::vector<int16_t>>::Got::Item) {
                spot(pcm);
                {
                    std::lock_guard lock(mutex_);
                    --spots_;
                }
                --waiting_;
            }
        }
    });
}

Listener::~Listener() {
    life_.stop();
    hearing_.join();
    spotting_.join();
}

double Listener::now() const {
    if (clock) return clock();
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

void Listener::event(std::string_view kind, const std::string& data) {
    if (on_event) on_event(kind, data);
}

void Listener::set_state(const std::string& state) {
    {
        std::lock_guard lock(mutex_);
        if (state == state_) return;
        state_ = state;
    }
    event("state", "{\"state\":" + json::quote(state) + "}");
}

bool Listener::listening() const {
    std::lock_guard lock(mutex_);
    return listening_;
}

bool Listener::muted() const {
    std::lock_guard lock(mutex_);
    return muted_;
}

std::string Listener::state() const {
    std::lock_guard lock(mutex_);
    return state_;
}

void Listener::set_muted(bool muted) {
    std::lock_guard lock(mutex_);
    muted_ = muted;
    if (muted) {
        recording_.reset();   // nothing is recorded while the microphone is off
        detector_.reset();
        presence_.reset();
    }
}

void Listener::set_settings(const Settings& settings) {
    std::lock_guard lock(mutex_);
    settings_ = settings;
    detector_ = Detector(settings.end_silence, settings.max_turn);
}

void Listener::conversation_event(std::string_view kind) {
    if (kind == "heard") set_state("thinking");
    else if (kind == "saying") set_state("speaking");
    else if (kind == "replied") {
        bool on;
        {
            std::lock_guard lock(mutex_);
            on = listening_;
            // Woken by its name: a follow-up needs no wake word for a while.
            if (wake_session_ && listening_) answer_until_ = now() + wakeword::kFollowUp;
        }
        set_state(on ? "listening" : "idle");
    }
}

void Listener::listen_for_answer(double seconds) {
    {
        std::lock_guard lock(mutex_);
        if (muted_) return;
        listening_ = true;
        wake_session_ = false;
        answer_until_ = now() + seconds;
    }
    set_state("listening");
    stage_.state("listening");
}

void Listener::button() {
    stage_.poke();   // someone is there
    if (conversation_.busy()) {
        conversation_.interrupt();
        event("button", did("interrupt"));
        return;
    }
    std::string mode;
    bool muted_now;
    {
        std::lock_guard lock(mutex_);
        mode = settings_.mode;
        muted_now = muted_;
    }
    if (muted_now) {
        event("button", did("nothing: the microphone is off"));
        return;
    }
    if (mode == "push") {
        std::optional<std::vector<int16_t>> send;
        {
            std::lock_guard lock(mutex_);
            if (!recording_) {
                recording_.emplace();
            } else {
                send = std::move(recording_);
                recording_.reset();
            }
        }
        if (!send) {
            set_state("listening");
            stage_.state("listening");
            event("button", did("record"));
        } else {
            event("button", did("send"));
            ++waiting_;
            if (!heard_.put(std::move(*send))) --waiting_;
        }
        return;
    }
    bool on;
    {
        std::lock_guard lock(mutex_);
        listening_ = !listening_;
        wake_session_ = false;
        answer_until_ = 0;
        on = listening_;
    }
    set_state(on ? "listening" : "idle");
    stage_.state(on ? "listening" : "idle");
    event("button", did(on ? "listen on" : "listen off"));
}

void Listener::frame(std::span<const int16_t> samples) {
    std::optional<float> level;
    std::optional<std::vector<int16_t>> utterance, spoken;
    bool stop_listening = false, interrupt = false, someone = false;
    {
        std::lock_guard lock(mutex_);
        if (muted_) return;
        if (recording_) {
            recording_->insert(recording_->end(), samples.begin(), samples.end());
            level = detector_.loudness(samples);
        } else {
            const bool busy = state_ == "thinking" || state_ == "speaking";
            if (answer_until_ > 0 && listening_ && !detector_.speaking && now() > answer_until_ && state_ == "listening") {
                answer_until_ = 0;   // nothing more said: stop listening, as before
                wake_session_ = false;
                listening_ = false;
                stop_listening = true;
            }
            if (!listening_ || (busy && !settings_.voice_interrupt)) {
                detector_.reset();   // without echo cancellation, its own voice is not listened to
                // The sound in the room, utterance by utterance: someone there, for speaking first; and what the
                // wake word listens to.
                const bool wake = wake_ && wake_->ready() && !busy && !listening_;
                const bool speak_first = presence_watch_ && !busy;
                if (wake || speak_first) {
                    auto sound = presence_.feed(samples);
                    if (sound) {
                        someone = speak_first && static_cast<double>(sound->size()) / rate >= day::kPresenceSeconds;
                        // At most two waiting: if the model falls behind, the room's sound is not piled up.
                        if (wake && spots_ < 2) {
                            ++spots_;
                            spoken = std::move(*sound);
                        }
                    }
                } else {
                    presence_.reset();
                }
            } else {
                if (detector_.speaking) answer_until_ = 0;   // they answered: carry on as usual
                const bool was_speaking = detector_.speaking;
                utterance = detector_.feed(samples);
                // The character hears the person: it looks up as they start, and nods in their pauses.
                if (state_ == "listening") level = detector_.loudness(samples);
                // The person started talking over the character: stop it and keep listening.
                interrupt = busy && detector_.speaking && !was_speaking;
            }
        }
    }
    if (stop_listening) {
        set_state("idle");
        stage_.state("idle");
    }
    if (level) stage_.heard(*level);
    if (interrupt) {
        conversation_.interrupt();
        event("button", did("interrupted by voice"));
    }
    if (utterance) {
        ++waiting_;
        if (!heard_.put(std::move(*utterance))) --waiting_;
    }
    if (spoken) {
        ++waiting_;
        if (!spot_.put(std::move(*spoken))) {
            --waiting_;
            std::lock_guard lock(mutex_);
            --spots_;
        }
    }
    if (someone && on_presence) on_presence();
}

void Listener::set_presence(bool watch) {
    std::lock_guard lock(mutex_);
    presence_watch_ = watch;
    if (!watch && !wake_) presence_.reset();
}

void Listener::set_wake(std::shared_ptr<wakeword::Spotter> spotter) {
    std::lock_guard lock(mutex_);
    wake_ = std::move(spotter);
    if (!wake_ && !presence_watch_) presence_.reset();
}

void Listener::spot(const std::vector<int16_t>& pcm) {
    std::shared_ptr<wakeword::Spotter> spotter;
    {
        std::lock_guard lock(mutex_);
        // Not while it listens already (the button, or the words in an utterance before this one), nor while it
        // thinks or speaks, nor with the microphone off.
        if (!wake_ || listening_ || muted_ || state_ != "idle") return;
        spotter = wake_;
    }
    const wakeword::Spotter::Heard heard = spotter->listen(pcm);
    if (heard.woken && !life_.stopped()) woken(pcm, *spotter, heard);
}

void Listener::woken(const std::vector<int16_t>& pcm, const wakeword::Spotter& spotter, const wakeword::Spotter::Heard& heard) {
    // The wake words were heard: listen (Standard's _woken). If they went on speaking after the utterance that held
    // them, what they are saying goes on into what is heard; if the request came in the same breath, the utterance
    // is heard, the words taken off it (hear).
    {
        std::lock_guard lock(mutex_);
        if (listening_ || muted_ || state_ != "idle") return;
        listening_ = true;
        wake_session_ = true;
        answer_until_ = now() + wakeword::kWindow;
        if (presence_.speaking) {
            detector_.speaking = true;
            detector_.frames = presence_.frames;
            detector_.noise = presence_.noise;
        }
        presence_.reset();
        if (heard.more) strip_wake_ = true;
    }
    std::string phrase;
    for (const std::string& w : spotter.words()) phrase += (phrase.empty() ? "" : " / ") + wakeword::title(w);
    event("wake word", "{\"phrase\":" + json::quote(phrase) + "}");
    if (on_wake) on_wake();
    stage_.poke();
    set_state("listening");
    stage_.state("listening");
    if (heard.more) {
        ++waiting_;
        if (!heard_.put(pcm)) --waiting_;
    }
}

void Listener::hear(const std::vector<int16_t>& pcm) {
    set_state("thinking");
    stage_.state("thinking");
    std::string words;
    Stopper stop(life_);
    const Outcome o = recognise_ ? recognise_(pcm, words, stop.flag) : Outcome{false, "no listening is chosen yet", false};
    const std::string back = listening() ? "listening" : "idle";
    if (life_.stopped()) return;
    if (!o.ok) {
        event("error", "{\"message\":" + json::quote("speech recognition: " + o.message) + "}");
        set_state(back);
        stage_.state(back);
        if (notice) notice();
        return;
    }
    if (!py_strip(words).empty()) {
        // Woken in the middle of this: "hey Mika, what time is it?" asks the question at once; "hey Mika" alone
        // waits for it.
        std::vector<std::string> wake_words;
        {
            std::lock_guard lock(mutex_);
            if (strip_wake_) {
                strip_wake_ = false;
                wake_words = wake_ ? wake_->words() : std::vector<std::string>{};
            }
        }
        if (!wake_words.empty()) {
            words = wakeword::after_wake(words, wake_words);
            if (words.empty()) {
                std::lock_guard lock(mutex_);
                answer_until_ = now() + wakeword::kWindow;
            }
        }
    }
    if (py_strip(words).empty()) {
        set_state(back);
        stage_.state(back);
        return;
    }
    say(words);
}

void Listener::say(std::string_view text) {
    std::u32string t = to_u32(py_strip(text));
    if (t.empty()) return;
    if (t.size() > 2000) t.resize(2000);
    conversation_.start(to_utf8(t));
}

void Listener::wait_heard() {
    while (waiting_.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
}

}  // namespace lite::core
