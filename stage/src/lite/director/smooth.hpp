// Smoothing for character controls (Standard's stage/src/smooth.rs).
//
// `Spring` follows a moving target the way a relaxed body part does: it starts gently, does not overshoot, and
// settles in about its `time`. It is the critically damped spring often called "smooth damp" (Game Programming
// Gems 4, ch. 1.10), stable at any frame time.
#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

namespace lite {

// Rust's f32 helpers, so the port computes exactly what Standard's stage computes.
inline float fmin_(float a, float b) { return std::fmin(a, b); }
inline float fmax_(float a, float b) { return std::fmax(a, b); }
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
inline float rem_euclid(float a, float b) {
    float r = std::fmod(a, b);
    return r < 0.0f ? r + std::fabs(b) : r;
}

struct Spring {
    float value = 0, velocity = 0;
    float time = 1;                                               // seconds to cover most of the way
    float max_speed = std::numeric_limits<float>::infinity();    // units per second

    Spring() = default;
    Spring(float v, float t) : value(v), time(fmax_(t, 1e-4f)) {}
    Spring with_max_speed(float s) const {
        Spring out = *this;
        out.max_speed = s;
        return out;
    }

    // Move towards target by dt seconds and return the new value.
    float update(float target, float dt) {
        if (dt <= 0.0f) return value;
        float omega = 2.0f / time;
        float x = omega * dt;
        float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
        float max_change = max_speed * time;
        float change = clampf(value - target, -max_change, max_change);
        float goal = value - change;
        float temp = (velocity + omega * change) * dt;
        velocity = (velocity - omega * temp) * decay;
        float out = goal + (change + temp) * decay;
        // Never pass the target.
        if ((target - value > 0.0f) == (out > target)) {
            out = target;
            velocity = 0.0f;
        }
        value = out;
        return out;
    }
};

}  // namespace lite
