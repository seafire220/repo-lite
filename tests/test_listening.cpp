// Taking turns (the main project's device.py: its button, its listening loop and `hear`, ported), with stand-in
// services (fakes.hpp) and sound made for the test: listening on and off, push to talk, the microphone off, the
// button and the person's voice interrupting the character, recognition failing, the time to answer running out,
// someone noticed in the room (for speaking first), its name heard (the wake word, with a stand-in for the board's
// model: the request after it, alone or in one breath, and the follow-up without it), and, with the board's own
// listening model, a recording heard and replied to from end to end, and its name heard in a recording.
#include <cstdlib>
#include <cstring>

#include "check.hpp"
#include "fakes.hpp"
#include "image.hpp"
#include "lite/core/listening.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/wakeword.hpp"

using namespace fakes;

namespace {

// The microphone's sound at 16 kHz: a quiet room, and someone speaking.
std::vector<int16_t> room(double seconds) {
    std::vector<int16_t> s(static_cast<size_t>(seconds * Listener::rate));
    for (size_t i = 0; i < s.size(); ++i) s[i] = static_cast<int16_t>(20 * std::sin(i * 0.37) + 12 * std::sin(i * 1.91));
    return s;
}
std::vector<int16_t> speech(double seconds) {
    std::vector<int16_t> s(static_cast<size_t>(seconds * Listener::rate));
    for (size_t i = 0; i < s.size(); ++i) {
        const double env = 0.55 + 0.45 * std::sin(2 * std::numbers::pi * static_cast<double>(i) / 3200.0);
        s[i] = static_cast<int16_t>(7000 * env * std::sin(2 * std::numbers::pi * 190 * static_cast<double>(i) / Listener::rate));
    }
    return s;
}
std::vector<int16_t> operator+(std::vector<int16_t> a, const std::vector<int16_t>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
void feed(Listener& l, const std::vector<int16_t>& sound, double realtime = 0) {
    for (size_t at = 0; at + 320 <= sound.size(); at += 320) {
        l.frame(std::span<const int16_t>(sound.data() + at, 320));
        if (realtime > 0) std::this_thread::sleep_for(std::chrono::duration<double>(0.02 * realtime));
    }
}

// A listener on a rig, the conversation's events passed on to it as the device does.
struct Turns {
    Rig& rig;
    std::mutex mutex;
    std::vector<size_t> recognised;   // samples in each recording sent to be recognised
    std::string words = "Hi Aria";
    Outcome recognition;
    std::vector<std::pair<std::string, std::string>> events;
    int notices = 0;
    std::unique_ptr<Listener> l;

    Turns(Rig& r, Listener::Settings settings = {}) : rig(r) {
        l = std::make_unique<Listener>(
            *rig.c, rig.stage,
            [this](std::span<const int16_t> pcm, std::string& out, const std::atomic<bool>&) {
                std::lock_guard lock(mutex);
                recognised.push_back(pcm.size());
                out = words;
                return recognition;
            },
            settings);
        l->on_event = [this](std::string_view kind, const std::string& data) {
            std::lock_guard lock(mutex);
            events.emplace_back(std::string(kind), data);
        };
        l->notice = [this] { ++notices; };
        auto before = rig.c->on_event;
        rig.c->on_event = [this, before](std::string_view kind, const std::string& data) {
            before(kind, data);
            l->conversation_event(kind);
        };
    }
    void say_next(const std::string& w, Outcome o = {}) {
        std::lock_guard lock(mutex);
        words = w;
        recognition = std::move(o);
    }
    bool did(const std::string& what) {
        std::lock_guard lock(mutex);
        for (const auto& [k, d] : events)
            if (k == "button" && d == "{\"did\":\"" + what + "\"}") return true;
        return false;
    }
    void settle() {
        l->wait_heard();
        rig.c->wait();
    }
    bool has(const std::string& kind, const std::string& data) {
        std::lock_guard lock(mutex);
        for (const auto& [k, d] : events)
            if (k == kind && d == data) return true;
        return false;
    }
};

// A stand-in for the board's model in the wake word: every utterance it is given scores `score`, with the words
// ending `to` seconds in (or 0.1 s before its end).
struct Wake {
    std::mutex mutex;
    int listened = 0;
    double score = -40, to = -1;
    std::shared_ptr<wakeword::Spotter> spotter = std::make_shared<wakeword::Spotter>(
        wakeword::phrases("Aria"), [this](std::span<const int16_t> u) {
            std::lock_guard lock(mutex);
            ++listened;
            wakeword::Spotter::Heard h;
            h.score = static_cast<float>(score);
            h.length = static_cast<double>(u.size()) / Listener::rate;
            h.from = 0.3;
            h.to = to < 0 ? h.length - 0.1 : to;
            return h;
        });
    void hears(double s, double t = -1) {
        std::lock_guard lock(mutex);
        score = s;
        to = t;
    }
    int count() {
        std::lock_guard lock(mutex);
        return listened;
    }
};

}  // namespace

TEST(listening_hears_what_is_said_and_replies) {
    Rig rig;
    rig.answers("Hello! Nice to hear you.");
    Turns t(rig);
    // Not listening yet: nothing is heard.
    feed(*t.l, room(0.3) + speech(1.0) + room(1.0));
    t.settle();
    CHECK(t.recognised.empty() && rig.memory.turns.empty());
    t.l->button();
    CHECK(t.did("listen on") && t.l->listening() && t.l->state() == "listening");
    CHECK(rig.lines.has("{\"state\":\"listening\"}") && rig.lines.has("{\"poke\":true}"));
    feed(*t.l, room(0.3) + speech(1.0) + room(1.0));
    t.settle();
    REQUIRE(t.recognised.size() == 1);
    // What was said, with a little before it and after it, as Standard's detector keeps it.
    CHECK(t.recognised[0] >= 16000 && t.recognised[0] <= 16000 + 20 * 320);
    REQUIRE(rig.memory.turns.size() == 1);
    CHECK(rig.memory.turns[0].heard == "Hi Aria" && rig.memory.turns[0].said == "Hello! Nice to hear you.");
    // The character heard the person speaking (it looks up, and nods in their pauses).
    bool heard = false;
    for (const auto& line : rig.lines.all()) heard = heard || line.rfind("{\"heard\":0.", 0) == 0;
    CHECK(heard);
    CHECK(t.l->state() == "listening");   // still listening, for what they say next
    t.l->button();
    CHECK(t.did("listen off") && !t.l->listening() && t.l->state() == "idle");
}

TEST(listening_push_to_talk_records_between_presses) {
    Rig rig;
    rig.answers("Got it.");
    Listener::Settings s;
    s.mode = "push";
    Turns t(rig, s);
    t.l->button();
    CHECK(t.did("record") && t.l->state() == "listening");
    const auto said = speech(0.6) + room(0.2);
    feed(*t.l, said);
    t.l->button();
    CHECK(t.did("send"));
    t.settle();
    REQUIRE(t.recognised.size() == 1);
    CHECK(t.recognised[0] == said.size() / 320 * 320);   // everything between the presses
    CHECK(rig.memory.turns.size() == 1);
}

TEST(listening_nothing_while_the_microphone_is_off) {
    Rig rig;
    rig.answers("Hello.");
    Turns t(rig);
    t.l->button();
    t.l->set_muted(true);
    feed(*t.l, room(0.2) + speech(1.0) + room(1.0));
    t.settle();
    CHECK(t.recognised.empty());
    t.l->button();
    CHECK(t.did("nothing: the microphone is off"));
}

TEST(listening_the_button_interrupts_a_reply) {
    Rig rig(true);
    rig.answers("Once upon a time there was a fox. It lived in a forest. It liked to walk.", 0.05);
    Turns t(rig);
    t.l->say("  Tell me a story  ");
    const auto t0 = Clock::now();
    while (t.l->state() != "speaking" && seconds_since(t0) < 5) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(t.l->state() == "speaking");
    t.l->button();
    CHECK(t.did("interrupt"));
    rig.c->wait();
    REQUIRE(rig.memory.turns.size() == 1);
    CHECK(rig.memory.turns[0].heard == "Tell me a story" && rig.memory.turns[0].interrupted);
    CHECK(t.l->state() == "idle");
}

TEST(listening_speaking_over_the_character_needs_echo_cancellation) {
    for (bool cancels : {false, true}) {
        Rig rig(true);
        rig.answers("Once upon a time there was a fox. It lived in a forest. It liked to walk. The end.", 0.05);
        Listener::Settings s;
        s.voice_interrupt = cancels;
        Turns t(rig, s);
        t.l->button();
        t.l->say("Tell me a story");
        const auto t0 = Clock::now();
        while (t.l->state() != "speaking" && seconds_since(t0) < 5) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        REQUIRE(t.l->state() == "speaking");
        // The person speaks while the character does.
        t.say_next("Stop, tell me another");
        rig.answers("All right.");
        feed(*t.l, speech(0.8) + room(1.0), 0.25);
        t.settle();
        if (!cancels) {
            // Without echo cancellation it cannot tell them from its own voice: it carries on.
            CHECK(!t.did("interrupted by voice") && t.recognised.empty());
            CHECK(rig.memory.turns.size() == 1 && !rig.memory.turns[0].interrupted);
        } else {
            CHECK(t.did("interrupted by voice"));
            REQUIRE(t.recognised.size() == 1);
            REQUIRE(rig.memory.turns.size() == 2);
            CHECK(rig.memory.turns[0].interrupted && rig.memory.turns[1].heard == "Stop, tell me another");
            CHECK(rig.memory.turns[1].said == "All right.");
        }
    }
}

TEST(listening_says_when_it_could_not_hear) {
    Rig rig;
    Turns t(rig);
    t.say_next("Hi Aria", {false, "Groq refused the key (401). Check the key in Settings.", false});
    t.l->button();
    feed(*t.l, room(0.2) + speech(0.8) + room(1.0));
    t.settle();
    CHECK(t.notices == 1);
    bool said = false;
    for (const auto& [k, d] : t.events)
        said = said || (k == "error" && d.find("speech recognition: Groq refused the key (401).") != std::string::npos);
    CHECK(said);
    CHECK(t.l->state() == "listening" && rig.memory.turns.empty());
    // Nothing recognised (only a cough): back to listening, nothing replied.
    t.say_next("  ");
    feed(*t.l, speech(0.5) + room(1.0));
    t.settle();
    CHECK(t.l->state() == "listening" && rig.memory.turns.empty());
}

TEST(listening_stops_when_the_time_to_answer_runs_out) {
    Rig rig;
    Turns t(rig);
    double now = 1000;
    t.l->clock = [&] { return now; };
    t.l->listen_for_answer(30);
    CHECK(t.l->listening() && t.l->state() == "listening");
    feed(*t.l, room(0.5));
    now += 29;
    feed(*t.l, room(0.1));
    CHECK(t.l->listening());
    now += 2;
    feed(*t.l, room(0.1));
    CHECK(!t.l->listening() && t.l->state() == "idle");
    CHECK(rig.lines.all().back() == "{\"state\":\"idle\"}");
    // Answering in time carries on as usual.
    rig.answers("Good.");
    t.l->listen_for_answer(30);
    feed(*t.l, speech(0.6));
    now += 40;   // they are still speaking when the time is up: it keeps listening
    feed(*t.l, room(1.0));
    t.settle();
    CHECK(t.recognised.size() == 1 && t.l->listening());
}

TEST(listening_on_the_board_hears_and_replies_end_to_end) {
    std::vector<uint8_t> model;
    if (!host::read_file(LITE_SPEECH_MODEL, model)) {
        if (std::getenv("LITE_REQUIRE_SPEECH_MODEL")) CHECK(false);
        else std::printf("  skipped: no speech model (tools/fetch_speech_model.sh fetches it)\n");
        return;
    }
    OnBoardListener board;
    std::string why;
    REQUIRE(board.open(std::move(model), why));
    std::string wav, pcm;
    REQUIRE(host::read_text(check::fixture("speech/03.wav"), wav));
    REQUIRE(wav_samples(wav, 16000, pcm, why));
    std::vector<int16_t> said(pcm.size() / 2);
    std::memcpy(said.data(), pcm.data(), said.size() * 2);

    Rig rig;
    rig.answers("[happy] I'm feeling great, thank you!");
    Listener l(*rig.c, rig.stage, [&](std::span<const int16_t> sound, std::string& words, const std::atomic<bool>&) {
        std::string error;
        if (!board.transcribe(sound, words, error)) return Outcome{false, error, false};
        return Outcome{};
    });
    l.button();
    feed(l, room(0.5) + said + room(1.2));
    l.wait_heard();
    rig.c->wait();
    REQUIRE(rig.memory.turns.size() == 1);
    std::printf("  heard \"%s\", replied \"%s\"\n", rig.memory.turns[0].heard.c_str(), rig.memory.turns[0].said.c_str());
    // The board's model hears this one with a word or two wrong ("heolo dea how are you feeling this evening").
    CHECK(rig.memory.turns[0].heard.find("how are you feeling this evening") != std::string::npos);
    CHECK(rig.memory.turns[0].said == "I'm feeling great, thank you!");
    CHECK(rig.lines.has("{\"emotion\":\"happy\",\"intensity\":1.0}"));
}

TEST(listening_notices_someone_in_the_room_for_speaking_first) {
    Rig rig;
    Turns t(rig);
    std::atomic<int> noticed{0};
    t.l->on_presence = [&] { ++noticed; };
    feed(*t.l, room(0.5) + speech(1.2) + room(1.0));
    CHECK(noticed == 0);   // not watched: speaking first is off
    t.l->set_presence(true);
    feed(*t.l, room(0.5) + speech(1.2) + room(1.0));
    CHECK(noticed == 1);
    feed(*t.l, room(0.5) + speech(0.3) + room(1.0));   // a cough, a door: too short
    CHECK(noticed == 1);
    // Not while someone is talking with it: that is a conversation.
    rig.answers("Hello.");
    t.l->button();
    feed(*t.l, room(0.5) + speech(1.2) + room(1.0));
    t.settle();
    CHECK(noticed == 1 && t.recognised.size() == 1);
    t.l->button();
    feed(*t.l, room(0.5) + speech(1.2) + room(1.0));
    CHECK(noticed == 2);
    t.l->set_presence(false);
    feed(*t.l, room(0.5) + speech(1.2) + room(1.0));
    CHECK(noticed == 2);
    CHECK(t.recognised.size() == 1);   // and nothing of it was sent to be recognised
}


TEST(listening_wakes_for_its_name) {
    Rig rig;
    rig.answers("It is ten o'clock.");
    Turns t(rig);
    std::atomic<double> now{1000};
    t.l->clock = [&] { return now.load(); };
    std::atomic<int> woke{0};
    t.l->on_wake = [&] { ++woke; };
    Wake w;
    const auto said = room(0.3) + speech(0.8) + room(1.0);
    feed(*t.l, said);
    t.settle();
    CHECK(w.count() == 0 && !t.l->listening());   // off: nothing listened for
    t.l->set_wake(w.spotter);
    // Other words: it stays as it is, and nothing is sent to be recognised.
    feed(*t.l, said);
    t.settle();
    CHECK(w.count() == 1 && !t.l->listening() && woke == 0 && t.recognised.empty());
    // Its name: it listens, as after the button (it looks up).
    w.hears(-1);
    feed(*t.l, said);
    t.settle();
    CHECK(w.count() == 2 && woke == 1 && t.l->listening() && t.l->state() == "listening");
    CHECK(t.has("wake word", "{\"phrase\":\"Hey Aria / Hi Aria / Hello Aria\"}"));
    CHECK(rig.lines.has("{\"state\":\"listening\"}") && rig.lines.has("{\"poke\":true}"));
    CHECK(t.recognised.empty());   // the words alone: nothing to recognise yet
    // The request: heard and answered (the wake word does not listen meanwhile).
    t.say_next("What time is it?");
    feed(*t.l, room(0.3) + speech(1.0) + room(1.0));
    t.settle();
    REQUIRE(rig.memory.turns.size() == 1);
    CHECK(rig.memory.turns[0].heard == "What time is it?" && w.count() == 2);
    // After the reply it listens a while for a follow-up without the words (10 s), then stops.
    CHECK(t.l->listening());
    now = now + 9;
    feed(*t.l, room(0.1));
    CHECK(t.l->listening());
    now = now + 2;
    feed(*t.l, room(0.1));
    CHECK(!t.l->listening() && t.l->state() == "idle");
    // Woken, and then nothing said: it waits for the request a while (8 s), then stops.
    feed(*t.l, said);
    t.settle();
    CHECK(woke == 2 && t.l->listening());
    now = now + 7;
    feed(*t.l, room(0.1));
    CHECK(t.l->listening());
    now = now + 2;
    feed(*t.l, room(0.1));
    CHECK(!t.l->listening() && t.l->state() == "idle" && rig.memory.turns.size() == 1);
}

TEST(listening_wakes_and_answers_in_one_breath) {
    Rig rig;
    rig.answers("Ten o'clock.");
    Turns t(rig);
    std::atomic<double> now{1000};
    t.l->clock = [&] { return now.load(); };
    Wake w;
    t.l->set_wake(w.spotter);
    // "Hey Aria, what time is it?": the words end early in what was said, so the rest is the request: the utterance
    // is recognised, the words taken off, and the question answered at once.
    w.hears(-1, 0.6);
    t.say_next("Hey Aria, what time is it?");
    const auto said = room(0.3) + speech(2.0) + room(1.0);
    feed(*t.l, said);
    t.settle();
    REQUIRE(t.recognised.size() == 1);
    REQUIRE(rig.memory.turns.size() == 1);
    CHECK(rig.memory.turns[0].heard == "what time is it?");
    now = now + 11;   // the follow-up's time runs out
    feed(*t.l, room(0.1));
    CHECK(!t.l->listening());
    // Recognised as the words alone after all: it waits for the request.
    t.say_next("Hey Aria.");
    feed(*t.l, said);
    t.settle();
    CHECK(t.recognised.size() == 2 && rig.memory.turns.size() == 1 && t.l->listening() && t.l->state() == "listening");
    now = now + 7;
    feed(*t.l, room(0.1));
    CHECK(t.l->listening());
    now = now + 2;
    feed(*t.l, room(0.1));
    CHECK(!t.l->listening());
}

TEST(listening_wake_word_only_while_nobody_talks_with_it) {
    Rig rig;
    rig.answers("Hello.");
    Turns t(rig);
    Wake w;
    w.hears(-1);
    t.l->set_wake(w.spotter);
    const auto said = room(0.3) + speech(0.8) + room(1.0);
    // The microphone off: nothing at all.
    t.l->set_muted(true);
    feed(*t.l, said);
    t.settle();
    CHECK(w.count() == 0 && !t.l->listening());
    t.l->set_muted(false);
    // Listening already (the button): what is said is recognised, not listened to for the words.
    t.l->button();
    feed(*t.l, said);
    t.settle();
    CHECK(w.count() == 0 && t.recognised.size() == 1);
    t.l->button();
    CHECK(!t.l->listening());
    // A wake word that cannot listen (no model): nothing.
    t.l->set_wake(std::make_shared<wakeword::Spotter>(nullptr, wakeword::phrases("Aria")));
    feed(*t.l, said);
    t.settle();
    CHECK(!t.l->listening());
    // And none.
    t.l->set_wake(nullptr);
    feed(*t.l, said);
    t.settle();
    CHECK(w.count() == 0 && !t.l->listening() && t.recognised.size() == 1);
}

TEST(listening_on_the_board_wakes_for_its_name_end_to_end) {
    std::vector<uint8_t> model;
    if (!host::read_file(LITE_SPEECH_MODEL, model)) {
        if (std::getenv("LITE_REQUIRE_SPEECH_MODEL")) CHECK(false);
        else std::printf("  skipped: no speech model (tools/fetch_speech_model.sh fetches it)\n");
        return;
    }
    OnBoardListener board;
    std::string why;
    REQUIRE(board.open(std::move(model), why));
    const auto recording = [&](const std::string& name) {
        std::string wav, pcm, error;
        host::read_text(check::fixture("speech/" + name), wav);
        wav_samples(wav, 16000, pcm, error);
        std::vector<int16_t> s(pcm.size() / 2);
        std::memcpy(s.data(), pcm.data(), s.size() * 2);
        return s;
    };
    Rig rig;
    rig.answers("It's ten o'clock.");
    // Everything on the board: the wake word and what is said after it.
    Listener l(*rig.c, rig.stage, [&](std::span<const int16_t> sound, std::string& words, const std::atomic<bool>&) {
        std::string error;
        if (!board.transcribe(sound, words, error)) return Outcome{false, error, false};
        return Outcome{};
    });
    l.set_wake(std::make_shared<wakeword::Spotter>(&board, wakeword::phrases("Lucy Rose")));
    // The name without a greeting: nothing.
    feed(l, room(0.5) + recording("wake-03.wav") + room(1.0));
    l.wait_heard();
    CHECK(!l.listening() && rig.memory.turns.empty());
    // "Hey Lucy, what time is it?", in one breath: answered at once.
    feed(l, room(0.5) + recording("wake-02.wav") + room(1.0));
    l.wait_heard();
    rig.c->wait();
    REQUIRE(rig.memory.turns.size() == 1);
    std::printf("  heard \"%s\", replied \"%s\"\n", rig.memory.turns[0].heard.c_str(), rig.memory.turns[0].said.c_str());
    // The words taken off what the board heard (it hears the rest with a word or two wrong: "what comime is you is
    // it"), and the question answered.
    const std::string& heard = rig.memory.turns[0].heard;
    CHECK(heard.rfind("what ", 0) == 0 && heard.find("lucy") == std::string::npos && heard.find("hey") == std::string::npos);
    CHECK(rig.memory.turns[0].said == "It's ten o'clock.");
}
