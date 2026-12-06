#include "lite/physics.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace lite {

namespace {

// One classical Runge-Kutta step of N variables; a step that would not give finite numbers is not taken (as
// Inox2D's).
template <int N, class F>
void runge_kutta(float (&vars)[N], F derivative, float h) {
    float cur[N], k1[N], k2[N], k3[N], k4[N], tmp[N];
    std::copy(vars, vars + N, cur);
    derivative(cur, k1);
    for (int i = 0; i < N; ++i) tmp[i] = cur[i] + h * k1[i] / 2.0f;
    derivative(tmp, k2);
    for (int i = 0; i < N; ++i) tmp[i] = cur[i] + h * k2[i] / 2.0f;
    derivative(tmp, k3);
    for (int i = 0; i < N; ++i) tmp[i] = cur[i] + h * k3[i];
    derivative(tmp, k4);
    float out[N];
    for (int i = 0; i < N; ++i) {
        out[i] = cur[i] + h * (k1[i] + 2.0f * k2[i] + 2.0f * k3[i] + k4[i]) / 6.0f;
        if (!std::isfinite(out[i])) return;   // vars stay as they were
    }
    std::copy(out, out + N, vars);
}

}  // namespace

Physics::Physics(const Puppet& puppet) : puppet_(puppet), states_(puppet.pendulums.size()) {}

void Physics::reset() { std::fill(states_.begin(), states_.end(), State{}); }

void Physics::step(const Pose& pose, std::span<Vec2> values, float dt) {
    if (!(dt > 0.0f)) return;
    for (size_t i = 0; i < states_.size(); ++i) {
        const Pendulum& p = puppet_.pendulums[i];
        State& s = states_[i];
        Vec2 anchor;
        if (p.local_only) {
            const Vec3& t = pose.translation(p.node);
            anchor = {t.x, t.y};
        } else {
            anchor = pose.matrix(p.node).origin();
        }
        float left = std::min(dt, max_dt);
        while (left > 0.0f) {
            float h = std::min(left, max_step);
            if (p.model == PendulumModel::Rigid) rigid(p, s, anchor, h);
            else spring(p, s, anchor, h);
            left -= max_step;
        }
        // Both numbers, as Inox2D sets them (a one-axis setting uses the first). A pendulum that never starts (a
        // spring whose bob begins on its anchor, at the canvas origin) gives no number at all, as in Inox2D; its
        // setting then counts as its minimum, as on Standard (clamp_setting()).
        values[p.param] = output(p, s, anchor, pose.matrix(p.node));
    }
}

void Physics::rigid(const Pendulum& p, State& s, Vec2 anchor, float h) const {
    Vec2 offset = s.bob - anchor;
    s.theta = std::atan2(-offset.x, offset.y);
    const float g = p.gravity * puppet_.pixels_per_meter * puppet_.gravity;
    const float r = p.length;
    const float crit = 2.0f * std::sqrt(g / r);
    float vars[2] = {s.theta, s.omega};
    runge_kutta(vars, [&](const float* v, float* d) {
        d[0] = v[1];
        d[1] = -(g / r) * std::sin(v[0]) - v[1] * p.angle_damping * crit;
    }, h);
    s.theta = vars[0];
    s.omega = vars[1];
    s.bob = anchor + Vec2{-std::sin(s.theta), std::cos(s.theta)} * r;
}

void Physics::spring(const Pendulum& p, State& s, Vec2 anchor, float h) const {
    const float g = p.gravity * puppet_.pixels_per_meter * puppet_.gravity;
    const float k_root = p.frequency * 2.0f * std::numbers::pi_v<float>;
    const float k = k_root * k_root;
    const float rest = p.length - g / k;
    const float damp_angle = 2.0f * std::sqrt(g / p.length), damp_length = 2.0f * k_root;
    float vars[4] = {s.bob.x, s.bob.y, s.velocity.x, s.velocity.y};
    runge_kutta(vars, [&](const float* v, float* d) {
        Vec2 off = Vec2{v[0], v[1]} - anchor;
        Vec2 norm = off.normalized();
        float dist = std::fabs(off.length());
        Vec2 force = Vec2{0.0f, g} - norm * ((dist - rest) * k);
        Vec2 vel{v[2], v[3]};
        Vec2 rot{vel.x * norm.y + vel.y * norm.x, vel.y * norm.y - vel.x * norm.x};
        Vec2 dd_rot{-(rot.x * p.angle_damping * damp_angle), -(rot.y * p.length_damping * damp_length)};
        // As Inox2D has it: the second terms use the velocity, not the damping.
        Vec2 damping{dd_rot.x * norm.y - rot.y * norm.x, dd_rot.y * norm.y + rot.x * norm.x};
        d[0] = v[2];
        d[1] = v[3];
        d[2] = force.x + damping.x;
        d[3] = force.y + damping.y;
    }, h);
    s.bob = {vars[0], vars[1]};
    s.velocity = {vars[2], vars[3]};
}

Vec2 Physics::output(const Pendulum& p, const State& s, Vec2 anchor, const Mat4& node) const {
    Vec2 local = p.local_only ? s.bob : node.inverse().apply(s.bob);
    Vec2 angle = local.normalized();
    float length = (s.bob - anchor).length() / p.length;
    Vec2 value;
    switch (p.map) {
        case PendulumMap::XY:
        case PendulumMap::YX: {
            Vec2 v = angle * length - Vec2{0.0f, 1.0f};
            v.y = -v.y;
            value = p.map == PendulumMap::XY ? v : Vec2{v.y, v.x};
            break;
        }
        case PendulumMap::AngleLength:
        case PendulumMap::LengthAngle: {
            float a = std::atan2(-angle.x, angle.y) / std::numbers::pi_v<float>;
            value = p.map == PendulumMap::AngleLength ? Vec2{a, length} : Vec2{length, a};
            break;
        }
    }
    return {value.x * p.output_scale.x, value.y * p.output_scale.y};
}

}  // namespace lite
