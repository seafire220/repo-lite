#include "lite/core/conversation.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>

#include "lite/core/prompt.hpp"
#include "lite/core/syllables.hpp"
#include "lite/core/threads.hpp"
#include "lite/json.hpp"

namespace lite::core {

// A sentence from the model's writer: a piece to say, the end, or how the stream failed.
struct Conversation::Sentence {
    enum class Kind { Piece, End, Error } kind = Kind::End;
    Piece piece;
    Outcome error;
};

// What the player takes in order: sound, or what happens as the sound before it is heard.
struct Conversation::Audio {
    enum class Kind { Sound, Emotion, Gesture, Perform, Syllable, Text, Error, End } kind = Kind::End;
    std::string data;   // sound (16-bit samples as bytes), a feeling, a gesture or a sentence
    int syllable = 0;
    std::shared_ptr<const Plan> plan;
    Outcome error;
};

// What is being done (a reply, a line, a greeting), for interrupt().
struct Conversation::Active {
    Turn turn;
    bool counts = false;   // a reply or a line: interrupting it marks it interrupted
    std::atomic<bool> interrupted{false};
};

namespace {

// A sentence's sound as it comes from the voice.
struct Chunk {
    enum class Kind { Sound, End, Error } kind = Kind::End;
    std::string pcm;
    Outcome error;
};

const Outcome kStopped{false, "stopped", false};

size_t characters(std::string_view s) {
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}

std::string text_event(std::string_view text) { return "{\"text\":" + json::quote(text) + "}"; }

std::string joined(const std::vector<std::string>& parts) {
    std::string all;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) all += " ";
        all += parts[i];
    }
    return all;
}

}  // namespace

std::string Reply::said() const { return py_strip(joined(spoken)); }

Conversation::Conversation(Services services, std::string persona, uint64_t seed)
    : s_(services), persona_(std::move(persona)), planner_(seed) {}

Conversation::~Conversation() {
    interrupt();
    {
        std::lock_guard lock(starting_);
        join_task();
    }
    stop_calming();
}

// ----- what is being done, and interrupting it

std::shared_ptr<Conversation::Active> Conversation::begin(bool counts) {
    auto a = std::make_shared<Active>();
    a->counts = counts;
    std::lock_guard lock(mutex_);
    active_ = a;
    return a;
}

void Conversation::end(const std::shared_ptr<Active>& a) {
    std::lock_guard lock(mutex_);
    if (active_ == a) active_.reset();
}

void Conversation::interrupt() {
    std::shared_ptr<Active> a;
    {
        std::lock_guard lock(mutex_);
        a = active_;
    }
    if (a && a->counts) a->interrupted = true;
    s_.speaker->stop();
    if (a) a->turn.stop();
}

void Conversation::join_task() {
    if (!task_.joinable()) return;
    if (task_.get_id() == std::this_thread::get_id()) task_.detach();   // asked from its own callbacks
    else task_.join();
}

void Conversation::wait() {
    std::lock_guard lock(starting_);
    join_task();
}

std::shared_future<Reply> Conversation::in_background(std::function<Reply(const std::shared_ptr<Active>&)> work,
                                                      bool counts) {
    std::lock_guard lock(starting_);
    interrupt();
    join_task();
    auto a = begin(counts);
    auto promise = std::make_shared<std::promise<Reply>>();
    std::shared_future<Reply> result = promise->get_future().share();
    running_ = true;
    task_ = start_thread("reply", kReplyStack, [this, a, promise, work = std::move(work)] {
        Reply r = work(a);
        running_ = false;
        promise->set_value(std::move(r));
    });
    return result;
}

std::shared_future<Reply> Conversation::start(std::string heard, std::string prompt) {
    return in_background([this, heard = std::move(heard), prompt = std::move(prompt)](const auto& a) {
        return respond_in(a, heard, prompt);
    }, true);
}

std::shared_future<Reply> Conversation::speak_line(std::string text, std::optional<std::string> emotion, Voice* voice) {
    return in_background([this, text = std::move(text), emotion = std::move(emotion), voice](const auto& a) {
        return say_line_in(a, text, emotion, voice);
    }, true);
}

std::shared_future<Reply> Conversation::greet() {
    return in_background([this](const auto& a) { return greet_in(a); }, false);
}

