// Effects where the screen is touched (Standard's touch edition, its stage/src/fx.rs, ported): a ripple under the
// finger, hearts and sparkles when the character is stroked or poked, a soft glow under a finger on the character,
// and a light along the bottom edge while the character listens, thinks or talks.
//
// The particles move exactly as Standard's do (the same random numbers, the same physics); each is drawn from
// Standard's shader formulas, here for each pixel of the screen's strips (no pictures), so they stay sharp and cost
// little memory. Under the pictures over the character go the light, the glow, the hearts and the sparkles; over
// them, the ripples, as Standard draws them under and over its on-screen controls.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/director/behaviour.hpp"
#include "lite/raster.hpp"

namespace lite {

enum class ParticleKind : uint8_t { Ripple = 0, Heart = 1, Sparkle = 2, Glow = 3 };

struct Particle {
    ParticleKind kind = ParticleKind::Ripple;
    float x = 0, y = 0;     // screen fractions, from the top left
    float vx = 0, vy = 0;   // screen fractions a second
    float start_radius = 0, end_radius = 0;   // fractions of the screen's shorter side
    float age = 0, life = 1;
    std::array<float, 4> color{};
    float rotation = 0, spin = 0, sway_phase = 0, sway_amp = 0;

    float progress() const;
    float current_radius() const;
    float current_alpha() const;
};

class FxState {
public:
    explicit FxState(uint64_t seed = 1);

    bool enabled() const { return enabled_; }
    void set_enabled(bool enabled);
    size_t count() const { return particles_.size(); }
    const std::vector<Particle>& particles() const { return particles_; }

    void spawn_ripple(float x, float y, std::array<float, 4> color);
    void spawn_hearts(float x, float y, size_t count);
    void spawn_sparkles(float x, float y, size_t count, bool warm);
    void spawn_celebrate(float x, float y);
    // An effect asked for by name ({"touch_fx": ...}): hearts, sparkles, celebrate or ripple.
    bool spawn(std::string_view kind, float x, float y);
    // The finger on the character, for the glow under it (warm while stroking).
    void set_finger(std::optional<std::pair<float, float>> pos, bool warm);
    // Move everything on by dt seconds; the light along the bottom follows the character's state and how loud it is
    // (hidden while something covers the bottom of the screen).
    void update(float dt, State state, float energy, bool ui_covering_bottom);
    // Anything to draw (or still fading); how strong the light along the bottom is now.
    bool active() const;
    float edge_alpha() const { return edge_alpha_; }

    void draw_under(Surface& strip, int y0, int width, int height) const;
    void draw_over(Surface& strip, int y0, int width, int height) const;

private:
    std::vector<Particle> particles_;
    bool enabled_ = true;
    uint64_t rng_;
    float t_ = 0;
    std::optional<std::pair<float, float>> finger_pos_;
    float finger_strength_ = 0;
    bool finger_warm_ = false;
    float edge_alpha_ = 0;
    std::array<float, 3> edge_color_{0.42f, 0.56f, 1.0f};
    float edge_energy_ = 0;

    float rand();
    float between(float lo, float hi) { return lo + rand() * (hi - lo); }
    void push(const Particle& p);
};

}  // namespace lite
