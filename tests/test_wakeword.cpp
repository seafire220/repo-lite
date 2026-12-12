// The wake word (core/src/lite/core/wakeword.*): Standard's rules for its words, checked against its own
// (tools/record_standard/record_wakeword.py, fixtures/wakeword.json): the words cleaned (typed names, and every town's
// name in the list), the words listened for, what was said after them, the words as the page shows them, the
// similarity it compares names with, its sensitivities and how long it listens. Its reasons for not listening. And,
// with the board's speech model, a name heard in the test recordings (fixtures/speech/wake-*.wav), with and without a
// request after it, and not in other speech, nor the name without a greeting.
#include <cmath>
#include <cstring>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/audio.hpp"
#include "lite/core/crypto.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/voice.hpp"
#include "lite/core/wakeword.hpp"
#include "lite/core/weather.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

const Value& recording() {
    static Value value = [] {
        std::string text;
        host::read_text(check::fixture("wakeword.json"), text);
        Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

std::vector<std::string> strings(const Value& list) {
    std::vector<std::string> out;
    for (const Value& v : list.items()) out.push_back(v.string());
    return out;
}

std::string shown(const std::vector<std::string>& words) {
    std::string out = "[";
    for (const auto& w : words) out += (out.size() > 1 ? ", " : "") + json::quote(w);
    return out + "]";
}

bool model(std::vector<uint8_t>& out) {
    if (host::read_file(LITE_SPEECH_MODEL, out)) return true;
    if (std::getenv("LITE_REQUIRE_SPEECH_MODEL")) {
        std::fprintf(stderr, "  the speech model is missing: run tools/fetch_speech_model.sh\n");
        CHECK(false);
    } else {
        std::printf("  skipped: no speech model (tools/fetch_speech_model.sh fetches it)\n");
    }
    return false;
}

std::vector<int16_t> recording_of(const std::string& file) {
    std::string wav, pcm, why;
    host::read_text(check::fixture("speech/" + file), wav);
    if (!wav_samples(wav, OnBoardListener::rate, pcm, why)) return {};
    std::vector<int16_t> samples(pcm.size() / 2);
    std::memcpy(samples.data(), pcm.data(), samples.size() * 2);
    return samples;
}

// A recording as the listener hears it while nobody talks with the character: cut into utterances (speech-like
// sound, ended by 0.6 s of quiet or at 8 s), each listened to by the wake word.
std::vector<wakeword::Spotter::Heard> listen(wakeword::Spotter& spotter, std::vector<int16_t> samples) {
    samples.resize(samples.size() + OnBoardListener::rate, 0);
    Detector presence(0.6, 8.0);
    std::vector<wakeword::Spotter::Heard> out;
    for (size_t at = 0; at + 320 <= samples.size(); at += 320)
        if (const auto u = presence.feed(std::span<const int16_t>(samples).subspan(at, 320))) out.push_back(spotter.listen(*u));
    return out;
}

}  // namespace

TEST(wakeword_words_as_standards_are) {
    const Value& r = recording();
    REQUIRE(r.is_object());
    // Cleaned: typed names with accents, marks, ligatures, letter-like symbols and other scripts.
    int alike = 0, typed = 0;
    for (const auto& [text, cleaned] : r["clean"]["typed"].members()) {
        ++typed;
        const bool ok = wakeword::clean(text) == cleaned.string();
        alike += ok;
        if (!ok) std::printf("  clean(%s): %s, Standard: %s\n", text.c_str(), wakeword::clean(text).c_str(), cleaned.string().c_str());
    }
    CHECK(alike == typed);
    // Every town's name in the list, as one checksum.
    std::string gz;
    REQUIRE(host::read_text(check::shared("core/companion/data/places.tsv.gz"), gz));
    weather::Places places(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(gz.data()), gz.size()));
    std::string joined;
    size_t towns = 0;
    places.each([&](const std::string& name, const std::string&) { joined += (towns++ ? "\n" : "") + wakeword::clean(name); });
    CHECK(static_cast<double>(towns) == r["clean"]["towns"]["count"].number());
    CHECK(crypto::hex(crypto::sha256(joined)) == r["clean"]["towns"]["sha256"].string());
    // The words listened for.
    int phrases = 0;
    for (const Value& row : r["phrases"].items()) {
        const auto got = wakeword::phrases(row[0].string(), row[1].string());
        const bool ok = got == strings(row[2]);
        phrases += ok;
        if (!ok) std::printf("  phrases(%s, %s): %s\n", json::quote(row[0].string()).c_str(), json::quote(row[1].string()).c_str(), shown(got).c_str());
    }
    CHECK(static_cast<size_t>(phrases) == r["phrases"].size());
    // What was said after them.
    int after = 0;
    for (const Value& row : r["after_wake"].items()) {
        const std::string got = wakeword::after_wake(row[0].string(), strings(row[1]));
        const bool ok = got == row[2].string();
        after += ok;
        if (!ok)
            std::printf("  after_wake(%s, %s): %s, Standard: %s\n", json::quote(row[0].string()).c_str(),
                        shown(strings(row[1])).c_str(), json::quote(got).c_str(), json::quote(row[2].string()).c_str());
    }
    CHECK(static_cast<size_t>(after) == r["after_wake"].size());
    // The words as the page shows them.
    for (const auto& [w, t] : r["title"].members()) CHECK(wakeword::title(w) == t.string());
    // The similarity of two names (difflib's), to a hair (a 32-bit build keeps more bits while it divides).
    int near = 0;
    for (const Value& row : r["ratio"].items()) {
        const double got = wakeword::similarity(row[0].string(), row[1].string());
        const bool ok = std::abs(got - row[2].number()) < 1e-12;
        near += ok;
        if (!ok) std::printf("  ratio(%s, %s): %.17g, Standard: %.17g\n", row[0].string().c_str(), row[1].string().c_str(), got, row[2].number());
    }
    CHECK(static_cast<size_t>(near) == r["ratio"].size());
    // Its sensitivities, each its own; and how long it listens.
    CHECK(strings(r["sensitivity"]) == (std::vector<std::string>{"high", "low", "normal"}));
    CHECK(wakeword::threshold("low") > wakeword::threshold("normal") && wakeword::threshold("normal") > wakeword::threshold("high"));
    CHECK(wakeword::threshold("nonsense") == wakeword::threshold("normal"));
    CHECK(wakeword::kWindow == r["windows"]["WAKE_WINDOW"].number());
    CHECK(wakeword::kFollowUp == r["windows"]["FOLLOW_UP_WINDOW"].number());
    std::printf("  %d typed names and %zu towns cleaned, %d words, %d transcripts, %d similarities as Standard's\n", alike,
                towns, phrases, after, near);
}