Reply Conversation::respond(const std::string& heard, const std::string& prompt) {
    return respond_in(begin(true), heard, prompt);
}

Reply Conversation::say_line(const std::string& text, std::optional<std::string> emotion, Voice* voice) {
    return say_line_in(begin(true), text, std::move(emotion), voice);
}

// ----- the feeling that lingers after a reply

void Conversation::calm_later() {
    stop_calming();
    std::lock_guard lock(calm_mutex_);
    calm_cancel_ = false;
    calm_ = start_thread("calm", kSmallStack, [this] {
        std::unique_lock wait(calm_mutex_);
        const bool cancelled = calm_wake_.wait_for(wait, std::chrono::duration<double>(mood_linger),
                                                   [&] { return calm_cancel_; });
        wait.unlock();
        if (!cancelled) s_.stage->express("neutral");
    });
}

void Conversation::stop_calming() {
    {
        std::lock_guard lock(calm_mutex_);
        calm_cancel_ = true;
    }
    calm_wake_.notify_all();
    if (calm_.joinable() && calm_.get_id() != std::this_thread::get_id()) calm_.join();
}

// ----- small things

void Conversation::event(std::string_view kind, const std::string& data) {
    if (on_event) on_event(kind, data);
}

std::vector<std::string> Conversation::available_gestures() const {
    std::vector<std::string> all = gestures ? *gestures : s_.stage->gestures();
    const auto off = s_.stage->disabled();
    std::erase_if(all, [&](const std::string& g) { return off.count(g) > 0; });
    return all;
}

std::string Conversation::today_text() { return today ? today() : std::string(); }

std::tm Conversation::local_time() const {
    if (now) return now();
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    return tm;
}

int Conversation::room(size_t used) const {
    // (No model: a conversation made only to say a fixed line, as an alarm does when none is chosen.)
    const int tokens = s_.llm && s_.llm->context() > 0 ? s_.llm->context() : 32000;
    const int reply = s_.llm && s_.llm->max_tokens() > 0 ? s_.llm->max_tokens() : 400;
    const int fits = static_cast<int>((tokens - reply) * kCharsPerToken) - static_cast<int>(used) - 1500;
    return std::max(2000, std::min(fits, 60000));
}

double Conversation::patience() const {
    return s_.llm && s_.llm->patience() > 0 ? s_.llm->patience() : kFirstWordsTimeout;
}

void Conversation::notice() { s_.speaker->play(tone(), 24000); }

// ----- a reply

Reply Conversation::respond_in(const std::shared_ptr<Active>& a, const std::string& heard, const std::string& prompt) {
    stop_calming();
    Reply reply;
    reply.heard = heard;
    if (!s_.llm) {   // one made only to say fixed lines
        reply.error = "no language model is chosen yet";
        end(a);
        return reply;
    }
    event(prompt.empty() ? "heard" : "speaking first", text_event(heard));
    s_.stage->state("thinking");
    const std::vector<std::string> gestures_now = available_gestures();
    const std::string today_now = today_text();
    const std::tm when = local_time();
    const bool can_search = static_cast<bool>(search);
    const std::string base = system_prompt(persona_, "", when, can_search, gestures_now, family_safe, today_now);
    const std::string& asked = prompt.empty() ? heard : prompt;
    Memory::Context remembered;
    if (s_.memory) remembered = s_.memory->context(heard, room(characters(base) + characters(asked)), history_turns);
    std::vector<Message> messages = std::move(remembered.past);
    messages.push_back({"user", asked});
    const std::string system =
        system_prompt(persona_, remembered.remembered, when, can_search, gestures_now, family_safe, today_now);
    const double limit = std::max(kReplyTimeout, patience() + 60);

    for (int round = 0; round < 2; ++round) {   // a reply, and at most one answer from search results
        std::vector<std::string> queries;
        Outcome spoken;
        {
            Channel<Sentence> sentences(a->turn);
            Stopper writing(a->turn);
            std::thread writer = start_thread("model", kNetStack, [&] { write(system, messages, sentences, writing.flag); });
            spoken = speak(a->turn, sentences, reply, &queries, *s_.voice, after(limit));
            writing.close();
            sentences.close();
            writer.join();
        }
        if (a->turn.stopped()) break;
        if (!spoken.ok) {
            reply.error = spoken.message;
            break;
        }
        if (queries.empty() || !search || round == 1) break;
        s_.stage->state("thinking");
        event("searching", "{\"query\":" + json::quote(queries[0]) + "}");
        std::vector<SearchResult> found;
        Outcome searched;
        {
            Stopper searching(a->turn);
            searched = search(queries[0], found, searching.flag);
        }
        if (a->turn.stopped()) break;
        if (!searched.ok) {
            reply.error = searched.message;
            break;
        }
        const std::string so_far = joined(reply.spoken);
        messages.push_back({"assistant", so_far.empty() ? std::string("Let me check.") : so_far});
        messages.push_back({"user", results_for_model(queries[0], found)});
    }

    reply.interrupted = a->interrupted || a->turn.stopped();
    if (reply.interrupted) {
        reply.error.clear();
        s_.speaker->stop();
    }
    s_.stage->mouth(0.0);
    if (reply.interrupted || !reply.error.empty()) s_.stage->express("neutral");
    else calm_later();
    const std::string said = reply.said();
    if ((!said.empty() || reply.interrupted) && s_.memory) s_.memory->add_turn(heard, said, reply.interrupted);
    if (!reply.error.empty()) {
        event("error", "{\"message\":" + json::quote(reply.error) + "}");
        notice();
    }
    s_.stage->state("idle");
    event("replied", "{\"text\":" + json::quote(said) + ",\"interrupted\":" + (reply.interrupted ? "true" : "false") +
                         ",\"error\":" + (reply.error.empty() ? std::string("null") : json::quote(reply.error)) + "}");
    end(a);
    return reply;
}

