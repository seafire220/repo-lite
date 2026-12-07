// The conversation (the main project's conversation.py, audio.py and stage_link.py, ported) against stand-in
// services: a network that answers from canned replies in the services' own formats, a stage that keeps the lines
// it is sent, a memory that keeps its turns, and a speaker that plays at once, or in real time where the timing is
// what is checked. The speech detector, the notice tone and the loudness are checked against numbers Standard's own
// code gives for the same sound.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <numbers>
#include <thread>

#include "check.hpp"
#include "fakes.hpp"
#include "lite/core/audio.hpp"
#include "lite/core/conversation.hpp"
#include "lite/core/net.hpp"
#include "lite/core/search.hpp"
#include "lite/core/stage_link.hpp"
#include "lite/core/voice.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

using namespace fakes;

TEST(conversation_speaks_a_streamed_reply_with_its_feelings_gestures_and_timers) {
    Rig rig;
    rig.answers("[happy] Hello there! [nod] It is a lovely day. [timer 5m tea] Shall we have some tea?");
    const Reply r = rig.c->respond("Hi Aria!");
    CHECK(r.error.empty() && !r.interrupted);
    CHECK((r.spoken == std::vector<std::string>{"Hello there!", "It is a lovely day.", "Shall we have some tea?"}));

    // What the model was given: the persona, what is remembered, the time, and the words heard last.
    const auto sent = rig.net.requests();
    REQUIRE(!sent.empty() && is_model(sent[0]));
    json::Value body;
    REQUIRE(json::parse(sent[0].body, body));
    const std::string system = body["messages"][0]["content"].string();
    CHECK(system.find("You are Aria, a cheerful friend.") == 0);
    CHECK(system.find("You remember: they like green tea.") != std::string::npos);
    CHECK(system.find("It is now Sunday 06 December 2026, 18:30.") != std::string::npos);
    const auto& last = body["messages"][body["messages"].size() - 1];
    CHECK(last["role"].string() == "user" && last["content"].string() == "Hi Aria!");
    CHECK(rig.memory.verbatim == 12 && rig.memory.room > 2000);
    // Each sentence spoken by the voice, in order.
    std::vector<std::string> said;
    for (const auto& q : sent)
        if (!is_model(q)) said.push_back(spoken_text(q));
    CHECK(said == r.spoken);

    // The timer went to the device; the gesture to the stage, in step with the speech.
    REQUIRE(rig.actions.size() == 1);
    CHECK(rig.actions[0].kind == "timer" && rig.actions[0].seconds == 300 && rig.actions[0].label == "tea");
    const auto lines = rig.lines.all();
    REQUIRE(!lines.empty());
    CHECK(lines.front() == "{\"state\":\"thinking\"}");
    const size_t happy = rig.lines.index_of("{\"emotion\":\"happy\",\"intensity\":1.0}");
    const size_t speaking = rig.lines.index_of("{\"state\":\"speaking\"}");
    const size_t nod = rig.lines.index_of("{\"gesture\":\"nod\",\"intensity\":1.0}");
    CHECK(happy != std::string::npos && speaking != std::string::npos && nod != std::string::npos);
    CHECK(happy < speaking && speaking < nod);   // the mood first; the nod after the first sentence's sound
    // Every sentence's performance, and each of its syllables marked, in order.
    int performs = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].rfind("{\"perform\":", 0) != 0) continue;
        ++performs;
        json::Value p;
        REQUIRE(json::parse(lines[i], p));
        const size_t count = p["perform"]["syllables"].string().size();
        size_t next = 0;
        for (size_t j = i + 1; j < lines.size() && lines[j].rfind("{\"perform\":", 0) != 0; ++j)
            if (lines[j] == "{\"syllable\":" + std::to_string(next) + "}") ++next;
        CHECK(next == count);
    }
    CHECK(performs == 3);
    // It ends with the mouth closed and at rest, and the feeling calms after a while.
    CHECK(rig.lines.index_of("{\"mouth\":0.0}", rig.lines.index_of("{\"syllable\":0}")) != std::string::npos);
    CHECK(lines.back() == "{\"state\":\"idle\"}");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(rig.lines.all().back() == "{\"emotion\":\"neutral\",\"intensity\":1.0}");

    // All of the sound was played (but for the last part of a 20 ms frame), and it was remembered.
    size_t total = 0;
    for (const auto& s : r.spoken) total += bursts(static_cast<int>(std::count(s.begin(), s.end(), ' ')) + 1).size() / 2;
    CHECK(rig.played == total / 480 * 480);
    CHECK(rig.sound.samples.size() == rig.played);
    REQUIRE(rig.memory.turns.size() == 1);
    CHECK(rig.memory.turns[0].heard == "Hi Aria!" && !rig.memory.turns[0].interrupted);
    CHECK(rig.memory.turns[0].said == "Hello there! It is a lovely day. Shall we have some tea?");
    CHECK((rig.kinds() == std::vector<std::string>{"heard", "saying", "saying", "saying", "replied"}));
}

