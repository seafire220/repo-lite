#include "lite/director/live.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace lite {

namespace {

// Controls that only go one way from rest: 0 to 1 (Standard's ONE_SIDED).
bool one_sided(int key) {
    const std::string_view name = kKeyNames[key];
    return name == "mouth_open" || name == "blink" || name == "eye_smile" || name == "cheek";
}

}  // namespace

void Live::set(const std::vector<std::pair<int, float>>& values) {
    if (values.empty()) {
        stop();
        return;
    }
    for (const auto& [key, raw] : values) {
        if (key < 0 || key >= kKeys) continue;
        const float value = one_sided(key) ? std::clamp(raw, 0.0f, 1.5f) : std::clamp(raw, -1.5f, 1.5f);
        if (!target_[key] || weight_ == 0.0f) shown_[key] = value;
        target_[key] = value;
    }
    since_ = 0.0f;
    on_ = true;
}

void Live::apply(float dt, Controls& pose) {
    if (!is_on()) return;
    since_ += dt;
    if (on_ && since_ > kPatience) on_ = false;
    weight_ = on_ ? std::min(weight_ + dt / kFadeIn, 1.0f) : std::max(weight_ - dt / kFadeOut, 0.0f);
    if (weight_ == 0.0f) {
        target_.fill(std::nullopt);
        return;
    }
    const float follow = 1.0f - std::exp(-dt / kFollow);
    const float w = weight_ * weight_ * (3.0f - 2.0f * weight_);
    for (int key = 0; key < kKeys; ++key) {
        if (!target_[key]) continue;
        shown_[key] += (*target_[key] - shown_[key]) * follow;
        float& slot = control_slot(pose, key);
        slot += (shown_[key] - slot) * w;
    }
}

}  // namespace lite