void Conversation::write(const std::string& system, const std::vector<Message>& messages, Channel<Sentence>& sentences,
                         const std::atomic<bool>& stop) {
    Splitter splitter;
    auto put = [&](std::vector<Piece> pieces) {
        for (auto& p : pieces) {
            Sentence s;
            s.kind = Sentence::Kind::Piece;
            s.piece = std::move(p);
            sentences.put(std::move(s));
        }
    };
    const Outcome o = stream_reply(
        *s_.net, *s_.llm, system, messages, [&](std::string_view piece) { put(splitter.feed(piece)); }, stop);
    if (stop.load()) return;
    if (!o.ok) {
        Sentence failed;
        failed.kind = Sentence::Kind::Error;
        failed.error = o;
        sentences.put(std::move(failed));
        return;
    }
    put(splitter.flush());
    sentences.put(Sentence{});
}

// ----- speaking sentences as they come

Outcome Conversation::speak(Turn& turn, Channel<Sentence>& sentences, Reply& reply, std::vector<std::string>* queries,
                           Voice& voice, std::optional<Clock::time_point> deadline) {
    const Outcome too_long{false, "the reply took too long", true};
    auto within = [&](Clock::time_point t) { return deadline ? std::min(t, *deadline) : t; };
    auto overdue = [&] { return deadline && Clock::now() >= *deadline; };

    Sentence first;
    const auto got = sentences.take(first, within(after(patience())));
    if (got == Channel<Sentence>::Got::Closed) return kStopped;
    if (got == Channel<Sentence>::Got::Timeout)
        return overdue() ? too_long : Outcome{false, "the language model did not answer in time", true};
    if (first.kind == Sentence::Kind::Error) return first.error;

    SubTurn fetching(turn);
    Channel<Audio> audio(fetching, 64);
    {
        std::lock_guard lock(clock_);
        queued_ = played_ = 0.0;
    }
    std::thread fetcher = start_thread("voice", kNetStack, [&, item = std::move(first)] {
        fetch_all(fetching, sentences, audio, item, queries, voice);
    });

    std::optional<Outcome> failed;
    bool timed_out = false;
    const Speaker::Source source = [&](SoundItem& item, Clock::time_point until) {
        for (;;) {
            if (overdue()) {
                timed_out = true;
                return Speaker::Pull::End;
            }
            Audio entry;
            const auto took = audio.take(entry, within(until));
            if (took == Channel<Audio>::Got::Closed) return Speaker::Pull::End;
            if (took == Channel<Audio>::Got::Timeout) continue;   // the deadline is checked above; else wait again
            switch (entry.kind) {
                case Audio::Kind::End:
                    return Speaker::Pull::End;
                case Audio::Kind::Error:
                    failed = entry.error;
                    return Speaker::Pull::End;
                case Audio::Kind::Sound:
                    item.pcm = std::move(entry.data);
                    return Speaker::Pull::Item;
                case Audio::Kind::Emotion:   // markers: each runs as the sound before it is heard
                    item.marker = [this, e = entry.data] { s_.stage->express(e); };
                    return Speaker::Pull::Item;
                case Audio::Kind::Gesture:
                    item.marker = [this, g = entry.data] { s_.stage->gesture(g); };
                    return Speaker::Pull::Item;
                case Audio::Kind::Perform:
                    item.marker = [this, p = entry.plan] { s_.stage->perform(*p); };
                    return Speaker::Pull::Item;
                case Audio::Kind::Syllable:
                    item.marker = [this, k = entry.syllable] { s_.stage->syllable(k); };
                    return Speaker::Pull::Item;
                case Audio::Kind::Text:
                    reply.spoken.push_back(entry.data);
                    event("saying", text_event(entry.data));
                    s_.stage->state("speaking");
                    if (on_caption) {   // shown as the sentence's sound starts
                        item.marker = [this, t = entry.data] { on_caption(t); };
                        return Speaker::Pull::Item;
                    }
                    continue;
            }
        }
    };
    s_.speaker->play(source, Voice::rate, [this](float level) {
        {
            std::lock_guard lock(clock_);
            played_ += kFrame;
        }
        s_.stage->mouth(level);
    }, on_audio);
    sentences.close();
    fetching.stop();
    fetcher.join();
    if (turn.stopped()) return kStopped;
    if (timed_out) return too_long;
    if (failed) return *failed;
    return {};
}