TEST(conversation_guesses_a_feeling_when_the_model_tags_none) {
    Rig rig;
    rig.answers("Oh no, I am so sorry to hear that. That is really sad.");
    const Reply r = rig.c->respond("My cat is ill.");
    CHECK(r.error.empty());
    CHECK(rig.lines.has("{\"emotion\":\"sad\",\"intensity\":1.0}"));
}

TEST(conversation_family_safe_takes_swearing_out_of_what_is_said) {
    Rig rig;
    rig.c->family_safe = true;
    rig.answers("Oh shit, it fell.");
    const Reply r = rig.c->respond("What happened?");
    CHECK((r.spoken == std::vector<std::string>{"Oh, it fell."}));
    json::Value body;
    REQUIRE(json::parse(rig.net.requests()[0].body, body));
    CHECK(body["messages"][0]["content"].string().find(kFamilyRules) != std::string::npos);
}

TEST(conversation_reports_a_failed_voice_and_sounds_the_notice) {
    Rig rig;
    rig.net.set([](const Request& r) -> FakeNet::Canned {
        if (is_model(r)) return {200, sse("[happy] Hello! How are you?")};
        return {401, {"{\"error\":{\"message\":\"Incorrect API key\"}}"}};
    });
    const Reply r = rig.c->respond("Hello");
    CHECK(r.error == "The voice service refused the key (401). Check the key in Settings.");
    CHECK(!r.interrupted && r.spoken.empty());
    CHECK(rig.memory.turns.empty());   // nothing was said
    // The notice: Standard's tone (its first 20 ms frames).
    const auto t = tone();
    REQUIRE(rig.sound.samples.size() == t.size() / 480 * 480);
    CHECK(std::equal(rig.sound.samples.begin(), rig.sound.samples.end(), t.begin()));
    const auto kinds = rig.kinds();
    CHECK((kinds == std::vector<std::string>{"heard", "error", "replied"}));
    const auto lines = rig.lines.all();
    CHECK(lines.back() == "{\"state\":\"idle\"}");
    CHECK(rig.stage.expression() == "neutral");
}

TEST(conversation_reports_a_model_that_refuses_or_is_silent) {
    {
        Rig rig;
        rig.net.set([](const Request&) -> FakeNet::Canned {
            return {401, {"{\"error\":{\"message\":\"Invalid API Key\"}}"}};
        });
        const Reply r = rig.c->respond("Hello");
        CHECK(r.error == "The language model refused the key (401). Check the key in Settings.");
    }
    {
        Rig rig;
        rig.net.set([](const Request&) -> FakeNet::Canned { return {0, {}, 0, false, "no connection"}; });
        const Reply r = rig.c->respond("Hello");
        CHECK(r.error == "The language model could not be reached (no connection)");
    }
    {
        Rig rig;
        rig.llm.set_patience(0.3);
        rig.net.set([](const Request&) -> FakeNet::Canned { return {200, {}, 0, true}; });
        const auto t0 = Clock::now();
        const Reply r = rig.c->respond("Hello");
        CHECK(r.error == "the language model did not answer in time");
        CHECK(seconds_since(t0) < 1.5);
        CHECK(rig.net.stopped_early == 1);   // the request was stopped, not left running
    }
}

