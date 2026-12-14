// One spoken exchange: hear, think, speak, and let it be interrupted (the main project's
// core/companion/conversation.py, ported, with its timings and its rules).
//
//     words heard ─► language model (streamed) ─► sentences ─► voice (streamed) ─► speaker
//                                                   │                                 │
//                                                   └─ feelings, timers ─► stage      └─ loudness ─► mouth
//
// The voice starts on the first sentence while the model is still writing the rest, and the next sentence's sound
// is fetched while the current one plays. Interrupting (the button, or speaking over it with echo cancellation)
// stops the sound at once, and what was actually said is remembered.
//
// Standard's asyncio tasks are threads here: the model's writer, the voice's fetcher (with a pump for each
// sentence's sound) and the player, joined by queues (channel.hpp), so the same code runs on the board (FreeRTOS
// tasks, through ESP-IDF's pthreads) and on a computer. Everything that waits during a reply is attached to it, so
// interrupt() stops all of it within a moment.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "lite/core/audio.hpp"
#include "lite/core/channel.hpp"
#include "lite/core/llm.hpp"
#include "lite/core/net.hpp"
#include "lite/core/planner.hpp"
#include "lite/core/search.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/stage_link.hpp"
#include "lite/core/syllables.hpp"
#include "lite/core/voice.hpp"

namespace lite::core {

// A later sentence's sound is held back (to place its syllables over all of it) only while there is more than this
// many seconds of earlier sound still to be heard.
constexpr double kHoldMargin = 0.4;
constexpr double kFirstWordsTimeout = 20.0;   // seconds to wait for the model's first sentence
constexpr double kMoodLinger = 6.0;           // seconds a feeling stays after a reply ends, before calming to neutral
constexpr double kReplyTimeout = 90.0;        // longest a whole reply may take
constexpr double kCharsPerToken = 3.2;        // characters of text per token, roughly

// What the character remembers (Lite's memory, or a stand-in).
class Memory {
public:
    virtual ~Memory() = default;
    struct Context {
        std::string remembered;      // for the instructions: notes, memories, what was said before ...
        std::vector<Message> past;   // the conversation so far, the last `verbatim` turns of it word for word
    };
    // What to remember for a reply to `heard`, within `room` characters.
    virtual Context context(std::string_view heard, int room, int verbatim) = 0;
    virtual void add_turn(std::string_view heard, std::string_view said, bool interrupted) = 0;
};

// How a reply went.
struct Reply {
    std::string heard;
    std::vector<std::string> spoken;   // the sentences whose sound started
    bool interrupted = false;
    std::string error;                 // why it failed, for the owner; empty when it did not
    std::string said() const;          // what was said, as one text
};

class Conversation {
public:
    struct Services {
        Net* net = nullptr;
        LanguageModel* llm = nullptr;
        Voice* voice = nullptr;
        Speaker* speaker = nullptr;
        StageLink* stage = nullptr;
        Memory* memory = nullptr;
    };

    Conversation(Services services, std::string persona, uint64_t seed);
    ~Conversation();   // stops what it is doing, and waits for it
    Conversation(const Conversation&) = delete;
    Conversation& operator=(const Conversation&) = delete;

    // Settings, set between replies.
    int history_turns = 12;
    bool family_safe = false;                         // its rules in the instructions, swearing taken out of what is said
    // How many gestures go with the words (the character's temperament, 0.6 to 1.4: a reserved character makes fewer).
    std::atomic<float> expressiveness{1.0f};
    std::optional<std::vector<std::string>> gestures;   // told to the model; by default what the stage reports
    double mood_linger = kMoodLinger;
    // What happens, for the settings page and the device: "heard", "speaking first", "saying", "searching", "error",
    // "replied", with a JSON object.
    std::function<void(std::string_view kind, const std::string& data)> on_event;
    // Timers, alarms and their cancelling, asked for by the reply (gestures and searches are handled here).
    std::function<void(const Action& action)> on_action;
    // Each sentence as its sound starts to be heard (captions on the screen).
    std::function<void(const std::string& sentence)> on_caption;
    // Each 20 ms of sound as it is played (a virtual device, tests).
    std::function<void(std::span<const int16_t>)> on_audio;
    // What is special about today (special days, the weather, their plans), for the instructions.
    std::function<std::string()> today;
    // A web search, for models without their own; none when there is no search.
    std::function<Outcome(const std::string& query, std::vector<SearchResult>& found, const std::atomic<bool>& stop)>
        search;
    // The local time (fixed in tests).
    std::function<std::tm()> now;

