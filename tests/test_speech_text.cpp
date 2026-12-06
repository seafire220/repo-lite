// What the conversation does with words and sound, against a recording of Standard's own core
// (fixtures/speech_text.json, made by tools/record_standard/record_speech.py): replies streamed in pieces of several
// sizes cut into sentences with their feelings and actions, the smaller rules (tags, durations, stage directions,
// what is said aloud, the speaking rules, family-safe softening, the persona's greeting), the instructions a reply is
// given, and where each syllable is heard in four test recordings.
#include <cstring>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/prompt.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/syllables.hpp"
#include "lite/core/voice.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

namespace {

const json::Value& recording() {
    static json::Value value = [] {
        std::string text;
        host::read_text(check::fixture("speech_text.json"), text);
        json::Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

// An action as Standard's dict.
bool same_action(const Action& a, const json::Value& want) {
    if (a.kind != want["kind"].string()) return false;
    if (a.kind == "gesture") return a.name == want["name"].string();
    if (a.kind == "timer") return a.seconds == static_cast<int>(want["seconds"].number()) && a.label == want["label"].string();
    if (a.kind == "alarm") return a.time == want["time"].string() && a.label == want["label"].string();
    if (a.kind == "cancel") return a.label == want["label"].string();
    if (a.kind == "search") return a.query == want["query"].string();
    return false;
}

// A tag's meaning as Standard's tuple (null, ["drop", null], ["emotion", name], ["action", {...}]).
bool same_meaning(const std::optional<TagMeaning>& m, const json::Value& want) {
    if (want.is_null()) return !m.has_value();
    if (!m) return false;
    const std::string kind = want[0].string();
    if (kind == "drop") return m->kind == TagMeaning::Kind::Drop;
    if (kind == "emotion") return m->kind == TagMeaning::Kind::Emotion && m->emotion == want[1].string();
    return m->kind == TagMeaning::Kind::Action && same_action(m->action, want[1]);
}

std::vector<std::string> strings(const json::Value& list) {
    std::vector<std::string> out;
    for (const auto& v : list.items()) out.push_back(v.string());
    return out;
}

Timing timing_from(const json::Value& t) {
    Timing out;
    for (const auto& a : t["at"].items()) out.at.push_back(a.number());
    out.length = t["length"].number();
    for (const auto& c : t["clauses"].items())
        out.clauses.push_back({static_cast<int>(c[0].number()), c[1].number(), c[2].string() == "end"});
    return out;
}

}  // namespace

TEST(speech_text_cuts_streamed_replies_as_standard_does) {
    const auto& rec = recording();
    REQUIRE(rec["replies"].size() > 0);
    size_t same = 0, total = 0;
    for (const auto& r : rec["replies"].items()) {
        const std::string text = r["text"].string();
        std::vector<size_t> sizes;
        for (const auto& n : r["chunks"].items()) sizes.push_back(static_cast<size_t>(n.number()));
        // The same pieces Standard fed: by characters, as Python cuts a str.
        const std::u32string u = to_u32(text);
        Splitter s;
        std::vector<Piece> got;
        for (size_t at = 0, k = 0; at < u.size(); ++k) {
            const size_t n = sizes[k % sizes.size()];
            for (auto& p : s.feed(to_utf8(std::u32string_view(u).substr(at, n)))) got.push_back(std::move(p));
            at += n;
        }
        for (auto& p : s.flush()) got.push_back(std::move(p));
        const auto& want = r["pieces"];
        bool ok = got.size() == want.size();
        for (size_t i = 0; ok && i < got.size(); ++i) {
            const auto& w = want[i];
            ok = got[i].text == w[0].string() &&
                 (w[1].is_null() ? !got[i].emotion : got[i].emotion && *got[i].emotion == w[1].string()) &&
                 got[i].actions.size() == w[2].size();
            for (size_t a = 0; ok && a < got[i].actions.size(); ++a) ok = same_action(got[i].actions[a], w[2][a]);
        }
        ++total;
        if (ok) {
            ++same;
        } else {
            std::printf("  differs (chunks of %zu): %s\n", sizes[0], text.c_str());
            for (const auto& p : got) std::printf("    got: [%s] %s\n", p.emotion ? p.emotion->c_str() : "-", p.text.c_str());
        }
    }
    std::printf("  %zu of %zu streamed replies cut as Standard cuts them\n", same, total);
    CHECK(same == total);
}

TEST(speech_text_small_rules_as_standards) {
    const auto& rec = recording();
    for (const auto& d : rec["durations"].items()) {
        auto got = parse_duration(d[0].string());
        CHECK(d[1].is_null() ? !got : got && *got == static_cast<int>(d[1].number()));
    }
    for (const auto& t : rec["tags"].items()) {
        const bool ok = same_meaning(parse_tag(t[0].string()), t[1]);
        if (!ok) std::printf("  tag differs: [%s]\n", t[0].string().c_str());
        CHECK(ok);
    }
    for (const auto& d : rec["directions"].items()) {
        const bool ok = same_meaning(stage_direction(d[0].string(), d[1].boolean()), d[2]);
        if (!ok) std::printf("  direction differs: %s\n", d[0].string().c_str());
        CHECK(ok);
    }
    for (const auto& c : rec["spoken"].items()) CHECK(clean_for_speech(c[0].string()) == c[1].string());
    for (const auto& r : rec["rules"].items()) {
        const bool ok = speech_rules(strings(r[0])) == r[1].string();
        if (!ok) std::printf("  rules differ for %zu gestures:\n%s\n", r[0].size(), speech_rules(strings(r[0])).c_str());
        CHECK(ok);
    }
    for (const auto& s : rec["soften"].items()) {
        const bool ok = soften(s[0].string()) == s[1].string();
        if (!ok) std::printf("  softening differs: '%s' -> '%s'\n", s[0].string().c_str(), soften(s[0].string()).c_str());
        CHECK(ok);
    }
    for (const auto& p : rec["personas"].items()) {
        auto [body, greeting] = split_persona(p[0].string());
        CHECK(body == p[1][0].string() && greeting == p[1][1].string());
    }
}

TEST(speech_text_instructions_as_standards) {
    std::tm now{};
    now.tm_year = 2026 - 1900;
    now.tm_mon = 11;
    now.tm_mday = 6;
    now.tm_wday = 0;   // a Sunday
    now.tm_hour = 18;
    now.tm_min = 30;
    size_t same = 0;
    for (const auto& p : recording()["prompts"].items()) {
        const std::string got = system_prompt(p["persona"].string(), p["remembered"].string(), now,
                                              p["search_tag"].boolean(), strings(p["gestures"]),
                                              p["family_safe"].boolean(), p["today"].string());
        if (got == p["prompt"].string()) ++same;
        else std::printf("  instructions differ:\n---\n%s\n---\n%s\n", got.c_str(), p["prompt"].string().c_str());
    }
    CHECK(same == recording()["prompts"].size());
}

TEST(speech_text_syllables_heard_where_standard_hears_them) {
    const auto& rec = recording();
    for (const auto& e : rec["even_timing"].items()) {
        const Timing t = even_timing(static_cast<int>(e[0].number()));
        CHECK(t.at.size() == e[1]["at"].size() && t.length == e[1]["length"].number() && t.clauses.empty());
    }
    for (const auto& h : rec["heard"].items()) {
        std::string wav, pcm, why;
        REQUIRE(host::read_text(check::fixture("speech/" + h["file"].string()), wav));
        const int rate = static_cast<int>(h["rate"].number());
        REQUIRE(wav_samples(wav, rate, pcm, why));
        std::vector<int16_t> samples(pcm.size() / 2);
        std::memcpy(samples.data(), pcm.data(), samples.size() * 2);
        const Timing timing = timing_from(h["timing"]);
        // From the whole sound.
        const auto offsets = syllable_offsets(samples, rate, timing);
        bool whole = offsets.size() == h["offsets"].size();
        for (size_t i = 0; whole && i < offsets.size(); ++i) whole = offsets[i] == static_cast<int64_t>(h["offsets"][i].number());
        // As it streams in, in pieces of 3200 bytes.
        SyllableMarks marks(rate, timing);
        std::vector<std::pair<int64_t, int>> streamed;
        int64_t pos = 0;
        for (size_t at = 0; at < pcm.size(); at += 3200) {
            for (const auto& o : marks.feed(std::string_view(pcm).substr(at, 3200))) {
                if (o.syllable < 0) pos += static_cast<int64_t>(o.sound.size());
                else streamed.emplace_back(pos, o.syllable);
            }
        }
        bool live = streamed.size() == h["streamed"].size();
        for (size_t i = 0; live && i < streamed.size(); ++i)
            live = streamed[i].first == static_cast<int64_t>(h["streamed"][i][0].number()) &&
                   streamed[i].second == static_cast<int>(h["streamed"][i][1].number());
        std::printf("  %s: %zu syllables, whole sound %s, streamed %s\n", h["file"].string().c_str(), timing.at.size(),
                    whole ? "as Standard" : "DIFFERENT", live ? "as Standard" : "DIFFERENT");
        CHECK(whole && live);
    }
}