TEST(conversation_searches_for_a_model_without_its_own_search) {
    Rig rig;
    int asked = 0;
    rig.net.set([&asked](const Request& r) -> FakeNet::Canned {
        if (is_model(r)) return {200, sse(asked++ == 0 ? "[search weather in Sydney]" : "It is sunny in Sydney today.")};
        return {200, cut(bursts(6), 4800)};
    });
    std::string searched;
    rig.c->search = [&](const std::string& query, std::vector<SearchResult>& found, const std::atomic<bool>&) {
        searched = query;
        found = {{"Sydney weather", "https://example.com", "Sunny,   28 degrees\nand clear."}};
        return Outcome{};
    };
    const Reply r = rig.c->respond("What's the weather in Sydney?");
    CHECK(r.error.empty() && searched == "weather in Sydney");
    CHECK((r.spoken == std::vector<std::string>{"It is sunny in Sydney today."}));
    std::vector<Request> models;
    for (const auto& q : rig.net.requests())
        if (is_model(q)) models.push_back(q);
    REQUIRE(models.size() == 2);
    json::Value first, second;
    REQUIRE(json::parse(models[0].body, first) && json::parse(models[1].body, second));
    CHECK(first["messages"][0]["content"].string().find(kSearchRule) != std::string::npos);
    const auto& m = second["messages"];
    REQUIRE(m.size() >= 4);
    CHECK(m[m.size() - 2]["role"].string() == "assistant" && m[m.size() - 2]["content"].string() == "Let me check.");
    CHECK(m[m.size() - 1]["content"].string() ==
          results_for_model("weather in Sydney", {{"Sydney weather", "", "Sunny,   28 degrees\nand clear."}}));
    CHECK(m[m.size() - 1]["content"].string().find("- Sydney weather: Sunny, 28 degrees and clear.") != std::string::npos);
    CHECK(rig.lines.has("{\"state\":\"thinking\"}"));
}