    // A reply (or a line) is being said, in the background.
    bool busy() const { return running_.load(); }
    // Stop speaking now. Safe at any time, from any thread.
    void interrupt();

    // Reply to what was heard (or, with `prompt` and nothing heard, speak first: the model is told why in `prompt`,
    // kept in memory as a turn where only the character spoke) in the background, after stopping what it was doing.
    std::shared_future<Reply> start(std::string heard, std::string prompt = "");
    // The same, here, waiting for it.
    Reply respond(const std::string& heard, const std::string& prompt = "");
    // Say a fixed line without the language model (an alarm when the model cannot be reached), in this
    // conversation's voice or in `voice`. The reply's error says if the voice failed.
    Reply say_line(const std::string& text, std::optional<std::string> emotion = std::nullopt, Voice* voice = nullptr);
    std::shared_future<Reply> speak_line(std::string text, std::optional<std::string> emotion = std::nullopt,
                                         Voice* voice = nullptr);
    // Say the persona's greeting, if it has one, in the background.
    std::shared_future<Reply> greet();
    // Until what it does in the background is over.
    void wait();

    // Characters left for memories and this conversation, in what the model can read at once.
    int room(size_t used) const;
    // Seconds to wait for the model's first words.
    double patience() const;

private:
    struct Sentence;
    struct Audio;
    struct Active;

    Services s_;
    std::string persona_;
    Planner planner_;

    mutable std::mutex mutex_;
    std::shared_ptr<Active> active_;   // what interrupt() stops
    std::mutex starting_;              // one background task started (or waited for) at a time
    std::thread task_;
    std::atomic<bool> running_{false};

    std::mutex calm_mutex_;
    std::condition_variable calm_wake_;
    bool calm_cancel_ = false;
    std::thread calm_;

    // Seconds of sound queued, and heard, in the sentences being spoken (a lock, not atomics: the board's 32-bit
    // cores have no 64-bit atomics).
    std::mutex clock_;
    double queued_ = 0.0, played_ = 0.0;
    double still_to_hear();

    std::shared_ptr<Active> begin(bool counts);
    void end(const std::shared_ptr<Active>& active);
    std::shared_future<Reply> in_background(std::function<Reply(const std::shared_ptr<Active>&)> work, bool counts);
    void join_task();
    Reply respond_in(const std::shared_ptr<Active>& a, const std::string& heard, const std::string& prompt);
    Reply say_line_in(const std::shared_ptr<Active>& a, const std::string& text, std::optional<std::string> emotion,
                      Voice* voice);
    Reply greet_in(const std::shared_ptr<Active>& a);
    void calm_later();
    void stop_calming();
    void event(std::string_view kind, const std::string& data);
    std::vector<std::string> available_gestures() const;
    std::string today_text();
    std::tm local_time() const;

    void write(const std::string& system, const std::vector<Message>& messages, Channel<Sentence>& sentences,
               const std::atomic<bool>& stop);
    Outcome speak(Turn& turn, Channel<Sentence>& sentences, Reply& reply, std::vector<std::string>* queries,
                  Voice& voice, std::optional<Clock::time_point> deadline);
    void fetch_all(Turn& turn, Channel<Sentence>& sentences, Channel<Audio>& audio, Sentence item,
                   std::vector<std::string>* queries, Voice& voice);
    std::optional<Plan> plan(const std::string& text, const std::set<std::string>& asked, bool first);
    bool queue_sound(Turn& turn, const std::string& text, const std::optional<Plan>& plan, Channel<Audio>& audio,
                     Voice& voice);
    bool queue_whole(const std::string& text, const std::string& pcm, const std::optional<Timing>& timing,
                     Channel<Audio>& audio);
    bool put_audio(Channel<Audio>& audio, std::string data);
    void notice();
};

}  // namespace lite::core
