#include "lite/director/behaviour.hpp"

#include <numbers>

namespace lite {

namespace {

constexpr float BLINK_CLOSE = 0.07f;
constexpr float BLINK_HOLD = 0.04f;
constexpr float BLINK_OPEN = 0.11f;
// Gaps between blinks follow a log-normal spread, as people's do.
constexpr float BLINK_MEDIAN_GAP = 3.4f;
constexpr float BLINK_SPREAD = 0.45f;
constexpr float BLINK_MIN_GAP = 1.2f;
constexpr float BLINK_MAX_GAP = 9.0f;
// Chance of a blink straight after a large gaze shift.
constexpr float BLINK_WITH_GAZE = 0.35f;
constexpr float BREATH_PERIOD = 3.6f;
constexpr float MOUTH_RISE = 0.035f;
constexpr float MOUTH_FALL = 0.07f;
// Below this the mouth snaps shut, so it never hangs slightly open.
constexpr float MOUTH_SHUT = 0.02f;
constexpr float SETTLE = 0.35f;
// Springs: the eyes jump, the head follows, posture drifts.
constexpr float GAZE_TIME = 0.045f;
constexpr float HEAD_TIME = 0.22f;
constexpr float HEAD_MAX_SPEED = 2.5f;
constexpr float POSTURE_TIME = 1.4f;
constexpr float BROW_TIME = 0.12f;
constexpr float NOD_TIME = 0.09f;
constexpr float SMILE_TIME = 0.6f;
constexpr float ARM_TIME = 0.45f;
// Beats: a loudness rise this far above the recent level is a stressed syllable.
constexpr float BEAT_RISE = 0.18f;
constexpr float BEAT_MIN_GAP = 0.28f;
constexpr float BEAT_NOD = 0.09f;
constexpr float BEAT_HOLD = 0.16f;
constexpr float BROW_HOLD = 0.3f;
constexpr float LOUDNESS_MEMORY = 0.25f;
constexpr float ARM_ACCENT = 0.15f;
constexpr float ARM_ACCENT_FADE = 0.5f;
constexpr float ARM_LIMIT = 0.25f;
constexpr float TAU = 2.0f * std::numbers::pi_v<float>;

}  // namespace

std::optional<State> parse_state(std::string_view s) {
    if (s == "idle") return State::Idle;
    if (s == "listening") return State::Listening;
    if (s == "thinking") return State::Thinking;
    if (s == "speaking") return State::Speaking;
    return std::nullopt;
}

const char* state_name(State s) {
    switch (s) {
        case State::Idle: return "idle";
        case State::Listening: return "listening";
        case State::Thinking: return "thinking";
        case State::Speaking: return "speaking";
    }
    return "idle";
}

Behaviour::Behaviour(uint64_t seed) : rng_(seed > 1 ? seed : 1) {
    gaze_[0] = gaze_[1] = Spring(0, GAZE_TIME);
    for (auto& p : posture_) p = Spring(0, POSTURE_TIME);
    for (auto& h : head_) h = Spring(0, HEAD_TIME).with_max_speed(HEAD_MAX_SPEED);
    nod_ = Spring(0, NOD_TIME);
    brows_ = Spring(0, BROW_TIME);
    smile_ = Spring(0, SMILE_TIME);
    arms_[0] = arms_[1] = Spring(0, ARM_TIME);
    lean_ = Spring(0, 0.8f);
    next_blink_ = random_gap();
}

void Behaviour::set_state(State state) {
    state_ = state;
    if (state != State::Speaking) mouth_target_ = 0.0f;
    // A new state is a natural moment to look somewhere new.
    next_gaze_ = fmin_(next_gaze_, t_ + 0.15f);
}

void Behaviour::set_mouth(float level) { mouth_target_ = clampf(level, 0.0f, 1.0f); }

void Behaviour::blink_now() {
    if (!blink_started_) blink_started_ = t_;
}

void Behaviour::set_style(float energy, float beats) {
    style_energy_ = clampf(energy, 0.0f, 2.0f);
    style_beats_ = clampf(beats, 0.0f, 2.0f);
}

void Behaviour::set_look(float x, float y) {
    look_target_[0] = clampf(x, -1.0f, 1.0f);
    look_target_[1] = clampf(y, -1.0f, 1.0f);
}

float Behaviour::next_random() {
    // xorshift64*, deterministic for a given seed
    rng_ ^= rng_ >> 12;
    rng_ ^= rng_ << 25;
    rng_ ^= rng_ >> 27;
    uint64_t v = rng_ * 0x2545F4914F6CDD1Dull;
    return static_cast<float>(v >> 40) / static_cast<float>(1ull << 24);
}

float Behaviour::between(float lo, float hi) { return lo + next_random() * (hi - lo); }

float Behaviour::normal() {
    float u = fmax_(next_random(), 1e-6f);
    float v = next_random();
    return std::sqrt(-2.0f * std::log(u)) * std::cos(TAU * v);
}

float Behaviour::random_gap() {
    // Drowsy eyes blink more often.
    float often = 1.0f - 0.5f * drowsy_;
    return clampf(BLINK_MEDIAN_GAP * often * std::exp(BLINK_SPREAD * normal()), BLINK_MIN_GAP * often, BLINK_MAX_GAP);
}

float Behaviour::blink_value() {
    if (!blink_started_ && idle_motion_ && t_ >= next_blink_) blink_started_ = t_;
    if (!blink_started_) return 0.0f;
    float start = *blink_started_;
    // Sleepy eyes blink slowly, and stay shut a while.
    float slow = 1.0f + drowsy_;
    float close = BLINK_CLOSE * slow, hold = BLINK_HOLD * (1.0f + 6.0f * drowsy_), open = BLINK_OPEN * slow;
    float e = t_ - start;
    if (e < close) return e / close;
    if (e < close + hold) return 1.0f;
    if (e < close + hold + open) return 1.0f - (e - close - hold) / open;
    blink_started_.reset();
    next_blink_ = t_ + random_gap();
    return 0.0f;
}

void Behaviour::shift_gaze() {
    float x, y, wait;
    switch (state_) {
        case State::Idle:
            x = between(-0.45f, 0.45f);
            y = between(-0.15f, 0.25f);
            wait = between(1.2f, 4.0f);
            break;
        case State::Listening:
            x = between(-0.12f, 0.12f);
            y = between(-0.03f, 0.13f);
            wait = between(1.5f, 4.5f);
            break;
        case State::Thinking: {
            float side = next_random() < 0.5f ? -1.0f : 1.0f;
            x = side * between(0.35f, 0.6f);
            y = between(0.25f, 0.5f);
            wait = between(1.0f, 2.5f);
            break;
        }
        case State::Speaking:
        default:
            if (next_random() < 0.7f) {
                x = between(-0.1f, 0.1f);
                y = between(-0.05f, 0.08f);
                wait = between(0.8f, 2.5f);
            } else {
                x = between(-0.4f, 0.4f);
                y = between(-0.1f, 0.2f);
                wait = between(0.4f, 1.0f);
            }
            break;
    }
    float jump = std::hypot(x - gaze_target_[0], y - gaze_target_[1]);
    gaze_target_[0] = x;
    gaze_target_[1] = y;
    next_gaze_ = t_ + wait;
    // The eyes often blink as they move a long way.
    if (jump > 0.3f && next_random() < BLINK_WITH_GAZE) blink_now();
}

void Behaviour::shift_posture() {
    float a = between(-0.12f, 0.12f);
    float b = between(-0.06f, 0.06f);
    float c = between(-0.06f, 0.06f);
    posture_target_[0] = a;
    posture_target_[1] = b;
    posture_target_[2] = c;
    next_posture_ = t_ + between(2.5f, 6.0f);
}

void Behaviour::listen_for_beats(float dt) {
    float level = mouth_target_;
    bool speaking = idle_motion_ && state_ == State::Speaking;
    if (speaking && level - loudness_ > BEAT_RISE && t_ - last_beat_ > BEAT_MIN_GAP) {
        float strength = clampf(level, 0.3f, 1.0f) * style_beats_;
        last_beat_ = t_;
        nod_depth_ = BEAT_NOD * strength;
        nod_until_ = t_ + BEAT_HOLD;
        if (strength > 0.55f) {
            brow_lift_ = 0.5f * strength;
            brow_until_ = t_ + BROW_HOLD;
        }
        arm_accent_[next_arm_] = ARM_ACCENT * strength;
        next_arm_ = 1 - next_arm_;
    }
    loudness_ += (level - loudness_) * (1.0f - std::exp(-dt / LOUDNESS_MEMORY));
}

Controls Behaviour::update(float dt) {
    dt = clampf(dt, 0.0f, 0.25f);
    t_ += dt;
    float t = t_;

    // State-dependent targets.
    float energy, tilt, state_look[2], state_brows, state_smile;
    switch (state_) {
        case State::Idle: energy = 1.0f, tilt = 0.0f, state_look[0] = 0.0f, state_look[1] = 0.0f, state_brows = 0.0f, state_smile = 0.05f; break;
        case State::Listening: energy = 0.55f, tilt = 0.14f, state_look[0] = 0.0f, state_look[1] = 0.05f, state_brows = 0.15f, state_smile = 0.12f; break;
        case State::Thinking: energy = 0.8f, tilt = -0.08f, state_look[0] = 0.28f, state_look[1] = -0.22f, state_brows = -0.1f, state_smile = 0.0f; break;
        case State::Speaking:
        default: energy = 1.25f, tilt = 0.0f, state_look[0] = 0.0f, state_look[1] = 0.0f, state_brows = 0.0f, state_smile = 0.08f; break;
    }
    energy *= style_energy_ * (1.0f - 0.85f * drowsy_);
    if (!idle_motion_) {
        energy = 0.0f;
        energy_ = 0.0f;
    }
    float k = 1.0f - std::exp(-dt / SETTLE);
    energy_ += (energy - energy_) * k;
    tilt_ += (tilt - tilt_) * k;
    float lx = clampf(look_target_[0] + state_look[0], -1.0f, 1.0f);
    float ly = clampf(look_target_[1] + state_look[1], -1.0f, 1.0f);
    look_[0] += (lx - look_[0]) * k;
    look_[1] += (ly - look_[1]) * k;

    // Mouth follows loudness quickly on the way up, more slowly on the way down.
    float tau = mouth_target_ > mouth_ ? MOUTH_RISE : MOUTH_FALL;
    mouth_ += (mouth_target_ - mouth_) * (1.0f - std::exp(-dt / tau));
    if (mouth_target_ == 0.0f && mouth_ < MOUTH_SHUT) mouth_ = 0.0f;

    if (idle_motion_) {
        // Eyes too heavy to wander.
        if (t >= next_gaze_ && drowsy_ < 0.6f) shift_gaze();
        if (t >= next_posture_) shift_posture();
    } else {
        gaze_target_[0] = gaze_target_[1] = 0.0f;
        posture_target_[0] = posture_target_[1] = posture_target_[2] = 0.0f;
    }
    listen_for_beats(dt);

    // Eyes jump; the head follows part of the way.
    float gx = gaze_[0].update(clampf(gaze_target_[0] + 0.8f * look_[0], -1.0f, 1.0f), dt);
    float gy = gaze_[1].update(clampf(gaze_target_[1] + 0.8f * look_[1] - 0.2f * drowsy_, -1.0f, 1.0f), dt);
    float posture[3];
    for (int i = 0; i < 3; ++i) posture[i] = posture_[i].update(posture_target_[i] * energy_, dt);
    float nod = nod_.update(t < nod_until_ ? -nod_depth_ : 0.0f, dt);

    float e = energy_;
    float yaw = e * (0.12f * std::sin(t * 0.55f) + 0.05f * std::sin(t * 1.31f + 1.7f)) + posture[0] + look_[0] * 0.6f +
                (gx - 0.8f * look_[0]) * 0.25f;
    float pitch = e * (0.07f * std::sin(t * 0.43f + 0.6f) + 0.03f * std::sin(t * 1.07f)) + posture[1] + look_[1] * 0.6f +
                  (gy - 0.8f * look_[1]) * 0.2f;
    float roll = e * 0.07f * std::sin(t * 0.37f + 2.1f) + posture[2] + tilt_ + 0.08f * drowsy_;
    // A drowsy head drops.
    pitch = pitch - 0.3f * drowsy_;
    float head_yaw = head_[0].update(yaw, dt);
    // Nods are quick and deliberate: on top of the smoothed head, with their own short spring.
    float head_pitch = head_[1].update(pitch, dt) + nod;
    float head_roll = head_[2].update(roll, dt);

    float brow_target = idle_motion_ && t < brow_until_ ? brow_lift_ : state_brows * fmin_(e, 1.0f);
    float brows = brows_.update(brow_target, dt);
    float smile = smile_.update(idle_motion_ ? state_smile * (1.0f - drowsy_) : 0.0f, dt);

    // Breathing slows as it gets drowsy (a phase, so the change never jumps).
    breath_phase_ += TAU * dt / (BREATH_PERIOD * (1.0f + 0.7f * drowsy_));
    float breath = idle_motion_ ? 0.5f - 0.5f * std::cos(breath_phase_) : 0.0f;
    float lean = lean_.update(idle_motion_ && state_ == State::Listening ? 0.07f : 0.0f, dt);
    float fade = std::exp(-dt / ARM_ACCENT_FADE);
    for (float& accent : arm_accent_) accent *= fade;
    float arm_left = arms_[0].update(
        clampf(e * 0.05f * std::sin(t * 0.4f + 0.3f) + 0.02f * e * breath + arm_accent_[0], -ARM_LIMIT, ARM_LIMIT), dt);
    float arm_right = arms_[1].update(
        clampf(e * 0.05f * std::sin(t * 0.37f + 2.0f) + 0.02f * e * breath + arm_accent_[1], -ARM_LIMIT, ARM_LIMIT), dt);

    // Heavy eyelids: as far closed as it is drowsy, at least; eyes that cannot rest half closed stay open until
    // it is nearly asleep, then close.
    float heavy = !idle_motion_ ? 0.0f : smooth_eyelids_ ? drowsy_ : clampf((drowsy_ - 0.85f) / 0.05f, 0.0f, 1.0f);
    float blink = fmax_(blink_value(), heavy);

    Controls c;
    c.mouth_open = mouth_;
    c.blink = blink;
    c.head_yaw = clampf(head_yaw, -1.0f, 1.0f);
    c.head_pitch = clampf(head_pitch, -1.0f, 1.0f);
    c.head_roll = clampf(head_roll, -1.0f, 1.0f);
    c.body_yaw = e * 0.10f * std::sin(t * 0.31f + 0.9f) + 0.2f * posture[0];
    c.body_pitch = e * 0.04f * std::sin(t * 0.47f + 1.3f) + lean;
    c.body_roll = e * 0.05f * std::sin(t * 0.29f);
    c.breath = breath;
    c.gaze_x = gx;
    c.gaze_y = gy;
    c.brows = clampf(brows, -1.0f, 1.0f);
    c.smile = clampf(smile, -1.0f, 1.0f);
    c.arm_left = arm_left;
    c.arm_right = arm_right;
    c.shoulders = idle_motion_ ? 0.15f * breath : 0.0f;
    return c;
}

}  // namespace lite
