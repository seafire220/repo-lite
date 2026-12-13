// The board's free voice (core/src/lite/core/pico_voice.*, SVOX Pico's British English, L-014): what it says is heard
// right by the board's own listening model (fixtures/speech/'s four test sentences; the model is fetched by
// tools/fetch_speech_model.sh, and without it that part is skipped unless LITE_REQUIRE_SPEECH_MODEL is set); its
// sound reaches the conversation at 24 kHz, resampled without adding or losing what it says; it stops when asked;
// and it is the device's voice until the owner chooses a service, as Standard's own is.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <sstream>

#include "check.hpp"
#include "fakes.hpp"
#include "image.hpp"
#include "lite/core/audio.hpp"
#include "lite/core/device.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/pico_voice.hpp"
#include "lite/json.hpp"

using namespace fakes;
using lite::json::Value;

namespace {

const std::string kVoiceFolder = check::fixture("../card/voice");

// Words as tools/free_voice_check.py counts them, which measured the voices for L-014: in lower case, letters and
// apostrophes only, and "tomorrow" as the listening model writes it ("to morrow").
std::vector<std::string> words_of(std::string text) {
    std::vector<std::string> out;
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (size_t at; (at = text.find("tomorrow")) != std::string::npos;) text.replace(at, 8, "to morrow");
    for (char& c : text) c = (c >= 'a' && c <= 'z') || c == '\'' ? c : ' ';
    std::istringstream in(text);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

// Words wrong: the fewest to change, add or take away (the same tool's count).
size_t wrong_words(const std::string& said, const std::string& heard) {
    auto a = words_of(said), b = words_of(heard);
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = above;
        }
    }
    return row[b.size()];
}

bool model_bytes(std::vector<uint8_t>& out) {
    if (host::read_file(LITE_SPEECH_MODEL, out)) return true;
    if (std::getenv("LITE_REQUIRE_SPEECH_MODEL")) {
        std::fprintf(stderr, "  the speech model is missing: run tools/fetch_speech_model.sh\n");
        CHECK(false);
    } else {
        std::printf("  skipped: no speech model (tools/fetch_speech_model.sh fetches it)\n");
    }
    return false;
}

std::vector<int16_t> say(PicoEngine& pico, const std::string& text, double speed = 1.0) {
    std::vector<int16_t> out;
    std::atomic<bool> stop{false};
    std::string why;
    CHECK(pico.say(text, speed, [&](std::span<const int16_t> s) { out.insert(out.end(), s.begin(), s.end()); }, stop, why));
    CHECK(why.empty());
    return out;
}

double rms(std::span<const int16_t> s) {
    double sum = 0;
    for (int16_t v : s) sum += static_cast<double>(v) * v;
    return s.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(s.size()));
}

std::vector<std::string> test_sentences() {
    std::string text;
    Value list;
    const bool read = host::read_text(check::fixture("speech/speech.json"), text) && json::parse(text, list);
    CHECK(read);
    std::vector<std::string> out;
    for (const auto& item : list["recordings"].items()) out.push_back(item["said"].string());
    return out;
}

Value parsed(const std::string& text) {
    Value v;
    json::parse(text, v);
    return v;
}

// A network that must not be used: the board's voice is made on the board.
struct NoNet : Net {
    std::atomic<int> used{0};
    Answer send(const Request&, const Body&, const std::atomic<bool>&) override {
        ++used;
        return {0, "no network here"};
    }
};

}  // namespace

TEST(pico_voice_says_the_test_sentences_so_the_board_hears_them) {
    PicoEngine pico;
    std::string why;
    REQUIRE(pico.open(kVoiceFolder, why));
    CHECK(pico.is_open());
    std::vector<uint8_t> model;
    const bool hearing = model_bytes(model);
    OnBoardListener listener;
    if (hearing) REQUIRE(listener.open(std::move(model), why));
    size_t wrong = 0, total = 0;
    for (const std::string& said : test_sentences()) {
        const auto pcm = say(pico, said);
        const double seconds = static_cast<double>(pcm.size()) / PicoEngine::rate;
        // A sentence takes a second or a few, with sound in it.
        CHECK(seconds > 1.0 && seconds < 6.0);
        CHECK(rms(pcm) > 500);
        if (!hearing) continue;
        std::string heard;
        CHECK(listener.transcribe(pcm, heard, why));
        const size_t w = wrong_words(said, heard);
        wrong += w;
        total += words_of(said).size();
        std::printf("  \"%s\" heard as \"%s\" (%zu wrong, %.1f s)\n", said.c_str(), heard.c_str(), w, seconds);
    }
    if (!hearing) return;
    // As measured when it was chosen (tools/free_voice_check.py: 4 of 36, where Kokoro's own recordings, Standard's
    // voice, have 6): no worse than Standard's voice.
    std::printf("  %zu of %zu words heard wrong\n", wrong, total);
    CHECK(wrong <= 6);
}