TEST(wakeword_says_why_it_cannot_listen) {
    // Standard's reasons, in its words.
    wakeword::Spotter none(nullptr, {"HEY MIKA"});
    CHECK(!none.ready() && none.error() == "the wake-word model is not on this device");
    wakeword::Spotter nothing({"", "  "}, [](std::span<const int16_t>) { return wakeword::Spotter::Heard{}; });
    CHECK(!nothing.ready() && nothing.error() == "there are no words to listen for");
    wakeword::Spotter stand_in({"hey  Mika!"}, [](std::span<const int16_t>) { return wakeword::Spotter::Heard{}; });
    CHECK(stand_in.ready() && stand_in.words() == std::vector<std::string>{"HEY MIKA"});
    std::vector<uint8_t> bytes;
    if (!model(bytes)) return;
    OnBoardListener listener;
    std::string why;
    REQUIRE(listener.open(std::move(bytes), why));
    wakeword::Spotter empty(&listener, {});
    CHECK(empty.error() == "there are no words to listen for");
    wakeword::Spotter marks(&listener, {"'", "''"});
    CHECK(marks.error() == "these words cannot be listened for");
    wakeword::Spotter fine(&listener, wakeword::phrases("Lucy"));
    CHECK(fine.ready() && fine.error().empty());
}

TEST(wakeword_hears_its_name_in_recordings) {
    std::vector<uint8_t> bytes;
    if (!model(bytes)) return;
    OnBoardListener listener;
    std::string why;
    REQUIRE(listener.open(std::move(bytes), why));
    std::string text;
    REQUIRE(host::read_text(check::fixture("speech/speech.json"), text));
    Value list;
    REQUIRE(json::parse(text, list));
    wakeword::Spotter lucy(&listener, wakeword::phrases("Lucy Rose"));
    for (const Value& item : list["wake"].items()) {
        const std::string said = item["said"].string();
        const auto heard = listen(lucy, recording_of(item["file"].string()));
        REQUIRE(heard.size() == 1);   // one utterance each
        const auto& h = heard[0];
        std::printf("  %-40s heard %-28s score %6.2f, the words at %.2f-%.2f s of %.2f s\n", said.c_str(),
                    json::quote(h.heard).c_str(), h.score, h.from, h.to, h.length);
        const bool greeted = said.rfind("I told", 0) != 0;
        // Its name with a greeting wakes it at the usual setting; the name alone does not, even at the most.
        CHECK(h.woken == greeted);
        if (!greeted) {
            wakeword::Spotter keen(&listener, wakeword::phrases("Lucy"), "high");
            CHECK(!listen(keen, recording_of(item["file"].string()))[0].woken);
        }
        // A request after the words, in the same breath, is heard with them.
        CHECK(h.more == (said.find("what time") != std::string::npos));
    }
    // Other speech does not wake it, even at the most; nor another name.
    wakeword::Spotter keen(&listener, wakeword::phrases("Lucy"), "high");
    for (const Value& item : list["recordings"].items()) {
        const auto heard = listen(keen, recording_of(item["file"].string()));
        for (const auto& h : heard) CHECK(!h.woken);
    }
    wakeword::Spotter oliver(&listener, wakeword::phrases("Oliver"));
    for (const Value& item : list["wake"].items())
        for (const auto& h : listen(oliver, recording_of(item["file"].string()))) CHECK(!h.woken);
}
