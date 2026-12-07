// Stand-ins for the services a conversation uses, for the tests: a network that answers from canned replies in the
// services' own formats, a stage that keeps the lines it is sent, a memory that keeps its turns, somewhere the sound
// goes, and a Rig that puts them together with a real conversation.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "lite/core/audio.hpp"
#include "lite/core/conversation.hpp"
#include "lite/core/net.hpp"
#include "lite/core/stage_link.hpp"
#include "lite/core/voice.hpp"
#include "lite/json.hpp"

namespace fakes {

using namespace lite;
using namespace lite::core;

inline double seconds_since(Clock::time_point t0) { return std::chrono::duration<double>(Clock::now() - t0).count(); }

// Speech-like sound at 24 kHz: a burst for each syllable, as bytes.
inline std::string bursts(int syllables, double each = 0.16, double gap = 0.06) {
    const int rate = Voice::rate;
    std::vector<int16_t> s;
    for (int k = 0; k < syllables; ++k) {
        const int n = static_cast<int>(each * rate), quiet = static_cast<int>(gap * rate);
        for (int i = 0; i < n; ++i) {
            const double env = std::sin(std::numbers::pi * i / n);
            s.push_back(static_cast<int16_t>(9000 * env * std::sin(2 * std::numbers::pi * 170 * i / rate)));
        }
        s.insert(s.end(), static_cast<size_t>(quiet), 0);
    }
    return std::string(reinterpret_cast<const char*>(s.data()), s.size() * 2);
}

inline std::vector<std::string> cut(const std::string& bytes, size_t size) {
    std::vector<std::string> out;
    for (size_t at = 0; at < bytes.size(); at += size) out.push_back(bytes.substr(at, size));
    return out;
}

// An OpenAI-compatible model's streamed reply, a few characters an event.
inline std::vector<std::string> sse(const std::string& text, size_t each = 7) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size(); at += each)
        out.push_back("data: {\"choices\":[{\"delta\":{\"content\":" + json::quote(text.substr(at, each)) + "}}]}\n\n");
    out.push_back("data: [DONE]\n\n");
    return out;
}

// The network: each request answered by `answer`, its reply's body given piece by piece.
struct FakeNet : Net {
    struct Canned {
        int status = 200;
        std::vector<std::string> pieces;
        double gap = 0;       // seconds before each piece
        bool stall = false;   // no answer until stopped
        std::string error;    // no reply at all, and why
    };
    std::mutex mutex;
    std::vector<Request> sent;
    std::function<Canned(const Request&)> answer;
    std::atomic<int> stopped_early{0};

