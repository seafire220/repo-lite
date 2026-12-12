// Saying the character's name starts listening, as the button does (the main project's core/companion/wakeword.py,
// and its device.py's wake word; decision L-012). By default it listens for "hey", "hi" and "hello" before the
// character's first name; the owner can choose other words instead, and how readily it hears them. It listens only
// while the character is idle and the microphone is on, and nothing it hears is kept or sent anywhere.
//
// Standard listens with a keyword spotter that takes words as text (sherpa-onnx's, a 3.3-million-parameter model).
// Lite listens with the speech model the board has already (BabyTalk's Citrinet-256, onboard.*): each utterance of
// the room's sound is run through it once and scored against the words' spellings by BabyTalk's phrase scorer, so
// any name works without training and no second model is needed. Standard's rules for the words (clean, phrases,
// after_wake) are ported exactly, and checked against its own (tools/record_standard/record_wakeword.py).
#pragma once

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/onboard.hpp"

namespace lite::core::wakeword {

// After the words, how long it listens for the request; after the reply, how long it listens for more without them
// again (Standard's WAKE_WINDOW and FOLLOW_UP_WINDOW).
constexpr double kWindow = 8.0;
constexpr double kFollowUp = 10.0;

// Upper-case letters, apostrophes and single spaces, accents taken off (Standard's clean).
std::string clean(std::string_view text);
// The words to listen for: the owner's own, or a greeting and the character's first name (Standard's phrases).
std::vector<std::string> phrases(std::string_view name, std::string_view phrase = "");
// What was said after the wake words, in a transcript of the whole utterance ("Hey Mika, what time is it?" gives
// "what time is it?"); "" if only the wake words were said (Standard's after_wake).
std::string after_wake(std::string_view transcript, const std::vector<std::string>& words);
// The words as the page shows them ("HEY MIKA" is "Hey Mika": Python's str.title, quirks and all).
std::string title(std::string_view words);
// Python's difflib.SequenceMatcher(None, a, b).ratio(), which after_wake uses.
double similarity(std::string_view a, std::string_view b);

// How readily it hears them: the score (BabyTalk's: 0 when the words are the model's best reading of the sound, less
// when they are less like it) from which it wakes, for "low", "normal" or "high" (Lite's own, measured with
// tools/wake_check.py on Standard's test phrases; docs/decisions.md, L-012).
float threshold(std::string_view sensitivity);
// More said after the words, in the same utterance, than this many seconds: the request came with them (on Standard's
// test phrases, at most 0.26 s follows the words said alone, and at least 0.54 s begins a question after them).
constexpr double kMoreAfter = 0.4;

// Listens for some words in utterances of the room's sound.
class Spotter {
public:
    struct Heard {
        bool woken = false;
        bool more = false;       // more was said after the words (the request, in one breath)
        float score = -1e30f;
        double from = 0, to = 0, length = 0;   // where the words were heard, and the utterance's length, in seconds
        std::string heard;       // the model's own reading of the utterance (for the tests and the measuring tool)
        float ms = 0;            // how long listening to it took
    };
    // The board's model (null: none loaded), the words, how readily. ready() is false, with error(), when it cannot
    // listen: Standard's reasons, in its words.
    Spotter(OnBoardListener* model, std::vector<std::string> words, std::string_view sensitivity = "normal");
    // A stand-in that scores utterances with `score` (its score and where it heard them; woken and more are worked
    // out as the real one's): for the tests that need no model.
    using Score = std::function<Heard(std::span<const int16_t> utterance)>;
    Spotter(std::vector<std::string> words, Score score, std::string_view sensitivity = "normal");
    bool ready() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    const std::vector<std::string>& words() const { return words_; }
    float threshold() const { return threshold_; }

    // Whether an utterance (16-bit mono at 16 kHz) holds the words.
    Heard listen(std::span<const int16_t> utterance);

private:
    OnBoardListener* model_ = nullptr;
    Score stand_in_;
    std::vector<std::string> words_;
    float threshold_;
    std::unique_ptr<OnBoardListener::Phrase> phrase_;
    std::string error_;
};

}  // namespace lite::core::wakeword
