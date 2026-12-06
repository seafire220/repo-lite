// How a sentence is delivered: the mouth's shape for each syllable, and the movements that go with its meaning
// (the main project's core/companion/performance.py, Planner and guess_feeling, ported).
//
// Syllables come from the spelling, as Standard's do without espeak-ng (which, being GPL, Lite never uses): a
// vowel group per syllable, its mouth shape from its letters. Movements by meaning: a nod on "yes", a shake on
// "no", a tilt at a question, a wave on hello, a laugh on "haha"..., each tied to the syllable it should start on,
// one or two before its word, at most two a sentence, big ones only every few sentences.
//
// Words are found as Standard finds them (letters and digits, joined by an apostrophe or a hyphen), with one
// difference: any character beyond ASCII counts as a letter unless it is common punctuation or a space.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "lite/core/pyrandom.hpp"

namespace lite::core {

struct Word {
    std::string text;
    size_t at;   // where it starts in the sentence (bytes)
};

// The sentence's words.
std::vector<Word> find_words(std::string_view text);
// A word's syllables guessed from its letters: (mouth shape, where its mark goes in phonemes from the word's
// start), and the word's length in phonemes.
std::pair<std::vector<std::pair<char, float>>, float> syllables_from_spelling(std::string_view word);
// The feeling a sentence's words suggest ("happy", "sad", "angry", "surprised", "embarrassed", "thinking"), or
// none when nothing stands out.
std::optional<std::string> guess_feeling(std::string_view text);
// Syllables before its word to start a gesture (from when the stage says it lands, if it has).
int lead_for(const std::string& gesture, const std::map<std::string, float>* strokes);

struct Plan {
    std::string syllables;                                 // a mouth shape per syllable: a, e, i, o or u
    std::vector<std::tuple<int, std::string, float>> events;   // (syllable, gesture, strength), in order
    std::vector<float> at;                                 // each syllable's place, in phonemes
    float length = 0;                                      // the sentence's length, in phonemes
    struct Clause {
        int syllable;
        float at;
        bool end;   // after a full stop (else a comma's clause)
    };
    std::vector<Clause> clauses;
};

class Planner {
public:
    explicit Planner(uint64_t seed = 0) : rng(seed) {}

    // The performance for one sentence, or none when it has no words.
    std::optional<Plan> plan(std::string_view text, const std::set<std::string>& available,
                             const std::set<std::string>& asked = {}, bool first = false,
                             const std::map<std::string, float>* strokes = nullptr);

    PyRandom rng;
    float expressiveness = 1.0f;
    int sentences_since_big = 99;

private:
    std::vector<std::tuple<int, std::string, float>> events(std::string_view text, const std::vector<Word>& words,
                                                            const std::vector<int>& starts,
                                                            const std::set<std::string>& available,
                                                            const std::set<std::string>& asked, bool first,
                                                            const std::map<std::string, float>* strokes);
};

}  // namespace lite::core