TEST(conversation_stops_at_once_when_interrupted) {
    Rig rig(true);
    // The voice is slow to send its sound, so the reply is still going when it is interrupted.
    rig.answers("Once upon a time there was a little fox. It lived in a big forest. Every day it went walking.", 0.05);
    const auto t0 = Clock::now();
    auto reply = rig.c->start("Tell me a story");
    while (!rig.lines.has("{\"state\":\"speaking\"}") && seconds_since(t0) < 5)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(rig.lines.has("{\"state\":\"speaking\"}"));
    CHECK(rig.c->busy());
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto asked = Clock::now();
    rig.c->interrupt();
    REQUIRE(reply.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    CHECK(seconds_since(asked) < 0.5);
    const Reply r = reply.get();
    CHECK(r.interrupted && r.error.empty());
    CHECK(!rig.c->busy());
    REQUIRE(rig.memory.turns.size() == 1);
    CHECK(rig.memory.turns[0].interrupted && rig.memory.turns[0].said == "Once upon a time there was a little fox.");
    CHECK(rig.lines.all().back() == "{\"state\":\"idle\"}");
    CHECK(rig.net.stopped_early >= 1);   // the voice's request was stopped
    // A new reply after it works as usual.
    rig.answers("Hello again!");
    const Reply again = rig.c->start("Hi").get();
    CHECK(!again.interrupted && (again.spoken == std::vector<std::string>{"Hello again!"}));
}

TEST(conversation_marks_syllables_as_they_are_heard) {
    Rig rig(true);
    // The first sentence's sound is long; the second's comes at once, so it is held back and its syllables placed
    // over all of its sound.
    const std::string long_sound = bursts(6), short_sound = bursts(4);
    rig.net.set([&](const Request& r) -> FakeNet::Canned {
        if (is_model(r)) return {200, sse("Well, here is a first sentence. Shall we have some tea?")};
        return {200, {spoken_text(r).rfind("Well", 0) == 0 ? long_sound : short_sound}};
    });
    std::mutex m;
    std::optional<double> first_frame;
    rig.c->on_audio = [&](std::span<const int16_t>) {
        std::lock_guard lock(m);
        if (!first_frame) first_frame = seconds_since(rig.lines.t0);
    };
    const Reply r = rig.c->respond("Say something.");
    REQUIRE(r.error.empty() && r.spoken.size() == 2);
    REQUIRE(first_frame.has_value());
    // The second sentence's syllables: when each was heard, against where its sound is.
    std::vector<std::pair<double, std::string>> lines;
    {
        std::lock_guard lock(rig.lines.mutex);
        lines = rig.lines.lines;
    }
    size_t second = 0;
    int performs = 0;
    for (size_t i = 0; i < lines.size(); ++i)
        if (lines[i].second.rfind("{\"perform\":", 0) == 0 && ++performs == 2) second = i;
    REQUIRE(second > 0);
    json::Value p;
    REQUIRE(json::parse(lines[second].second, p));
    const Plan plan = [&] {
        Plan out;
        out.syllables = p["perform"]["syllables"].string();
        return out;
    }();
    // Where Standard places them over the whole sound, given the same plan (the planner's timing comes with it).
    Planner planner(7);
    (void)planner;
    std::vector<double> heard;
    for (size_t i = second + 1; i < lines.size(); ++i)
        if (lines[i].second.rfind("{\"syllable\":", 0) == 0) heard.push_back(lines[i].first);
    REQUIRE(heard.size() == plan.syllables.size());
    // Each mark comes when the sound before it is heard: after the first sentence's sound, in order, within the
    // second sentence's sound.
    const double start2 = *first_frame + static_cast<double>(long_sound.size()) / 2 / Voice::rate + kOutputLatency;
    const double end2 = start2 + static_cast<double>(short_sound.size()) / 2 / Voice::rate;
    CHECK(heard.front() > start2 - 0.04);
    CHECK(heard.back() < end2 + 0.04);
    CHECK(std::is_sorted(heard.begin(), heard.end()));
    // The mouth moved with the sound, a reading every 20 ms.
    size_t mouths = 0;
    for (const auto& [t, l] : lines) mouths += l.rfind("{\"mouth\":", 0) == 0;
    CHECK(mouths >= (long_sound.size() + short_sound.size()) / 2 / 480);
}

TEST(conversation_says_fixed_lines_and_its_greeting) {
    Rig rig(false, "You are Aria.\n\n## Greeting\nHello, I'm Aria!");
    rig.answers("");
    const Reply line = rig.c->say_line("Time to wake up!", "happy");
    CHECK(line.error.empty() && (line.spoken == std::vector<std::string>{"Time to wake up!"}));
    CHECK(rig.lines.has("{\"emotion\":\"happy\",\"intensity\":1.0}"));
    CHECK(rig.lines.all().back() == "{\"state\":\"idle\"}");
    const Reply hello = rig.c->greet().get();
    CHECK((hello.spoken == std::vector<std::string>{"Hello, I'm Aria!"}));
    // A line whose voice fails says so, for the alarm to fall back to its tone.
    rig.net.set([](const Request&) -> FakeNet::Canned { return {500, {"busy"}}; });
    const Reply failed = rig.c->speak_line("Wake up!").get();
    CHECK(failed.error.find("The voice service had a server error (500)") == 0);
    CHECK(rig.memory.turns.empty());   // fixed lines are not conversation
}

TEST(conversation_room_and_patience_as_standards) {
    Rig rig;
    CHECK(rig.c->room(0) == 60000);
    CHECK(rig.c->room(95000) == 4620);   // int((32000 - 400) * 3.2) - 95000 - 1500
    CHECK(rig.c->room(200000) == 2000);
    CHECK(rig.c->patience() == 20.0);
    rig.llm.set_context(8192);
    rig.llm.set_patience(120);
    CHECK(rig.c->room(1000) == static_cast<int>((8192 - 400) * 3.2) - 1000 - 1500);
    CHECK(rig.c->patience() == 120.0);
}

TEST(speaker_runs_markers_when_the_sound_before_them_is_heard) {
    KeptSound out;
    Speaker speaker(&out, 0.06, true);
    const std::string sound = bursts(3);   // 0.66 s
    std::mutex m;
    std::vector<double> marks, levels;
    const auto t0 = Clock::now();
    int step = 0;
    speaker.play(
        [&](SoundItem& item, Clock::time_point) {
            switch (step++) {
                case 0:
                    item.pcm = sound.substr(0, 9600);   // 0.2 s
                    return Speaker::Pull::Item;
                case 1:
                    item.marker = [&] {
                        std::lock_guard lock(m);
                        marks.push_back(seconds_since(t0));
                    };
                    return Speaker::Pull::Item;
                case 2:
                    item.pcm = sound.substr(9600);
                    return Speaker::Pull::Item;
                default:
                    return Speaker::Pull::End;
            }
        },
        Voice::rate, [&](float level) { levels.push_back(level); });
    const double took = seconds_since(t0);
    REQUIRE(marks.size() == 1);
    CHECK(std::abs(marks[0] - (0.2 + 0.06)) < 0.03);   // heard 0.2 s in, after the output's delay
    CHECK(std::abs(took - (static_cast<double>(sound.size()) / 2 / Voice::rate + 0.06)) < 0.06);
    CHECK(levels.size() == sound.size() / 960 + 1 && levels.back() == 0.0f);
    // Stopped part-way: at once.
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        speaker.stop();
    });
    const auto t1 = Clock::now();
    const std::string longer = bursts(20);
    bool given = false;
    speaker.play(
        [&](SoundItem& item, Clock::time_point) {
            if (given) return Speaker::Pull::End;
            given = true;
            item.pcm = longer;
            return Speaker::Pull::Item;
        },
        Voice::rate, [](float) {});
    stopper.join();
    CHECK(seconds_since(t1) < 0.25);
}

