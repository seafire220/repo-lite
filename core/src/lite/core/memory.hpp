// What a character remembers, kept on the microSD card and shown to the owner (the main project's
// core/companion/memory.py, ported; its docs/31-memory.md says how it behaves). Per character, in its own folder:
//
//   history.jsonl   the recent turns word for word (the last 400), each marked with its conversation
//   archive/        every turn ever said, a file a month
//   sessions.jsonl  the conversations that have ended: when, why, a title, a summary, how the person seemed
//   memories.jsonl  what it knows, a short sentence each, with a category, how much it matters, its date
//   diary.jsonl     an entry for each day they talked, in the character's own voice
//   notes.md        what the owner asks it always to remember
//   state.json      the conversation going on now
//
// A conversation ends after 20 quiet minutes, three minutes after a goodbye, or when a new day begins (4 am). After
// one, the language model (in the background) writes its title and summary and changes the memories; a long one
// has its early part summed up as it goes; each evening the character writes its diary. For each reply the model is
// given the owner's notes, the memories that matter now, plans to ask about, how long since they last talked and
// what about, and this conversation, within the room it has.
//
// As Standard's, but for one thing: Standard also recalls memories and conversations by meaning, with a 32 MB model
// too large for the chip; Lite recalls them by their words, as Standard does without that model.
#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/core/conversation.hpp"
#include "lite/core/llm.hpp"
#include "lite/json.hpp"

namespace lite::core {

// A calendar day.
struct Date {
    int year = 1970, month = 1, day = 1;

    static Date of(double t);                                   // the local day of a moment
    static std::optional<Date> parse(std::string_view iso);     // "YYYY-MM-DD", a real date
    static Date from_serial(int64_t days);                      // days since 1970-01-01
    int64_t serial() const;
    std::string iso() const;
    Date plus(int64_t days) const { return from_serial(serial() + days); }
    int weekday() const;                                        // 0 Monday to 6 Sunday
    double midnight() const;                                    // the moment it begins, local time
    auto operator<=>(const Date&) const = default;
};

namespace memory {

constexpr int kKeepTurns = 400;
constexpr size_t kNotesLimit = 4000, kSummaryLimit = 700, kTitleLimit = 60, kMemoryLimit = 220, kDiaryLimit = 1600;
constexpr int kKeepSessions = 5000, kKeepMemories = 600;
constexpr double kQuietGap = 20 * 60, kGoodbyeGrace = 3 * 60, kNewDayPause = 5 * 60, kCarryOver = 2 * 3600;
constexpr int kNewDayHour = 4, kCarryTurns = 3, kKeepVerbatim = 12, kRollStep = 12, kDiaryHour = 21;
constexpr int kRecallMemories = 8, kRecallSessions = 3, kMaxChanges = 8;

extern const std::vector<std::string> kCategories;

// The words that say what a text is about, each reduced to a rough stem ("baking", "baked" -> "bak").
std::vector<std::string> words(std::string_view text);
std::string stem(std::string_view word);
// Times in words, as Standard's say them.
std::string when(double t, double now);
std::string part_of_day(double t);
std::string said_when(double t, double now);
std::string date_words(std::string_view iso, double now);
Date talk_day(double t);   // until 4 am it is still the day before
std::string ago(double seconds);
std::string clean(std::string_view text, size_t limit);
// The parts' text within `room` characters, dropping the least needed first.
std::string fit(std::vector<std::pair<std::string, std::string>> parts, int room);
std::string strip_label(std::string_view text);
bool is_goodbye(std::string_view text);

// The model's answer about a conversation: its title, summary, mood, and the changes to the memories.
struct Op {
    std::string op;   // "add", "update", "forget", "follow"
    int64_t id = 0;
    std::string text, category, when, why;
    int importance = 3;
};
struct SumUp {
    std::string title, summary, mood;
    std::vector<Op> ops;
};
SumUp parse_sum_up(std::string_view text);
std::string guess_category(std::string_view text, std::string_view when);
bool meaningful(std::string_view text);

// Which texts best match a question by their words, rarer words counting for more: (score, position).
class Index {
public:
    explicit Index(const std::vector<std::string>& texts);
    std::vector<std::pair<double, size_t>> scores(std::string_view question) const;

private:
    std::vector<std::set<std::string>> docs_;
    std::map<std::string, int> counts_;
};

}  // namespace memory

class CharacterMemory : public Memory {
public:
    explicit CharacterMemory(std::string folder);