void Conversation::fetch_all(Turn& turn, Channel<Sentence>& sentences, Channel<Audio>& audio, Sentence item,
                             std::vector<std::string>* queries, Voice& voice) {
    auto fail = [&](Outcome why) {
        Audio e;
        e.kind = Audio::Kind::Error;
        e.error = std::move(why);
        audio.put(std::move(e));
    };
    auto mark = [&](Audio::Kind kind, std::string data) {
        Audio e;
        e.kind = kind;
        e.data = std::move(data);
        return audio.put(std::move(e));
    };
    bool first = true, tagged = false;
    std::optional<std::string> feeling;
    for (;;) {
        if (item.kind == Sentence::Kind::End) break;
        if (item.kind == Sentence::Kind::Error) return fail(item.error);
        std::string text = item.piece.text;
        std::optional<std::string> emotion = item.piece.emotion;
        if (emotion && emotion->empty()) emotion.reset();
        if (family_safe && !text.empty()) text = soften(text);
        if (emotion) {
            tagged = true;
        } else if (!text.empty() && !tagged) {
            // The model tagged no feeling in this reply (yet): guess one from the words.
            auto guess = guess_feeling(text);
            if (guess && guess != feeling) emotion = guess;
        }
        if (emotion) {   // the mood first, so a gesture asked for plays on top of it
            feeling = emotion;
            if (!mark(Audio::Kind::Emotion, *emotion)) return;
        }
        std::set<std::string> asked;
        for (const Action& action : item.piece.actions) {
            if (action.kind == "search") {
                if (queries) queries->push_back(action.query);
            } else if (action.kind == "gesture") {
                asked.insert(action.name);
                if (!mark(Audio::Kind::Gesture, action.name)) return;   // in step with the speech
            } else if (on_action) {
                on_action(action);
            }
        }
        if (!text.empty()) {
            const std::optional<Plan> p = plan(text, asked, first);
            first = false;
            if (p) {
                Audio e;
                e.kind = Audio::Kind::Perform;
                e.plan = std::make_shared<const Plan>(*p);
                if (!audio.put(std::move(e))) return;
            }
            if (!queue_sound(turn, text, p, audio, voice)) return;
        }
        const auto got = sentences.take(item, after(std::max(kReplyTimeout, patience())));
        if (got == Channel<Sentence>::Got::Closed) return;
        if (got == Channel<Sentence>::Got::Timeout) return fail({false, "the language model stopped part-way", true});
    }
    audio.put(Audio{});
}

