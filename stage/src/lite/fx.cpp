#include "lite/fx.hpp"

#include <algorithm>
#include <cmath>

namespace lite {

namespace {

constexpr size_t kMaxParticles = 72;
constexpr float kTau = 6.2831855f;   // Rust's std::f32::consts::TAU

float clamp01(float v) { return std::min(std::max(v, 0.0f), 1.0f); }

// GLSL's smoothstep and mix, as Standard's shader uses them (the edges may come in either order).
float smoothstep(float e0, float e1, float x) {
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
float mix(float a, float b, float t) { return a * (1.0f - t) + b * t; }

// Standard's heart: a signed distance, below zero inside.
float sd_heart(float px, float py) {
    px = std::fabs(px);
    py = -py + 0.52f;
    if (py + px > 1.0f) {
        const float dx = px - 0.25f, dy = py - 0.75f;
        return std::sqrt(dx * dx + dy * dy) - 0.35355339f;
    }
    const float d1x = px, d1y = py - 1.0f;
    const float m = 0.5f * std::max(px + py, 0.0f);
    const float d2x = px - m, d2y = py - m;
    const float d = std::sqrt(std::min(d1x * d1x + d1y * d1y, d2x * d2x + d2y * d2y));
    const float s = px - py;
    return d * (s > 0 ? 1.0f : s < 0 ? -1.0f : 0.0f);
}

// What one of Standard's shapes gives a point of its square (lx, ly from -1 to 1, turned by rot): the colour and
// how much of it.
struct Shade {
    float r, g, b, a;
};

Shade shade(int kind, float lx, float ly, float rot, float param, const std::array<float, 4>& color) {
    const float c = std::cos(rot), s = std::sin(rot);
    const float px = c * lx - s * ly, py = s * lx + c * ly;
    const float cr = color[0], cg = color[1], cb = color[2], ca = color[3];
    switch (kind) {
        case 0: {   // a ripple: a ring spreading, with a soft wash inside
            const float r = std::sqrt(px * px + py * py);
            const float thickness = mix(0.16f, 0.06f, param);
            const float ring = 1.0f - smoothstep(thickness * 0.45f, thickness, std::fabs(r - 0.84f));
            const float wash = smoothstep(0.86f, 0.0f, r) * 0.14f * (1.0f - param);
            return {cr, cg, cb, clamp01((ring + wash) * ca)};
        }
        case 1: {   // a heart, with a rosy halo
            const float d = sd_heart(px * 1.18f, py * 1.18f);
            const float fill = 1.0f - smoothstep(-0.04f, 0.05f, d);
            const float halo = (1.0f - smoothstep(0.0f, 0.35f, std::max(d, 0.0f))) * 0.32f;
            const float k = fill * 0.25f;
            return {mix(cr, 1.0f, k), mix(cg, 0.92f, k), mix(cb, 0.96f, k), clamp01((fill + halo) * ca)};
        }
        case 2: {   // a four-pointed sparkle
            const float qx = std::fabs(px), qy = std::fabs(py);
            const float star = std::pow(qx, 0.58f) + std::pow(qy, 0.58f);
            const float core = 1.0f - smoothstep(0.55f, 0.82f, star);
            const float glow = (1.0f - smoothstep(0.0f, 0.95f, std::sqrt(px * px + py * py))) * 0.4f;
            const float k = core * 0.65f;
            return {mix(cr, 1.0f, k), mix(cg, 1.0f, k), mix(cb, 1.0f, k), clamp01((core + glow) * ca)};
        }
        default: {   // the glow under a finger
            const float r = std::sqrt(px * px + py * py);
            return {cr, cg, cb, std::pow(std::max(0.0f, 1.0f - r), 2.2f) * ca};
        }
    }
}

// Blend as Standard's renderer does (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) over a screen pixel.
inline void blend(uint32_t& dst, float r, float g, float b, float a) {
    if (a <= 0.0f) return;
    const float inv = 1.0f - a;
    const auto ch = [&](float s, uint32_t d) {
        return static_cast<uint32_t>(std::lround(std::min(255.0f, s * 255.0f * a + static_cast<float>(d) * inv)));
    };
    dst = ch(r, dst & 0xFF) | ch(g, dst >> 8 & 0xFF) << 8 | ch(b, dst >> 16 & 0xFF) << 16 | (dst & 0xFF000000u);
}

// The pixels whose centres lie in [from, from + size), as the GPU covers a quad.
std::pair<int, int> covered(float from, float size, int lo, int hi) {
    const int first = std::max(lo, static_cast<int>(std::ceil(from - 0.5f)));
    const int last = std::min(hi - 1, static_cast<int>(std::ceil(from + size - 0.5f)) - 1);
    return {first, last};
}

// One of Standard's quads (x, y, w, h in screen pixels) drawn with a shape into a strip.
void quad(Surface& strip, int y0, int width, float x, float y, float w, float h, int kind, float rot, float param,
          const std::array<float, 4>& color) {
    if (w <= 0 || h <= 0) return;
    const auto [cx0, cx1] = covered(x, w, 0, width);
    const auto [cy0, cy1] = covered(y, h, y0, y0 + strip.height);
    for (int sy = cy0; sy <= cy1; ++sy) {
        uint32_t* row = strip.pixels + static_cast<size_t>(sy - y0) * static_cast<size_t>(strip.stride);
        const float ly = (static_cast<float>(sy) + 0.5f - y) / h * 2.0f - 1.0f;
        for (int sx = cx0; sx <= cx1; ++sx) {
            const float lx = (static_cast<float>(sx) + 0.5f - x) / w * 2.0f - 1.0f;
            const Shade s = shade(kind, lx, ly, rot, param, color);
            blend(row[sx], s.r, s.g, s.b, s.a);
        }
    }
}

}  // namespace

float Particle::progress() const { return clamp01(age / std::max(life, 1e-4f)); }

float Particle::current_radius() const {
    const float p = progress();
    switch (kind) {
        case ParticleKind::Ripple: {
            const float q = 1.0f - p, ease = 1.0f - q * q * q;
            return start_radius + (end_radius - start_radius) * ease;
        }
        case ParticleKind::Heart: {
            // Pops in, then settles a little.
            float pop;
            if (p < 0.18f) {
                const float u = p / 0.18f;
                pop = u * u * (3.0f - 2.0f * u) * 1.12f;
            } else {
                pop = 1.12f - 0.12f * ((p - 0.18f) / 0.82f);
            }
            return end_radius * pop;
        }
        case ParticleKind::Sparkle: {
            const float pop = p < 0.22f ? std::sqrt(p / 0.22f) : 1.0f - 0.55f * ((p - 0.22f) / 0.78f);
            return end_radius * pop;
        }
        case ParticleKind::Glow: return start_radius + (end_radius - start_radius) * p;
    }
    return end_radius;
}

float Particle::current_alpha() const {
    const float p = progress();
    float env = 0;
    switch (kind) {
        case ParticleKind::Ripple: env = std::pow(1.0f - p, 1.6f); break;
        case ParticleKind::Heart: {
            const float in = std::min(p / 0.12f, 1.0f), out = std::min((1.0f - p) / 0.35f, 1.0f);
            env = in * out * out;
            break;
        }
        case ParticleKind::Sparkle: env = std::min(p / 0.14f, 1.0f) * std::min((1.0f - p) / 0.45f, 1.0f); break;
        case ParticleKind::Glow: env = (1.0f - p) * (1.0f - p); break;
    }
    return color[3] * clamp01(env);
}

FxState::FxState(uint64_t seed) : rng_(std::max<uint64_t>(seed, 1)) { particles_.reserve(kMaxParticles); }

void FxState::set_enabled(bool enabled) {
    enabled_ = enabled;
    if (!enabled) {
        particles_.clear();
        finger_pos_.reset();
        finger_strength_ = 0;
    }
}

float FxState::rand() {
    rng_ ^= rng_ >> 12;
    rng_ ^= rng_ << 25;
    rng_ ^= rng_ >> 27;
    const uint64_t v = rng_ * 0x2545F4914F6CDD1Dull;
    return static_cast<float>(v >> 40) / static_cast<float>(uint64_t{1} << 24);
}

void FxState::push(const Particle& p) {
    if (!enabled_) return;
    if (particles_.size() >= kMaxParticles) particles_.erase(particles_.begin());
    particles_.push_back(p);
}

void FxState::spawn_ripple(float x, float y, std::array<float, 4> color) {
    Particle p;
    p.kind = ParticleKind::Ripple;
    p.x = x;
    p.y = y;
    p.start_radius = 0.014f;
    p.end_radius = 0.092f;
    p.life = 0.46f;
    p.color = color;
    push(p);
}

void FxState::spawn_hearts(float x, float y, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const float ox = between(-0.045f, 0.045f), oy = between(-0.02f, 0.02f);
        const std::array<float, 4> rose = i % 2 == 0 ? std::array<float, 4>{1.0f, 0.49f, 0.72f, 0.92f}
                                                     : std::array<float, 4>{1.0f, 0.65f, 0.80f, 0.88f};
        const float size = between(0.026f, 0.042f);
        const float vx = between(-0.025f, 0.025f), vy = -between(0.09f, 0.16f);
        const float life = between(0.95f, 1.35f);
        const float rotation = between(-0.22f, 0.22f), spin = between(-0.25f, 0.25f);
        const float sway_phase = between(0.0f, kTau), sway_amp = between(0.012f, 0.028f);
        Particle p;
        p.kind = ParticleKind::Heart;
        p.x = std::min(std::max(x + ox, 0.05f), 0.95f);
        p.y = std::min(std::max(y + oy, 0.05f), 0.95f);
        p.vx = vx;
        p.vy = vy;
        p.start_radius = size * 0.4f;
        p.end_radius = size;
        p.life = life;
        p.color = rose;
        p.rotation = rotation;
        p.spin = spin;
        p.sway_phase = sway_phase;
        p.sway_amp = sway_amp;
        push(p);
    }
}

void FxState::spawn_sparkles(float x, float y, size_t count, bool warm) {
    for (size_t i = 0; i < count; ++i) {
        const float angle = between(0.0f, kTau), speed = between(0.04f, 0.13f);
        std::array<float, 4> color;
        if (warm) color = i % 2 == 0 ? std::array<float, 4>{1.0f, 0.84f, 0.42f, 0.94f} : std::array<float, 4>{1.0f, 0.68f, 0.84f, 0.9f};
        else color = i % 2 == 0 ? std::array<float, 4>{0.58f, 0.76f, 1.0f, 0.92f} : std::array<float, 4>{0.75f, 0.92f, 1.0f, 0.88f};
        const float size = between(0.018f, 0.032f), life = between(0.55f, 0.85f);
        const float rotation = between(0.0f, kTau), spin = between(-2.4f, 2.4f);
        Particle p;
        p.kind = ParticleKind::Sparkle;
        p.x = std::min(std::max(x + std::cos(angle) * 0.015f, 0.02f), 0.98f);
        p.y = std::min(std::max(y + std::sin(angle) * 0.015f, 0.02f), 0.98f);
        p.vx = std::cos(angle) * speed;
        p.vy = std::sin(angle) * speed - 0.04f;
        p.start_radius = size * 0.4f;
        p.end_radius = size;
        p.life = life;
        p.color = color;
        p.rotation = rotation;
        p.spin = spin;
        push(p);
    }
}

void FxState::spawn_celebrate(float x, float y) {
    if (!enabled_) return;
    spawn_ripple(x, y, {1.0f, 0.84f, 0.45f, 0.85f});
    spawn_hearts(x, y, 4);
    spawn_sparkles(x, y, 8, true);
}

bool FxState::spawn(std::string_view kind, float x, float y) {
    if (kind == "hearts") spawn_hearts(x, y, 3);
    else if (kind == "sparkles") spawn_sparkles(x, y, 6, true);
    else if (kind == "celebrate") spawn_celebrate(x, y);
    else if (kind == "ripple") spawn_ripple(x, y, {0.72f, 0.84f, 1.0f, 0.8f});
    else return false;
    return true;
}

void FxState::set_finger(std::optional<std::pair<float, float>> pos, bool warm) {
    if (!enabled_) {
        finger_pos_.reset();
        return;
    }
    finger_pos_ = pos;
    finger_warm_ = warm;
}

void FxState::update(float dt, State state, float energy, bool ui_covering_bottom) {
    dt = std::min(std::max(dt, 0.0f), 0.1f);
    t_ += dt;
    for (auto& p : particles_) {
        p.age += dt;
        const float sway = p.sway_amp > 0 ? std::cos(t_ * 4.2f + p.sway_phase) * p.sway_amp : 0.0f;
        p.x += (p.vx + sway) * dt;
        p.y += p.vy * dt;
        // A little drag, so bursts settle.
        const float drag = std::exp(-dt * 1.8f);
        p.vx *= drag;
        if (p.kind == ParticleKind::Sparkle) p.vy *= drag;
        p.rotation += p.spin * dt;
    }
    std::erase_if(particles_, [](const Particle& p) { return !(p.age < p.life); });

    const float target_finger = finger_pos_ && enabled_ ? 1.0f : 0.0f;
    finger_strength_ += (target_finger - finger_strength_) * (1.0f - std::exp(-dt / 0.12f));
    if (finger_strength_ < 0.005f) finger_strength_ = 0;

    // The light along the bottom while it listens, thinks or talks (none while something covers the bottom).
    float target_alpha = 0;
    std::array<float, 3> target_color = edge_color_;
    if (!ui_covering_bottom) {
        switch (state) {
            case State::Idle: break;
            case State::Listening: target_alpha = 0.58f, target_color = {0.32f, 0.78f, 1.0f}; break;
            case State::Thinking: target_alpha = 0.42f, target_color = {0.58f, 0.62f, 1.0f}; break;
            case State::Speaking: target_alpha = 0.52f, target_color = {0.68f, 0.56f, 1.0f}; break;
        }
    }
    const float k = 1.0f - std::exp(-dt / 0.2f);
    edge_alpha_ += (target_alpha - edge_alpha_) * k;
    for (int i = 0; i < 3; ++i) edge_color_[i] += (target_color[i] - edge_color_[i]) * k;
    const float pulse = 0.5f + 0.5f * std::sin(t_ * 3.1f);
    const float want = std::min(std::max(0.35f + 0.65f * clamp01(energy) + 0.15f * pulse, 0.0f), 1.2f);
    edge_energy_ += (want - edge_energy_) * (1.0f - std::exp(-dt / 0.08f));
}

bool FxState::active() const { return !particles_.empty() || finger_strength_ > 0.005f || edge_alpha_ > 0.005f; }

void FxState::draw_under(Surface& strip, int y0, int width, int height) const {
    const bool shapes = std::any_of(particles_.begin(), particles_.end(), [](const Particle& p) { return p.kind != ParticleKind::Ripple; });
    if (!shapes && finger_strength_ <= 0.005f && edge_alpha_ <= 0.005f) return;
    const float sw = static_cast<float>(std::max(width, 1)), sh = static_cast<float>(std::max(height, 1)), side = std::min(sw, sh);

    // The light along the bottom: its rows and columns apart (Standard's formula is their product), worked out once.
    if (edge_alpha_ > 0.005f) {
        const float h = std::max(sh * 0.08f * (0.75f + 0.35f * edge_energy_), 24.0f), top = sh - h;
        const float alpha = edge_alpha_ * std::min(0.65f + 0.35f * edge_energy_, 1.0f);
        const auto [cy0, cy1] = covered(top, h, y0, y0 + strip.height);
        if (cy0 <= cy1) {
            std::vector<float> horiz(static_cast<size_t>(width)), across(static_cast<size_t>(width));
            for (int sx = 0; sx < width; ++sx) {
                const float lx = (static_cast<float>(sx) + 0.5f) / sw * 2.0f - 1.0f;
                horiz[static_cast<size_t>(sx)] = smoothstep(1.0f, 0.12f, std::fabs(lx));
                across[static_cast<size_t>(sx)] = smoothstep(0.75f, 0.05f, std::fabs(lx));
            }
            for (int sy = cy0; sy <= cy1; ++sy) {
                uint32_t* row = strip.pixels + static_cast<size_t>(sy - y0) * static_cast<size_t>(strip.stride);
                const float ly = (static_cast<float>(sy) + 0.5f - top) / h * 2.0f - 1.0f;
                const float vert = std::pow(clamp01((ly + 1.0f) * 0.5f), 2.6f), down = smoothstep(0.84f, 1.0f, ly);
                for (int sx = 0; sx < width; ++sx) {
                    const float bar = down * across[static_cast<size_t>(sx)];
                    const float a = clamp01((horiz[static_cast<size_t>(sx)] * vert * 0.42f + bar * 0.72f) * alpha);
                    const float k = bar * 0.45f;
                    blend(row[sx], mix(edge_color_[0], 0.92f, k), mix(edge_color_[1], 0.97f, k), mix(edge_color_[2], 1.0f, k), a);
                }
            }
        }
    }
    // The glow under a finger on the character.
    if (finger_pos_ && finger_strength_ > 0.005f) {
        const float rad = side * 0.085f;
        const std::array<float, 4> c = finger_warm_ ? std::array<float, 4>{1.0f, 0.56f, 0.78f, 0.32f * finger_strength_}
                                                    : std::array<float, 4>{0.52f, 0.72f, 1.0f, 0.32f * finger_strength_};
        quad(strip, y0, width, finger_pos_->first * sw - rad, finger_pos_->second * sh - rad, rad * 2, rad * 2, 3, 0, 0, c);
    }
    for (const auto& p : particles_) {
        if (p.kind == ParticleKind::Ripple) continue;
        const float alpha = p.current_alpha();
        if (alpha <= 0.004f) continue;
        const float rad = p.current_radius() * side;
        std::array<float, 4> c = p.color;
        c[3] = alpha;
        quad(strip, y0, width, p.x * sw - rad, p.y * sh - rad, rad * 2, rad * 2, static_cast<int>(p.kind), p.rotation, p.progress(), c);
    }
}

void FxState::draw_over(Surface& strip, int y0, int width, int height) const {
    const float sw = static_cast<float>(std::max(width, 1)), sh = static_cast<float>(std::max(height, 1)), side = std::min(sw, sh);
    for (const auto& p : particles_) {
        if (p.kind != ParticleKind::Ripple) continue;
        const float alpha = p.current_alpha();
        if (alpha <= 0.004f) continue;
        const float rad = p.current_radius() * side;
        std::array<float, 4> c = p.color;
        c[3] = alpha;
        quad(strip, y0, width, p.x * sw - rad, p.y * sh - rad, rad * 2, rad * 2, 0, p.rotation, p.progress(), c);
    }
}

}  // namespace lite
