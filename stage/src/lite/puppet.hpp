// Lite's puppet: the .lpup file Character Studio makes (shared/docs/40-lite-puppet-format.md), loaded and checked,
// and worked out at given settings exactly as Standard's renderer (Inox2D) works out the same character.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/math.hpp"

namespace lite {

// One setting (a "parameter"): its range, default and key positions (shares of the range, increasing).
struct Param {
    std::string name;
    float min = 0, max = 1, def = 0;
    std::vector<float> keys;
};

// Where a value lies among a setting's keys: t of the way from key i to key i + 1.
struct Segment {
    int i = 0;
    float t = 0;
};
Segment segment(const Param& param, float value);
// A setting's value kept within its range; a value that is not a number counts as the minimum (as on Standard).
float clamp_setting(float value, float lo, float hi);
// A value bound to a setting, blended between its values at the keys either side.
float blend(const Param& param, std::span<const float> values, float value);

enum class MoveKind : uint8_t { TX, TY, TZ, RX, RY, RZ, SX, SY };
struct Move {
    int param = 0;
    MoveKind kind = MoveKind::TX;
    std::vector<float> values;
};

struct Node {
    std::string name;
    int parent = -1;
    Vec3 trans, rot;
    Vec2 scale{1, 1};
    std::vector<Move> moves;
};

struct Deform {
    int param = 0;
    float scale = 0;
    std::vector<const int16_t*> keys;  // per key: (dx, dy) per point, or nullptr when it moves nothing
};

struct Fade {
    int param = 0;
    std::vector<float> values;
};

struct Part {
    std::string name;
    int node = 0, texture = 0;
    float opacity = 1;
    uint32_t points = 0, triangles = 0;
    const float* xy = nullptr;         // points, in the node's units
    const float* uv = nullptr;         // texture positions, 0 to 1 across the part's picture
    const uint16_t* indices = nullptr; // three point numbers per triangle
    std::vector<Deform> deforms;
    std::vector<Fade> fades;
};

enum class Encoding : uint8_t { P8, RGB565A8, RGBA8 };

// A part's picture, premultiplied (no colour above its opacity).
struct Texture {
    int width = 0, height = 0;
    Encoding encoding = Encoding::RGBA8;
    const uint8_t* texels = nullptr;   // p8: indices; rgb565a8: 16-bit colours; rgba8: 4 bytes a texel
    const uint8_t* alpha = nullptr;    // rgb565a8: one byte of opacity a texel
    const uint8_t* palette = nullptr;  // p8: R, G, B, A per entry
    int colours = 0;
};

enum class PendulumModel : uint8_t { Rigid, Spring };
enum class PendulumMap : uint8_t { AngleLength, LengthAngle, XY, YX };

struct Pendulum {
    int node = 0, param = 0;
    PendulumModel model = PendulumModel::Rigid;
    PendulumMap map = PendulumMap::AngleLength;
    float gravity = 1, length = 100, frequency = 1, angle_damping = 0.5f, length_damping = 0.5f;
    Vec2 output_scale{1, 1};
    bool local_only = false;
};

// The limits a puppet must keep within (a file is refused past them).
struct Limits {
    static constexpr size_t max_bytes = 64u << 20;
    static constexpr int max_params = 512;
    static constexpr int max_nodes = 4096;
    static constexpr int max_parts = 1024;
    static constexpr int max_texture_side = 8192;
    static constexpr size_t max_points = 1u << 20;
};

class Puppet {
public:
    // Load a puppet file. The puppet keeps the bytes (copied to 16-byte-aligned memory). On a bad file returns
    // nullptr and says why in error.
    static std::unique_ptr<Puppet> load(std::span<const uint8_t> file, std::string& error);

    std::string name;
    std::array<float, 4> bounds{};        // x0, y0, x1, y1 of the rest pose, in the puppet's units
    float pixels_per_meter = 1000, gravity = 9.8f;
    std::vector<Param> params;
    std::vector<Node> nodes;               // parents before children
    std::vector<Part> parts;
    std::vector<int> order;                // the parts, back to front
    std::vector<Pendulum> pendulums;
    std::vector<Texture> textures;
    size_t total_points = 0;

    int param_index(std::string_view param_name) const;  // -1 when there is none
    std::vector<float> defaults() const;

private:
    struct Aligned {
        void operator()(uint8_t* p) const;
    };
    std::unique_ptr<uint8_t, Aligned> bytes_;
    size_t size_ = 0;
};

// The puppet worked out at given settings: every node's transform, every part's points on the canvas and its
// opacity.
class Pose {
public:
    explicit Pose(const Puppet& puppet);

    // Nodes only (for the physics, which swings from them).
    void update_nodes(std::span<const float> values);
    // Nodes, then every part.
    void update(std::span<const float> values);

    const Mat4& matrix(int node) const { return matrices_[node]; }
    const Vec3& translation(int node) const { return translations_[node]; }  // its own, after its moves
    std::span<const Vec2> points(int part) const {
        return {points_.data() + first_[part], puppet_.parts[part].points};
    }
    float opacity(int part) const { return opacity_[part]; }
    const Puppet& puppet() const { return puppet_; }

private:
    const Puppet& puppet_;
    std::vector<Mat4> matrices_;
    std::vector<Vec3> translations_;
    std::vector<Vec2> points_;
    std::vector<uint32_t> first_;
    std::vector<float> opacity_;
};

}  // namespace lite