std::optional<Plan> Conversation::plan(const std::string& text, const std::set<std::string>& asked, bool first) {
    const std::vector<std::string> available = available_gestures();
    const std::map<std::string, float> strokes = s_.stage->strokes();
    planner_.expressiveness = expressiveness.load();
    return planner_.plan(text, std::set<std::string>(available.begin(), available.end()), asked, first, &strokes);
}

double Conversation::still_to_hear() {
    std::lock_guard lock(clock_);
    return queued_ - played_;
}

bool Conversation::put_audio(Channel<Audio>& audio, std::string data) {
    {
        std::lock_guard lock(clock_);
        queued_ += static_cast<double>(data.size()) / 2 / Voice::rate;
    }
    Audio e;
    e.kind = Audio::Kind::Sound;
    e.data = std::move(data);
    return audio.put(std::move(e));
}

bool Conversation::queue_whole(const std::string& text, const std::string& pcm, const std::optional<Timing>& timing,
                               Channel<Audio>& audio) {
    Audio said;
    said.kind = Audio::Kind::Text;
    said.data = text;
    if (!audio.put(std::move(said))) return false;
    std::vector<int64_t> offsets;
    if (timing) {
        std::vector<int16_t> samples(pcm.size() / 2);
        std::memcpy(samples.data(), pcm.data(), samples.size() * 2);
        for (int64_t o : syllable_offsets(samples, Voice::rate, *timing)) offsets.push_back(o * 2);
    }
    const int64_t size = static_cast<int64_t>(pcm.size());
    const int64_t step = static_cast<int64_t>(Voice::rate * 0.2) * 2;
    std::vector<int64_t> cuts = {0};
    for (int64_t o : offsets)
        if (o >= 0 && o < size) cuts.push_back(o);
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::map<int64_t, int> marks;
    for (size_t k = 0; k < offsets.size(); ++k) marks[offsets[k]] = static_cast<int>(k);
    for (size_t i = 0; i < cuts.size(); ++i) {
        const int64_t cut = cuts[i], end = i + 1 < cuts.size() ? cuts[i + 1] : size;
        if (auto m = marks.find(cut); m != marks.end()) {
            Audio e;
            e.kind = Audio::Kind::Syllable;
            e.syllable = m->second;
            if (!audio.put(std::move(e))) return false;
        }
        for (int64_t piece = cut; piece < end; piece += step) {
            const int64_t stop = std::min(end, piece + step);
            if (!put_audio(audio, pcm.substr(static_cast<size_t>(piece), static_cast<size_t>(stop - piece)))) return false;
        }
    }
    return true;
}

