#include "lite/director/speech.hpp"

#include <algorithm>
#include <cmath>

namespace lite {

namespace {

constexpr float SHAPE_HOLD = 0.6f;    // how long a syllable's shape holds without a new mark
constexpr float SHAPE_TIME = 0.06f;   // how quickly the mouth moves between shapes
constexpr float FORM_WEIGHT = 0.6f;   // how much a shape widens or rounds the mouth
constexpr char VOWELS[5] = {'a', 'i', 'u', 'e', 'o'};

// How far the mouth opens for a vowel (a share of the loudness's opening), and how wide (+) or round (-).
std::pair<float, float> shape(char vowel) {
    switch (vowel) {
        case 'a': return {1.0f, 0.0f};
        case 'e': return {0.8f, 0.3f};
        case 'i': return {0.6f, 0.55f};
        case 'o': return {0.85f, -0.35f};
        case 'u': return {0.55f, -0.6f};
        default: return {1.0f, 0.0f};
    }
}

}  // namespace

void Speech::start(Performance perf) {
    std::stable_sort(perf.events.begin(), perf.events.end(),
                     [](const auto& a, const auto& b) { return std::get<0>(a) < std::get<0>(b); });
    perf_ = std::move(perf);
    fired_ = 0;
    current_.reset();
    since_mark_ = 0.0f;
}

void Speech::stop() {
    perf_.reset();
    current_.reset();
}

std::vector<std::pair<std::string, float>> Speech::syllable(size_t k) {
    std::vector<std::pair<std::string, float>> due;
    if (!perf_) return due;
    const auto& s = perf_->syllables;
    if (k < s.size()) current_ = s[k];
    else if (!s.empty()) current_ = s.back();
    else current_.reset();
    since_mark_ = 0.0f;
    while (fired_ < perf_->events.size() && std::get<0>(perf_->events[fired_]) <= k) {
        const auto& [at, name, strength] = perf_->events[fired_];
        due.emplace_back(name, strength);
        ++fired_;
    }
    return due;
}

void Speech::apply(float dt, bool speaking, Controls& c) {
    since_mark_ += dt;
    if (!speaking || since_mark_ > SHAPE_HOLD) current_.reset();
    auto [open, form] = current_ ? shape(*current_) : std::pair<float, float>{1.0f, 0.0f};
    float k = 1.0f - std::exp(-dt / SHAPE_TIME);
    open_ += (open - open_) * k;
    form_ += (form - form_) * k;
    c.mouth_open *= open_;
    // The shape shows while the mouth is open; a closed mouth keeps the mood's smile.
    float showing = fmin_(c.mouth_open * 2.5f, 1.0f);
    c.smile = clampf(c.smile + FORM_WEIGHT * form_ * showing, -1.0f, 1.0f);
    // Characters with a parameter for each vowel: the one being said, as far as the mouth is open.
    for (int i = 0; i < 5; ++i) {
        float target = current_ && *current_ == VOWELS[i] ? 1.0f : 0.0f;
        vowels_[i] += (target - vowels_[i]) * k;
    }
    float wide = fmin_(c.mouth_open * 1.4f, 1.0f);
    c.vowel_a = vowels_[0] * wide;
    c.vowel_i = vowels_[1] * wide;
    c.vowel_u = vowels_[2] * wide;
    c.vowel_e = vowels_[3] * wide;
    c.vowel_o = vowels_[4] * wide;
}

}  // namespace lite