TEST(pico_voice_reaches_the_conversation_at_24khz_without_the_network) {
    PicoEngine pico;
    std::string why;
    REQUIRE(pico.open(kVoiceFolder, why));
    const std::string text = "Hello there, how are you feeling this evening?";
    const auto own = say(pico, text);
    auto voice = make_pico_voice(pico);
    CHECK(voice->on_device());
    CHECK(voice->service() == "The board's own voice");
    NoNet net;
    std::vector<int16_t> heard;
    size_t pieces = 0;
    std::atomic<bool> stop{false};
    const Outcome o = stream_voice(net, *voice, text, [&](std::span<const int16_t> s) {
        heard.insert(heard.end(), s.begin(), s.end());
        ++pieces;
    }, stop);
    CHECK(o.ok && o.message.empty());
    CHECK(net.used == 0);
    // Three samples for each two, in pieces as it is made (not all at the end), as loud as Pico made it.
    CHECK(heard.size() == (own.size() * 3 + 1) / 2);
    CHECK(pieces > 3);
    CHECK(std::abs(rms(heard) - rms(own)) < 0.03 * rms(own));
    // A request is never made for it.
    Request r;
    Outcome no;
    CHECK(!voice->request(text, r, no) && !no.ok);
}

TEST(pico_upsampler_keeps_a_tone_whatever_the_pieces) {
    // A 1 kHz and a 3 kHz tone at 16 kHz come out as the same tones at 24 kHz, the same whether given in one piece or
    // in pieces of any size.
    for (const double hz : {1000.0, 3000.0}) {
        std::vector<int16_t> in(1601);
        for (size_t i = 0; i < in.size(); ++i)
            in[i] = static_cast<int16_t>(std::lround(10000 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(i) / 16000)));
        Upsampler whole;
        auto all = whole.feed(in);
        const auto rest = whole.flush();
        all.insert(all.end(), rest.begin(), rest.end());
        CHECK(all.size() == (in.size() * 3 + 1) / 2);
        CHECK(whole.flush().empty());
        double worst = 0;
        for (size_t n = 30; n + 30 < all.size(); ++n) {   // away from the ends, where the filter sees silence
            const double want = 10000 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(n) / 24000);
            worst = std::max(worst, std::abs(all[n] - want));
        }
        std::printf("  %.0f Hz: at most %.0f off in 10000\n", hz, worst);
        CHECK(worst < 150);
        Upsampler bits;
        std::vector<int16_t> pieced;
        size_t at = 0;
        for (size_t size : {size_t(1), size_t(2), size_t(7), size_t(100), size_t(333), size_t(1), size_t(5000)}) {
            const size_t n = std::min(size, in.size() - at);
            const auto out = bits.feed(std::span<const int16_t>(in).subspan(at, n));
            pieced.insert(pieced.end(), out.begin(), out.end());
            at += n;
        }
        const auto end = bits.flush();
        pieced.insert(pieced.end(), end.begin(), end.end());
        CHECK(pieced == all);
    }
    Upsampler none;
    CHECK(none.flush().empty());
}

TEST(pico_voice_stops_when_asked_and_speaks_again_after) {
    PicoEngine pico;
    std::string why;
    REQUIRE(pico.open(kVoiceFolder, why));
    const std::string text = "Tell me a story about a dragon who loves to bake bread.";
    const auto whole = say(pico, text);
    std::atomic<bool> stop{false};
    size_t got = 0;
    CHECK(pico.say(text, 1.0, [&](std::span<const int16_t> s) {
        got += s.size();
        stop = true;   // after the first piece
    }, stop, why));
    CHECK(got > 0 && got < whole.size() / 2);
    // Nothing of the stopped sentence is left over: the next is said whole, as long as before (not the same samples:
    // Pico's hiss in "s" and "t" is a little different each time).
    const auto again = say(pico, text);
    CHECK(again.size() == whole.size());
    CHECK(std::abs(rms(again) - rms(whole)) < 0.05 * rms(whole));
    // Through the conversation's path, a stop is "stopped".
    auto voice = make_pico_voice(pico);
    NoNet net;
    std::atomic<bool> stopped{true};
    const Outcome o = stream_voice(net, *voice, text, [](std::span<const int16_t>) {}, stopped);
    CHECK(!o.ok && o.message == "stopped");
}

