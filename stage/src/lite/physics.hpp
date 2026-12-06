// The hair physics: the puppet's pendulums, swinging from the joints they hang on, each setting its own setting
// (the hair's sway) every frame. The same model, steps and output as Standard's renderer (Inox2D's simple
// physics), so hair moves alike on both: docs/02-puppet-format.md, "The hair physics".
#pragma once

#include <span>
#include <vector>

#include "lite/puppet.hpp"

namespace lite {

class Physics {
public:
    explicit Physics(const Puppet& puppet);

    // Advance dt seconds with the anchors where `pose` puts them (its nodes worked out at `values`), and write
    // each pendulum's output into its setting in `values` (both numbers; a one-axis setting uses the first).
    // dt of zero or less does nothing.
    void step(const Pose& pose, std::span<Vec2> values, float dt);
    // Every pendulum back to its start (bob at the canvas origin, still).
    void reset();

    static constexpr float max_step = 0.01f;   // seconds per Runge-Kutta step, at most
    static constexpr float max_dt = 10.0f;      // seconds a frame may advance, at most

private:
    struct State {
        Vec2 bob;
        float theta = 0, omega = 0;   // rigid
        Vec2 velocity;                // spring
    };
    const Puppet& puppet_;
    std::vector<State> states_;

    void rigid(const Pendulum& p, State& s, Vec2 anchor, float h) const;
    void spring(const Pendulum& p, State& s, Vec2 anchor, float h) const;
    Vec2 output(const Pendulum& p, const State& s, Vec2 anchor, const Mat4& node) const;
};

}  // namespace lite