    Answer send(const Request& r, const Body& on_body, const std::atomic<bool>& stop) override {
        Canned c;
        {
            std::lock_guard lock(mutex);
            sent.push_back(r);
            c = answer(r);
        }
        if (!c.error.empty()) return {0, c.error};
        if (c.stall) {
            while (!stop.load()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            ++stopped_early;
            return {0, "stopped"};
        }
        for (const auto& piece : c.pieces) {
            for (double waited = 0; waited < c.gap && !stop.load(); waited += 0.005)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (stop.load()) {
                ++stopped_early;
                return {c.status, ""};
            }
            if (!on_body(c.status, piece)) break;
        }
        return {c.status, ""};
    }
    // Answer from now on with `how` (safe while a request is in flight).
    void set(std::function<Canned(const Request&)> how) {
        std::lock_guard lock(mutex);
        answer = std::move(how);
    }
    std::vector<Request> requests() {
        std::lock_guard lock(mutex);
        return sent;
    }
};

// The words a speech request asks for.
inline std::string spoken_text(const Request& r) {
    json::Value body;
    json::parse(r.body, body);
    return body["input"].string();
}
inline bool is_model(const Request& r) { return r.url.find("/chat/completions") != std::string::npos; }

// The stage: every line it is sent, and when.
struct Lines {
    std::mutex mutex;
    std::vector<std::pair<double, std::string>> lines;
    Clock::time_point t0 = Clock::now();
    StageLink::Send sender() {
        return [this](const std::string& line) {
            std::lock_guard lock(mutex);
            lines.emplace_back(seconds_since(t0), line);
            return true;
        };
    }
    std::vector<std::string> all() {
        std::lock_guard lock(mutex);
        std::vector<std::string> out;
        for (const auto& [t, l] : lines) out.push_back(l);
        return out;
    }
    bool has(const std::string& line) {
        auto a = all();
        return std::find(a.begin(), a.end(), line) != a.end();
    }
    size_t index_of(const std::string& line, size_t from = 0) {
        auto a = all();
        for (size_t i = from; i < a.size(); ++i)
            if (a[i] == line) return i;
        return std::string::npos;
    }
};

struct FakeMemory : Memory {
    struct Kept {
        std::string heard, said;
        bool interrupted;
    };
    std::mutex mutex;
    std::vector<Kept> turns;
    std::vector<Message> past;
    std::string remembered = "You remember: they like green tea.";
    int room = 0, verbatim = 0;
    Context context(std::string_view, int room_, int verbatim_) override {
        room = room_;
        verbatim = verbatim_;
        return {remembered, past};
    }
    void add_turn(std::string_view heard, std::string_view said, bool interrupted) override {
        std::lock_guard lock(mutex);
        turns.push_back({std::string(heard), std::string(said), interrupted});
    }
};

// Where the sound goes: kept.
struct KeptSound : SoundOut {
    std::mutex mutex;
    std::vector<int16_t> samples;
    int opened = 0;
    bool open(int) override {
        ++opened;
        return true;
    }
    void write(std::span<const int16_t> s) override {
        std::lock_guard lock(mutex);
        samples.insert(samples.end(), s.begin(), s.end());
    }
    void close(bool) override {}
};

inline std::tm a_sunday_evening() {
    std::tm now{};
    now.tm_year = 2026 - 1900;
    now.tm_mon = 11;
    now.tm_mday = 6;
    now.tm_wday = 0;
    now.tm_hour = 18;
    now.tm_min = 30;
    return now;
}

// Everything a conversation needs, stand-ins all.
struct Rig {
    FakeNet net;
    Lines lines;
    StageLink stage;
    FakeMemory memory;
    KeptSound sound;
    Speaker speaker;
    OpenAICompatible llm{"https://llm.test/v1", "sk-test-not-real-0123456789", "a-model"};
    std::unique_ptr<Voice> voice = make_voice("openai", "sk-test-not-real-0123456789", "alloy");
    std::unique_ptr<Conversation> c;
    std::mutex mutex;
    std::vector<std::pair<std::string, std::string>> events;
    std::vector<Action> actions;
    size_t played = 0;

    explicit Rig(bool realtime = false, std::string persona = "You are Aria, a cheerful friend.")
        : speaker(&sound, kOutputLatency, realtime) {
        stage.set_send(lines.sender());
        c = std::make_unique<Conversation>(Conversation::Services{&net, &llm, voice.get(), &speaker, &stage, &memory},
                                           std::move(persona), 7);
        c->now = a_sunday_evening;
        c->mood_linger = 0.05;
        c->on_event = [this](std::string_view kind, const std::string& data) {
            std::lock_guard lock(mutex);
            events.emplace_back(std::string(kind), data);
        };
        c->on_action = [this](const Action& a) {
            std::lock_guard lock(mutex);
            actions.push_back(a);
        };
        c->on_audio = [this](std::span<const int16_t> s) { played += s.size(); };
    }
    // The model says `reply`; the voice says each sentence as a burst a syllable.
    void answers(const std::string& reply, double voice_gap = 0) {
        net.set([reply, voice_gap](const Request& r) -> FakeNet::Canned {
            if (is_model(r)) return {200, sse(reply)};
            const std::string text = spoken_text(r);
            const int syllables = std::max<int>(1, static_cast<int>(std::count(text.begin(), text.end(), ' ')) + 1);
            return {200, cut(bursts(syllables), 4800), voice_gap};
        });
    }
    std::vector<std::string> kinds() {
        std::lock_guard lock(mutex);
        std::vector<std::string> out;
        for (const auto& [k, d] : events) out.push_back(k);
        return out;
    }
};

}  // namespace fakes