TEST(pico_text_keeps_pico_commands_out_and_sets_the_speed) {
    CHECK(pico_text("Hello there.", 1.0) == "Hello there.");
    CHECK(pico_text("a <speed level=\"500\">b</speed> c", 1.0) == "a  speed level=\"500\" b /speed  c");
    CHECK(pico_text("one\ttwo\x01three\nfour", 1.0) == "one two three\nfour");
    CHECK(pico_text("Quick.", 1.2) == "<speed level=\"120\">Quick.</speed>");
    CHECK(pico_text("Slow.", 0.01) == "<speed level=\"20\">Slow.</speed>");
    CHECK(pico_text("Fast.", 9) == "<speed level=\"500\">Fast.</speed>");
    CHECK(pico_text("Odd.", -1) == "<speed level=\"20\">Odd.</speed>");
    // The speed is Pico's own: twice as fast is about half as long.
    PicoEngine pico;
    std::string why;
    REQUIRE(pico.open(kVoiceFolder, why));
    const std::string text = "Please set an alarm for seven thirty tomorrow morning.";
    const double normal = static_cast<double>(say(pico, text).size()), quick = static_cast<double>(say(pico, text, 2.0).size());
    std::printf("  at twice the speed: %.2f of the length\n", quick / normal);
    CHECK(quick > 0.35 * normal && quick < 0.75 * normal);
    // What the conversation's words hold of Pico's commands is not obeyed: five times as fast, the sentence would be
    // far shorter, but it is said at its own pace (and the command's words with it).
    const auto told = say(pico, "<speed level=\"500\">" + text + "</speed>");
    CHECK(static_cast<double>(told.size()) > normal);
}

TEST(pico_voice_reports_a_missing_voice) {
    PicoEngine pico;
    std::string why;
    CHECK(!pico.open(check::scratch("no-voice-here"), why));
    CHECK(!pico.is_open());
    CHECK(why.find("en-GB_ta.bin") != std::string::npos);
    std::atomic<bool> stop{false};
    CHECK(!pico.say("Hello.", 1.0, [](std::span<const int16_t>) {}, stop, why));
    // A failed start leaves it ready to load again.
    CHECK(pico.open(kVoiceFolder, why) && pico.is_open());
}

TEST(pico_voice_is_the_devices_voice_until_a_service_is_chosen) {
    const std::string folder = check::scratch("lite-pico-device");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    NoNet net;
    Lines lines;
    StageLink stage;
    stage.set_send(lines.sender());
    KeptSound sound;
    Speaker speaker(&sound, kOutputLatency, false);
    {
        FileSecrets secrets(folder + "/secrets.json");
        Device::Parts parts{folder + "/data", &secrets, &net, &speaker, &stage, nullptr};
        parts.card = check::fixture("../card");
        Device device(std::move(parts));
        // Standard's default: the voice on the device.
        CHECK(device.settings.get()["tts"]["provider"].string() == "local");
        std::string message;
        Outcome o = device.test("tts", message);
        CHECK(o.ok);
        CHECK(message.rfind("spoke 0.", 0) == 0 || message.rfind("spoke 1.", 0) == 0);
        std::printf("  Save and test: %s\n", message.c_str());
        CHECK(net.used == 0);
        // A character may have it as its own, whatever the default is.
        std::string why;
        Value merged;
        CHECK(device.settings.update(parsed("{\"tts\":{\"provider\":\"elevenlabs\",\"voice\":\"Rachel\"}}"), merged, why));
        auto voice = device.build_voice(why, "", "local");
        REQUIRE(voice);
        CHECK(voice->on_device());
        // The settings' speed.
        CHECK(device.settings.update(parsed("{\"tts\":{\"provider\":\"local\",\"speed\":2}}"), merged, why));
        voice = device.build_voice(why);
        REQUIRE(voice);
        std::atomic<bool> stop{false};
        size_t fast = 0;
        CHECK(stream_voice(net, *voice, "Testing.", [&](std::span<const int16_t> s) { fast += s.size(); }, stop).ok);
        CHECK(device.settings.update(parsed("{\"tts\":{\"speed\":1}}"), merged, why));
        voice = device.build_voice(why);
        REQUIRE(voice);
        size_t normal = 0;
        CHECK(stream_voice(net, *voice, "Testing.", [&](std::span<const int16_t> s) { normal += s.size(); }, stop).ok);
        CHECK(fast < normal);
    }
    {
        // Without its files on the card, the owner is told.
        FileSecrets secrets(folder + "/secrets2.json");
        Device device(Device::Parts{folder + "/data2", &secrets, &net, &speaker, &stage, nullptr});
        std::string message;
        const Outcome o = device.test("tts", message);
        CHECK(!o.ok);
        CHECK(o.message == "the board's own voice could not be loaded: en-GB_ta.bin is not in the card's voice folder");
        std::printf("  without it: %s\n", o.message.c_str());
    }
    std::filesystem::remove_all(folder);
}

