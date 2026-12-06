// Lite's puppet: the .lpup file Character Studio Lite makes (docs/02-puppet-format.md), loaded and checked, and
// worked out at given settings exactly as Standard's renderer (Inox2D) works out the same character: settings of
// one axis or two, joints, deforms, opacities, the drawing order (which settings can change), masks, blend
// modes, tints and composites.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/math.hpp"

namespace lite {

// One axis of a setting: its range, default and key positions (shares of the range, increasing from 0 to 1).
struct Axis {
    float min = 0, max = 0, def = 0;
    std::vector<float> keys{0.0f};
};

// One setting (a "parameter"). Its value is a pair (x, y); a one-axis setting's y has one key and moves nothing.
struct Param {
    std::string name;
    float min = 0, max = 1, def = 0;   // the x axis
    std::vector<float> keys;
    bool two_axes = false;
    Axis y;

    Vec2 defaults() const { return {def, y.def}; }
};

// Where a value lies among one axis's keys, as Inox2D finds it: between keys i0 and i1, at `t` (the value's place
// in the range, kept between the two keys' places `beg` and `end`).
struct Cell {
    int i0 = 0, i1 = 0;
    float t = 0, beg = 0, end = 0;
};
Cell axis_cell(const std::vector<float>& keys, float min, float max, float value);
// A setting's value kept within its range; a value that is not a number counts as the minimum (as on Standard).
float clamp_setting(float value, float lo, float hi);

// The keys a value blends between, and how much of each (up to four: x keys by y keys), for a setting's value.
struct Weights {
    int count = 0;
    int key[4] = {0, 0, 0, 0};    // into a binding's list of values (x keys by y keys, x first)
    float weight[4] = {0, 0, 0, 0};
};
Weights weights(const Param& param, Vec2 value, bool nearest);
// A value bound to a setting (one per key), at the setting's value; Inox2D's rule, linear or nearest.
float bound(const Param& param, std::span<const float> values, Vec2 value, bool nearest);

enum class MoveKind : uint8_t { TX, TY, RX, RY, RZ, SX, SY, Z };
struct Move {
    int param = 0;
    MoveKind kind = MoveKind::TX;
    std::vector<float> values;
    bool nearest = false;
};

struct Node {
    std::string name;
    int parent = -1;
    Vec3 trans, rot;
    Vec2 scale{1, 1};
    float z = 0;            // its own place in the drawing order (larger is further back), parents' added
    bool lock = false;      // placed from the root, not its parent
    std::vector<Move> moves;
};

struct Deform {
    int param = 0;
    float scale = 0;
    std::vector<const int16_t*> keys;  // per key: (dx, dy) per point, or nullptr when it moves nothing
    bool nearest = false;
};

struct Fade {
    int param = 0;
    std::vector<float> values;
    bool nearest = false;
};

// How a part or composite is laid over what is already drawn (Standard's blend modes).
enum class Blend : uint8_t { Normal, Multiply, ColorDodge, LinearDodge, Screen, ClipToLower, SliceFromLower };

// A part drawn only where other parts are ("mask") or are not ("dodge"): where their pictures are more opaque
// than the threshold.
struct MaskSource {
    int part = 0;
    bool dodge = false;
};
struct Masks {
    float threshold = 0.5f;
    std::vector<MaskSource> by;
    // Whether any is a plain mask: then the area starts closed and masks open it; else it starts open.
    bool any_mask() const;
};

// How a part or composite looks beyond its picture.
struct Look {
    float opacity = 1;
    std::vector<Fade> fades;
    Blend blend = Blend::Normal;
    Vec3 tint{1, 1, 1}, screen{0, 0, 0};
    Masks masks;
    bool plain() const { return tint.x == 1 && tint.y == 1 && tint.z == 1 && screen.x == 0 && screen.y == 0 && screen.z == 0; }
};

struct Part {
    std::string name;
    int node = 0, texture = 0;
    uint32_t points = 0, triangles = 0;
    const float* xy = nullptr;         // points, in the node's units
    const float* uv = nullptr;         // texture positions, 0 to 1 across the part's picture
    const uint16_t* indices = nullptr; // three point numbers per triangle
    std::vector<Deform> deforms;
    Look look;
};

// Parts drawn together onto a layer of their own, then onto the picture as one.
struct Composite {
    std::string name;
    int node = 0;
    std::vector<int> parts;   // its own parts
    Look look;
};

// Something drawn in its turn: a part, or a composite with its parts.
struct DrawItem {
    bool composite = false;
    int index = 0;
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
    static constexpr size_t max_keys = 4096;          // per setting: x keys times y keys
    static constexpr int max_texture_side = 8192;
    static constexpr size_t max_points = 1u << 20;
};

// A value per setting: (x, y).
using Values = std::vector<Vec2>;

class Puppet {
public:
    // Load a puppet file. The puppet keeps the bytes (copied to 16-byte-aligned memory). On a bad file returns
    // nullptr and says why in error.
    static std::unique_ptr<Puppet> load(std::span<const uint8_t> file, std::string& error);