bool Conversation::queue_sound(Turn& turn, const std::string& text, const std::optional<Plan>& p,
                               Channel<Audio>& audio, Voice& voice) {
    const int count = p ? static_cast<int>(p->syllables.size()) : 0;
    std::optional<Timing> timing;
    if (count) timing = timing_of(*p);
    auto fail = [&](Outcome why) {
        Audio e;
        e.kind = Audio::Kind::Error;
        e.error = std::move(why);
        audio.put(std::move(e));
        return false;
    };

    // The voice's sound for the sentence, chunk by chunk, from a pump of its own.
    SubTurn sounding(turn);
    Channel<Chunk> incoming(sounding);
    Stopper pumping(sounding);
    std::thread pump = start_thread("sound", kNetStack, [&] {
        const Outcome o = stream_voice(
            *s_.net, voice, text,
            [&](std::span<const int16_t> samples) {
                Chunk c;
                c.kind = Chunk::Kind::Sound;
                c.pcm.assign(reinterpret_cast<const char*>(samples.data()), samples.size() * 2);
                incoming.put(std::move(c));
            },
            pumping.flag);
        if (pumping.flag.load()) return;
        Chunk last;
        if (!o.ok) {
            last.kind = Chunk::Kind::Error;
            last.error = o;
        }
        incoming.put(std::move(last));
    });
    struct Done {
        SubTurn& turn;
        std::thread& pump;
        ~Done() {
            turn.stop();
            pump.join();
        }
    } done{sounding, pump};

    // Syllables are placed best over a sentence's whole sound. A later sentence is held back until all of its sound
    // has come, as long as the sound before it is still being heard (so the voice never waits for it); otherwise
    // its syllables are marked as the sound streams in.
    std::vector<std::string> held;
    const double waiting = still_to_hear() - kHoldMargin;
    if (count && waiting > 0) {
        const auto deadline = after(waiting);
        while (Clock::now() < deadline) {
            Chunk c;
            const auto got = incoming.take(c, deadline);
            if (got == Channel<Chunk>::Got::Timeout) break;
            if (got == Channel<Chunk>::Got::Closed) return false;
            if (c.kind == Chunk::Kind::Error) return fail(c.error);
            if (c.kind == Chunk::Kind::End) {
                std::string whole;
                for (const auto& h : held) whole += h;
                return queue_whole(text, whole, timing, audio);
            }
            held.push_back(std::move(c.pcm));
        }
    }
    // It streams on: marks as the sound comes (what was held back goes first).
    std::optional<SyllableMarks> marks;
    if (count) marks.emplace(Voice::rate, *timing);
    bool started = false;
    auto pieces = [&](std::vector<SyllableMarks::Out> out) {
        for (auto& piece : out) {
            if (piece.syllable < 0) {
                if (!put_audio(audio, std::move(piece.sound))) return false;
            } else {
                Audio e;
                e.kind = Audio::Kind::Syllable;
                e.syllable = piece.syllable;
                if (!audio.put(std::move(e))) return false;
            }
        }
        return true;
    };
    auto out = [&](std::string chunk) {
        if (!started) {   // counted as said only once its sound exists
            Audio said;
            said.kind = Audio::Kind::Text;
            said.data = text;
            if (!audio.put(std::move(said))) return false;
            started = true;
        }
        return marks ? pieces(marks->feed(chunk)) : put_audio(audio, std::move(chunk));
    };
    for (auto& h : held)
        if (!out(std::move(h))) return false;
    for (;;) {
        Chunk c;
        const auto got = incoming.take(c, after(3600));
        if (got == Channel<Chunk>::Got::Timeout) continue;
        if (got == Channel<Chunk>::Got::Closed) return false;
        if (c.kind == Chunk::Kind::Error) return fail(c.error);
        if (c.kind == Chunk::Kind::End) break;
        if (!out(std::move(c.pcm))) return false;
    }
    return marks ? pieces(marks->flush()) : true;
}

// ----- fixed lines

Reply Conversation::say_line_in(const std::shared_ptr<Active>& a, const std::string& text,
                                std::optional<std::string> emotion, Voice* voice) {
    stop_calming();
    Reply reply;
    Outcome spoken;
    {
        Channel<Sentence> sentences(a->turn);
        Sentence line;
        line.kind = Sentence::Kind::Piece;
        line.piece.text = text;
        line.piece.emotion = emotion;
        sentences.put(std::move(line));
        sentences.put(Sentence{});
        spoken = speak(a->turn, sentences, reply, nullptr, voice ? *voice : *s_.voice, std::nullopt);
    }
    if (a->interrupted || a->turn.stopped()) {
        reply.interrupted = true;
        s_.speaker->stop();
    } else if (!spoken.ok) {
        reply.error = spoken.message;
    }
    s_.stage->mouth(0.0);
    s_.stage->state("idle");
    end(a);
    if (emotion) calm_later();
    return reply;
}

Reply Conversation::greet_in(const std::shared_ptr<Active>& a) {
    const std::string greeting = split_persona(persona_).second;
    Reply reply;
    if (greeting.empty()) {
        end(a);
        return reply;
    }
    Outcome spoken;
    {
        Channel<Sentence> sentences(a->turn);
        Sentence line;
        line.kind = Sentence::Kind::Piece;
        line.piece.text = greeting;
        line.piece.emotion = "happy";
        sentences.put(std::move(line));
        sentences.put(Sentence{});
        spoken = speak(a->turn, sentences, reply, nullptr, *s_.voice, std::nullopt);
    }
    reply.interrupted = a->turn.stopped();
    if (!reply.interrupted && !spoken.ok) {
        reply.error = spoken.message;
        event("error", "{\"message\":" + json::quote(reply.error) + "}");
    }
    calm_later();
    s_.stage->state("idle");
    end(a);
    return reply;
}

}  // namespace lite::core