    // The conversation's memory (conversation.hpp), at the clock's time.
    Context context(std::string_view heard, int room, int verbatim) override;
    void add_turn(std::string_view heard, std::string_view said, bool interrupted) override;
    std::function<double()> clock;   // seconds since 1970 (fixed in tests)

    // The same at a given time.
    Context context_at(std::string_view heard, double now, int room = 24000, int verbatim = memory::kKeepVerbatim);
    int64_t add_turn_at(std::string_view user, std::string_view reply, bool interrupted, double now);

    // What is kept, for the settings page: as Standard's files hold them.
    std::vector<json::Value> history();
    std::vector<json::Value> sessions();
    std::vector<json::Value> memories(bool everything = false);
    std::vector<json::Value> diary();
    std::optional<json::Value> open_session();
    double last_turn_time();
    std::string notes();
    void set_notes(std::string_view text);

    std::optional<json::Value> close_stale(double now);
    std::optional<json::Value> new_conversation();
    std::vector<json::Value> transcript(int64_t sid);
    std::vector<json::Value> session_turns(int64_t sid);
    bool edit_session(int64_t sid, std::optional<std::string> title, std::optional<std::string> summary);
    bool forget_session(int64_t sid);

    // A memory; one that says nearly the same as an active one updates that one. None if it says nothing.
    std::optional<json::Value> add_memory(std::string_view text, std::string_view category, int importance,
                                          std::string_view when, bool follow_up, json::Value source, bool pinned,
                                          double now);
    struct Changes {
        std::optional<std::string> text, category, when, status;
        std::optional<int> importance;
        std::optional<bool> pinned, follow_up;
    };
    bool edit_memory(int64_t mid, double now, const Changes& changes);
    bool forget_memory(int64_t mid);
    std::vector<json::Value> follow_ups(double now);
    std::vector<std::string> plans_on(const Date& day);
    bool set_diary(std::string_view day, std::string_view text);
    void clear();

    // The memory's work, with the language model, in the background.
    using Ask = std::function<Outcome(const std::string& system, const std::string& prompt, std::string& answer)>;
    struct Done {
        int summed = 0, memories = 0;
        std::string diary;   // the day written, if one was
        Outcome outcome;     // how the model's part went
    };
    bool needs_work(double now, int keep = memory::kKeepVerbatim);
    Done process(const Ask& ask, double now, std::string_view name = "", std::string_view persona = "", int limit = 3,
                 int keep = memory::kKeepVerbatim, std::string_view rules = "");

private:
    std::string folder_, history_path_, notes_path_, sessions_path_, memories_path_, diary_path_, state_path_,
        archive_dir_;
    std::recursive_mutex lock_;
    std::string rules_;

    json::Value state();
    void save_state(const json::Value& state);
    std::vector<std::string> history_lines();
    void archive(const std::vector<json::Value>& turns);
    std::optional<std::string> ends(const json::Value* session, double now);
    std::optional<json::Value> close(json::Value& state, const std::string& why);
    void save_memories(const std::vector<json::Value>& items);
    void mark_asked(const std::set<int64_t>& ids);
    std::vector<size_t> match_sessions(const std::vector<json::Value>& sessions, std::string_view heard, size_t limit);
    Outcome ask(const Ask& ask, const std::string& prompt, std::string& answer,
                const std::string& system = "You keep a character's memory. Follow the format exactly.");
    Outcome roll(const Ask& ask, int keep);
    std::optional<int> sum_up(const Ask& ask, const json::Value& session, double now, std::string_view name,
                              Outcome& outcome);
    std::optional<Date> diary_due(double now);
    bool write_diary(const Ask& ask, const Date& day, double now, std::string_view name, std::string_view persona,
                     Outcome& outcome);
};

}  // namespace lite::core
