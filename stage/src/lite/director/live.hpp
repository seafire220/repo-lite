// Live movement from the core (Standard's stage/src/live.rs, ported): a person tracked by a phone's camera or a
// face-tracking app (the settings page's "Copy me"), as control values that take over the controls they name.
//
//   {"live": {"head_yaw": 0.3, "head_pitch": -0.1, "smile": 0.6}}
//   {"live": null}
//
// Each update says where the named controls should be now (the same controls and values as the motion library's
// tracks); the stage follows smoothly between updates, which come 10 to 60 times a second. Controls an update does
// not name keep the character's own movement, and its breathing goes on. The person's movement fades in over a fifth
// of a second; when updates stop for half a second (a phone that went away), or null comes, the character takes its
// controls back over a third of a second. While it is live the character starts no gestures or idle actions by
// itself (stage.cpp).
#pragma once

#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "lite/director/behaviour.hpp"
#include "lite/director/motion.hpp"

namespace lite {

class Live {
public:
    static constexpr float kFollow = 0.05f;    // seconds the shown value takes to follow an update (most of the way)
    static constexpr float kFadeIn = 0.2f;
    static constexpr float kFadeOut = 0.35f;
    static constexpr float kPatience = 0.5f;   // seconds without an update before the character takes them back

    // An update: where the named controls (indices into kKeyNames) should be now. An empty one ends live movement.
    void set(const std::vector<std::pair<int, float>>& values);
    // Hand the controls back to the character.
    void stop() { on_ = false; }
    // Whether the person's movement shows at all now.
    bool is_on() const { return on_ || weight_ > 0.0f; }
    // Put the person's movement over the character's.
    void apply(float dt, Controls& pose);

private:
    std::array<std::optional<float>, kKeys> target_{};
    std::array<float, kKeys> shown_{};
    float weight_ = 0.0f;   // 0: the character's own movement; 1: the person's
    float since_ = 0.0f;
    bool on_ = false;
};

}  // namespace lite