    std::string name;
    std::array<float, 4> bounds{};        // x0, y0, x1, y1 of the rest pose, in the puppet's units
    std::optional<std::array<float, 4>> face;   // the face, where Character Studio named one, for framing the head
    float pixels_per_meter = 1000, gravity = 9.8f;
    std::vector<Param> params;
    std::vector<Node> nodes;               // parents before children
    std::vector<Part> parts;
    std::vector<Composite> composites;
    std::vector<DrawItem> draw;            // what is drawn in its own turn, in the tree's order
    std::vector<Pendulum> pendulums;
    std::vector<Texture> textures;
    size_t total_points = 0;

    int param_index(std::string_view param_name) const;  // -1 when there is none
    Values defaults() const;

private:
    struct Aligned {
        void operator()(uint8_t* p) const;
    };
    std::unique_ptr<uint8_t, Aligned> bytes_;
    size_t size_ = 0;
};

// The puppet worked out at given settings: every node's transform and place in the drawing order, every part's
// points on the canvas, every part's and composite's opacity, and the drawing order.
class Pose {
public:
    explicit Pose(const Puppet& puppet);

    // Nodes only (for the physics, which swings from them).
    void update_nodes(std::span<const Vec2> values);
    // Nodes, then every part, every composite and the drawing order.
    void update(std::span<const Vec2> values);

    const Mat4& matrix(int node) const { return matrices_[node]; }
    const Vec3& translation(int node) const { return translations_[node]; }  // its own, after its moves
    float z(int node) const { return z_[node]; }                              // its place, parents' added
    std::span<const Vec2> points(int part) const {
        return {points_.data() + first_[part], puppet_.parts[part].points};
    }
    float opacity(int part) const { return opacity_[part]; }
    float composite_opacity(int composite) const { return composite_opacity_[composite]; }
    // What is drawn, back to front; and each composite's parts, back to front.
    std::span<const DrawItem> order() const { return order_; }
    std::span<const int> composite_order(int composite) const { return composite_order_[composite]; }
    const Puppet& puppet() const { return puppet_; }

private:
    const Puppet& puppet_;
    std::vector<Mat4> matrices_;
    std::vector<Vec3> translations_;
    std::vector<float> z_;
    std::vector<Vec2> points_;
    std::vector<uint32_t> first_;
    std::vector<float> opacity_, composite_opacity_;
    std::vector<Weights> linear_, nearest_;   // per setting, this frame
    std::vector<DrawItem> order_;
    std::vector<std::vector<int>> composite_order_;

    void prepare_weights(std::span<const Vec2> values);
    float value_of(int param, std::span<const float> values, bool nearest) const;
    float look_opacity(const Look& look) const;
};

}  // namespace lite