TEST(audio_detector_tone_and_loudness_as_standards) {
    // A synthetic recording, made as the numbers from Standard's own audio.py were (see the test's history).
    auto frame = [](bool loud, int n) {
        std::vector<int16_t> f(320);
        for (int i = 0; i < 320; ++i) {
            const int t = n * 320 + i;
            if (!loud) {
                f[static_cast<size_t>(i)] = static_cast<int16_t>(static_cast<int>(40 * std::sin(t * 0.37) + 25 * std::sin(t * 1.91)));
            } else {
                const double env = 0.5 + 0.5 * std::sin(2 * std::numbers::pi * t / 4000.0);
                f[static_cast<size_t>(i)] = static_cast<int16_t>(static_cast<int>(6000 * env * std::sin(2 * std::numbers::pi * 180 * t / 16000)));
            }
        }
        return f;
    };
    Detector d(0.8, 30.0);
    std::vector<std::pair<int, size_t>> utterances;
    for (int n = 0; n < 200; ++n) {
        const auto f = frame(n >= 50 && n < 90, n);
        if (auto pcm = d.feed(f)) utterances.emplace_back(n, pcm->size());
    }
    // Standard: [(129, 18240)], noise -59.988811.
    CHECK((utterances == std::vector<std::pair<int, size_t>>{{129, 18240}}));
    CHECK(std::abs(d.noise - -59.988811) < 1e-6);
    CHECK(loudness(frame(false, 10)) == 0.0f);
    CHECK(std::abs(loudness(frame(true, 60)) - 0.3174576007816922) < 1e-6);
    CHECK(std::abs(Detector().loudness(frame(true, 60)) - 0.5037005342453076) < 1e-6);
    // Standard's notice tone: 6000 samples summing to 0, starting 0, 2, 11, 25, 43, 64.
    const auto t = tone();
    REQUIRE(t.size() == 6000);
    long long sum = 0, size = 0;
    for (int16_t s : t) {
        sum += s;
        size += std::abs(static_cast<int>(s));
    }
    CHECK(sum == 0 && size == 28783414);
    CHECK((std::vector<int16_t>(t.begin(), t.begin() + 6) == std::vector<int16_t>{0, 2, 11, 25, 43, 64}));
    CHECK((std::vector<int16_t>(t.begin() + 2990, t.begin() + 2994) == std::vector<int16_t>{8090, 8190, 8046, 7662}));
}

