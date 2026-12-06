// Listening on the board itself (core/src/lite/core/onboard.*, BabyTalk's speech-to-text): the four test
// recordings (fixtures/speech/) heard with the model Lite uses (8-bit, fine-tuned for real rooms), as the board
// hears them. The model is fetched by tools/fetch_speech_model.sh (9.8 MB, not kept in the repository); without
// it these tests are skipped, unless
// LITE_REQUIRE_SPEECH_MODEL is set (the Stage check sets it).
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/voice.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

namespace {

std::vector<std::string> words_of(std::string text) {
    std::vector<std::string> out;
    for (char& c : text) c = static_cast<char>(std::isalnum(static_cast<unsigned char>(c)) || c == '\'' ? std::tolower(c) : ' ');
    std::istringstream in(text);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

// Word error rate: the fewest words to change, add or take away, over the words said.
double word_errors(const std::string& said, const std::string& heard) {
    auto a = words_of(said), b = words_of(heard);
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = above;
        }
    }
    return a.empty() ? 0.0 : static_cast<double>(row[b.size()]) / static_cast<double>(a.size());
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

std::vector<int16_t> recording(const std::string& file) {
    std::string wav, pcm, why;
    host::read_text(check::fixture("speech/" + file), wav);
    if (!wav_samples(wav, OnBoardListener::rate, pcm, why)) return {};
    std::vector<int16_t> samples(pcm.size() / 2);
    std::memcpy(samples.data(), pcm.data(), samples.size() * 2);
    return samples;
}

}  // namespace

TEST(onboard_hears_the_test_sentences) {
    std::vector<uint8_t> model;
    if (!model_bytes(model)) return;
    OnBoardListener listener;
    std::string why;
    REQUIRE(listener.open(model.data(), model.size(), why));
    std::string text;
    REQUIRE(host::read_text(check::fixture("speech/speech.json"), text));
    json::Value list;
    REQUIRE(json::parse(text, list));
    double total = 0;
    std::string everything;
    for (const auto& item : list["recordings"].items()) {
        auto samples = recording(item["file"].string());
        REQUIRE(!samples.empty());
        std::string heard;
        OnBoardListener::Timing t;
        CHECK(listener.transcribe(samples, heard, why, &t));
        double errors = word_errors(item["said"].string(), heard);
        total += errors;
        everything += heard + " ";
        std::printf("  \"%s\" heard as \"%s\" (%.0f%% of words wrong, %.0f ms here)\n", item["said"].string().c_str(),
                    heard.c_str(), 100 * errors, t.features_ms + t.model_ms + t.decode_ms);
        CHECK(!heard.empty());
    }
    double mean = total / static_cast<double>(list["recordings"].size());
    std::printf("  mean: %.0f%% of words wrong (basic, as BabyTalk's author measures it)\n", 100 * mean);
    CHECK(mean < 0.4);
    for (const char* word : {"weather", "seven", "thirty", "dragon", "bread", "evening"})
        CHECK(everything.find(word) != std::string::npos);
}

TEST(onboard_refuses_what_it_cannot_hear) {
    OnBoardListener listener;
    std::string why, words;
    std::vector<int16_t> second(16000, 0);
    CHECK(!listener.transcribe(second, words, why));          // no model yet
    CHECK(why.find("model") != std::string::npos);
    const char junk[] = "not a model at all, not a model at all, not a model at all, not a model at all";
    CHECK(!listener.open(junk, sizeof junk, why));
    CHECK(!listener.is_open());
    std::vector<uint8_t> model;
    if (!model_bytes(model)) return;
    CHECK(!listener.open(model.data(), model.size() / 2, why));   // cut short, as a half-written file on the card
    CHECK(!listener.is_open());
    // Declared after the listener, `model` would be freed before it, and closing a model reads its bytes (on a
    // 32-bit computer, which hands such a large block straight back to the system, that crashed): so the listener
    // keeps them.
    REQUIRE(listener.open(std::move(model), why));
    std::vector<int16_t> blip(100, 0);
    CHECK(!listener.transcribe(blip, words, why));             // too short
    std::vector<int16_t> hours(static_cast<size_t>(OnBoardListener::rate * (OnBoardListener::longest + 1)), 0);
    CHECK(!listener.transcribe(hours, words, why));            // too long
    CHECK(listener.transcribe(second, words, why));            // a second of silence hears nothing much
    CHECK(words.size() < 20);
}
