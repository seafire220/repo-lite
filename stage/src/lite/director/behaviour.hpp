// Behaviour: breathing, blinking, gaze, head and body movement, beats with speech, and mouth smoothing
// (Standard's stage/src/behaviour.rs, ported line for line; its design is the main project's docs/24-motion.md).
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "lite/director/smooth.hpp"

namespace lite {

// What the character is doing in the conversation.
enum class State : uint8_t { Idle, Listening, Thinking, Speaking };
std::optional<State> parse_state(std::string_view s);
const char* state_name(State s);

// One frame of character controls, in fixed ranges any character's mapping turns into its own settings.
struct Controls {
    float mouth_open = 0;   // 0 closed to 1 open
    float blink = 0;        // 0 open to 1 closed
    float head_yaw = 0, head_pitch = 0, head_roll = 0;   // -1 to 1
    float body_yaw = 0, body_pitch = 0, body_roll = 0;
    float breath = 0;       // 0 to 1
    float gaze_x = 0, gaze_y = 0;
    float brows = 0;        // -1 lowered to 1 raised
    float smile = 0;        // -1 downturned to 1 smiling
    float arm_left = 0, arm_right = 0, arm_left_b = 0, arm_right_b = 0;
    float shoulders = 0;
    float eye_smile = 0, cheek = 0;   // 0 to 1
    float brow_form = 0;    // -1 angry to 1 worried
    float vowel_a = 0, vowel_i = 0, vowel_u = 0, vowel_e = 0, vowel_o = 0;
    float head_turn = 0;    // -1 to 1: a wide turn (3D avatars); folded into head_yaw elsewhere
};

class Behaviour {
public:
    explicit Behaviour(uint64_t seed);

    State state() const { return state_; }
    void set_state(State state);
    void set_mouth(float level);
    void blink_now();
    void set_idle_motion(bool on) { idle_motion_ = on; }
    void set_style(float energy, float beats);
    void set_drowsy(float drowsy) { drowsy_ = clampf(drowsy, 0.0f, 1.0f); }
    void set_smooth_eyelids(bool smooth) { smooth_eyelids_ = smooth; }
    void set_look(float x, float y);

    // Advance by dt seconds and return the controls for this frame.
    Controls update(float dt);

private:
    float t_ = 0;
    uint64_t rng_;
    State state_ = State::Idle;
    float mouth_target_ = 0, mouth_ = 0;
    float next_blink_ = 0;
    std::optional<float> blink_started_;
    float look_target_[2] = {0, 0}, look_[2] = {0, 0};
    float tilt_ = 0, energy_ = 1;
    bool idle_motion_ = true;
    Spring gaze_[2];
    float gaze_target_[2] = {0, 0};
    float next_gaze_ = 1;
    Spring posture_[3];
    float posture_target_[3] = {0, 0, 0};
    float next_posture_ = 2;
    Spring head_[3];
    Spring nod_;
    float nod_until_ = 0, nod_depth_ = 0;
    Spring brows_;
    float brow_lift_ = 0, brow_until_ = 0;
    Spring smile_;
    Spring arms_[2];
    float arm_accent_[2] = {0, 0};
    int next_arm_ = 0;
    float loudness_ = 0, last_beat_ = -1;
    float style_energy_ = 1, style_beats_ = 1;
    float drowsy_ = 0;
    bool smooth_eyelids_ = true;
    float breath_phase_ = 0;
    Spring lean_;

    float next_random();
    float between(float lo, float hi);
    float normal();
    float random_gap();
    float blink_value();
    void shift_gaze();
    void shift_posture();
    void listen_for_beats(float dt);
};

}  // namespace lite