TEST(stage_link_sends_standards_commands_and_learns_what_the_character_can_do) {
    std::vector<std::string> sent;
    StageLink link([&](const std::string& l) {
        sent.push_back(l);
        return true;
    });
    link.state("listening");
    link.mouth(0.4567);
    link.mouth(1);
    link.express("happy", 0.8);
    link.express("happy", 0.8);   // the same feeling again: nothing sent
    CHECK(!link.gesture("wave"));   // not among the default gestures
    CHECK(link.gesture("nod"));
    link.clock(25.5);
    link.heard(1.7);
    link.temperament(1.2, 0.9);
    link.gestures_off({"shake", "bow"});
    Plan plan;
    plan.syllables = "aeo";
    plan.events = {{0, "nod", 1.0f}, {2, "tilt", 0.7f}};
    link.perform(plan);
    CHECK((sent == std::vector<std::string>{
                       "{\"state\":\"listening\"}", "{\"mouth\":0.457}", "{\"mouth\":1.0}",
                       "{\"emotion\":\"happy\",\"intensity\":0.8}", "{\"gesture\":\"nod\",\"intensity\":1.0}",
                       "{\"clock\":1.5}", "{\"heard\":1.0}", "{\"temperament\":{\"energy\":1.2,\"expressiveness\":0.9}}",
                       "{\"gestures_off\":[\"bow\",\"shake\"]}",
                       "{\"perform\":{\"syllables\":\"aeo\",\"events\":[[0,\"nod\",1.0],[2,\"tilt\",0.7]]}}"}));
    // The stage says what this character can do.
    link.express("sad");
    link.event("{\"event\":\"ready\",\"gestures\":[\"wave\",\"nod\"],\"strokes\":{\"wave\":0.4},\"emotions\":[\"happy\"],"
               "\"actions\":[\"stretch\"],\"param_names\":[\"ParamAngleX\"]}");
    CHECK((link.gestures() == std::vector<std::string>{"wave", "nod"}));
    CHECK(std::abs(link.strokes().at("wave") - 0.4f) < 1e-6f && link.expression() == "neutral");
    CHECK((link.actions() == std::vector<std::string>{"stretch"}) && link.params().size() == 1);
    CHECK(link.gesture("wave"));
    CHECK(json_number(0.0, 3) == "0.0" && json_number(0.1235, 2) == "0.12" && json_number(2, 2) == "2.0");
}

TEST(search_asks_and_reads_as_standard) {
    const Request r = tavily_request("tvly-test-not-real", "weather in Sydney");
    CHECK(r.url == "https://api.tavily.com/search");
    json::Value body;
    REQUIRE(json::parse(r.body, body));
    CHECK(body["query"].string() == "weather in Sydney" && body["max_results"].number() == 4);
    CHECK(r.body.find("tvly-test") == std::string::npos);
    std::vector<SearchResult> found;
    CHECK(tavily_results(200, "{\"results\":[{\"title\":\"A\",\"url\":\"u\",\"content\":\"one  two\"}]}", found).ok);
    CHECK(found.size() == 1 && found[0].content == "one  two");
    CHECK(!tavily_results(401, "{\"detail\":{\"error\":\"bad key\"}}", found).ok);
    CHECK(results_for_model("x", {}) == "(The web search for \"x\" found nothing. Say so briefly.)");
    // Long results are cut to 1800 characters in all.
    std::vector<SearchResult> many(3, SearchResult{"T", "", std::string(1000, 'w')});
    const std::string text = results_for_model("q", many);
    CHECK(text.find("- T: ") != std::string::npos && text.size() < 1800 + 300);
}
