// A sentence's performance: the mouth's shape for each syllable, and movements started on given syllables
// (Standard's stage/src/speech.rs, ported line for line).
//
// As a sentence's sound starts, the core sends {"perform": {"syllables": "eaoeo", "events": [[0, "nod", 0.7]]}};
// then, as each syllable is heard, {"syllable": k}. Without them the mouth simply follows the loudness.
#pragma once

#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "lite/director/behaviour.hpp"

namespace lite {

struct Performance {
    std::string syllables;   // a, e, i, o or u per syllable
    std::vector<std::tuple<size_t, std::string, float>> events;   // (syllable, movement, strength)
};

class Speech {
public:
    void start(Performance perf);
    void stop();
    // Syllable k is being heard: its shape, and the movements due by now (name, strength).
    std::vector<std::pair<std::string, float>> syllable(size_t k);
    // Shape the mouth of this frame's controls.
    void apply(float dt, bool speaking, Controls& c);

private:
    std::optional<Performance> perf_;
    size_t fired_ = 0;
    std::optional<char> current_;
    float since_mark_ = 0, open_ = 1, form_ = 0;
    float vowels_[5] = {0, 0, 0, 0, 0};   // a, i, u, e, o
};

}  // namespace lite