TEST(pico_voice_speaks_a_whole_reply_with_the_mouth_in_step) {
    PicoEngine pico;
    std::string why;
    REQUIRE(pico.open(kVoiceFolder, why));
    FakeNet net;
    Lines lines;
    StageLink stage;
    stage.set_send(lines.sender());
    FakeMemory memory;
    KeptSound sound;
    Speaker speaker(&sound, kOutputLatency, false);
    OpenAICompatible llm{"https://llm.test/v1", "sk-test-not-real-0123456789", "a-model"};
    auto voice = make_pico_voice(pico);
    Conversation c(Conversation::Services{&net, &llm, voice.get(), &speaker, &stage, &memory}, "You are Aria.", 7);
    c.now = a_sunday_evening;
    net.set([](const Request& r) -> FakeNet::Canned {
        if (is_model(r)) return {200, sse("[happy] Hello there! It is a lovely day.")};
        return {500, {"not here"}};
    });
    const Reply r = c.respond("Hi Aria!");
    CHECK(r.error.empty());
    CHECK((r.spoken == std::vector<std::string>{"Hello there!", "It is a lovely day."}));
    // Only the language model went over the network; the sound came from the board.
    for (const auto& q : net.requests()) CHECK(is_model(q));
    const double heard = static_cast<double>(sound.samples.size()) / Voice::rate;
    std::printf("  %.1f seconds spoken\n", heard);
    CHECK(heard > 1.5 && heard < 6);
    // The mouth moved with it, as with any voice.
    size_t open = 0;
    for (const auto& line : lines.all()) {
        const Value v = parsed(line);
        if (v["mouth"].is_number() && v["mouth"].number() > 0.1) ++open;
    }
    CHECK(lines.has("{\"state\":\"speaking\"}"));
    CHECK(open >= 10);
}

// The board's microphone, at the speaker's 24 kHz, brought down to the listener's 16 kHz: a voice's tones kept, what
// would fold back from above 8 kHz taken away, and the same in any pieces.
TEST(audio_downsampler_keeps_speech_and_drops_what_would_fold_back) {
    auto tone = [](double hz, size_t n) {
        std::vector<int16_t> s(n);
        for (size_t i = 0; i < n; ++i) s[i] = static_cast<int16_t>(std::lround(10000 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(i) / 24000)));
        return s;
    };
    for (const double hz : {300.0, 1000.0, 3000.0, 6000.0}) {
        Downsampler d;
        const auto out = d.feed(tone(hz, 4800));
        CHECK(out.size() > 3150 && out.size() <= 3200);   // two thirds, less the filter's look-ahead
        double worst = 0;
        for (size_t n = 40; n + 40 < out.size(); ++n) {
            const double want = 10000 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(n) / 16000);
            worst = std::max(worst, std::abs(out[n] - want));
        }
        std::printf("  %.0f Hz: at most %.0f off in 10000\n", hz, worst);
        CHECK(worst < (hz < 5000 ? 150 : 600));
    }
    // 10 kHz would fold back to 6 kHz: it is all but gone.
    Downsampler fold;
    const auto gone = fold.feed(tone(10000, 4800));
    std::printf("  10 kHz: %.0f left of 7071\n", rms(std::span<const int16_t>(gone).subspan(40, gone.size() - 80)));
    CHECK(rms(std::span<const int16_t>(gone).subspan(40, gone.size() - 80)) < 300);
    // Pieces of any size give the same.
    const auto in = tone(1000, 4800);
    Downsampler whole, bits;
    const auto all = whole.feed(in);
    std::vector<int16_t> pieced;
    for (size_t at = 0, step = 1; at < in.size(); at += step, step = step * 3 % 487 + 1) {
        const auto out = bits.feed(std::span<const int16_t>(in).subspan(at, std::min(step, in.size() - at)));
        pieced.insert(pieced.end(), out.begin(), out.end());
    }
    CHECK(pieced == all);
}
