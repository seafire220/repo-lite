// The renderer: draws the puppet's parts and composites, back to front, into a strip of screen rows at a time,
// so a frame can be drawn through a small buffer in the chip's fast memory and copied out to the screen strip by
// strip.
//
// Triangles are filled the way a graphics card fills them (corners snapped to 1/16 pixel, a pixel drawn when its
// middle is inside, edges shared by two triangles drawn exactly once), pictures sampled bilinearly with their
// edges clamped and blended premultiplied, with Standard's blend modes, tints, masks (a stencil, as Standard's
// renderer uses) and composites (drawn onto a layer of their own first): what Standard's renderer does with
// OpenGL.
#pragma once

#include <array>
#include <climits>
#include <cstdint>
#include <vector>

#include "lite/puppet.hpp"

namespace lite {

// What the screen shows: `scale` pixels per puppet unit, with the puppet's point `centre` in the middle.
struct Camera {
    float scale = 1.0f;
    Vec2 centre;

    // Standard's framing: the box, as large as fits with `margin` of the screen to spare, in the middle.
    static Camera fit(const std::array<float, 4>& box, int width, int height, float margin = 0.94f);
    Vec2 to_screen(Vec2 p, int width, int height) const {
        return {(p.x - centre.x) * scale + 0.5f * static_cast<float>(width),
                (p.y - centre.y) * scale + 0.5f * static_cast<float>(height)};
    }
};

// 32-bit pixels: bytes R, G, B, A in memory order (as uint32: R | G << 8 | B << 16 | A << 24), premultiplied.
struct Surface {
    uint32_t* pixels = nullptr;
    int width = 0, height = 0;
    int stride = 0;  // pixels from one row to the next
};

inline uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255) { return r | g << 8 | b << 16 | a << 24; }

enum class Filter : uint8_t { Bilinear, Nearest };

// Working memory for one strip's masks and composites (a byte and a pixel per strip pixel at most). Each core
// drawing strips at the same time needs its own.
struct Scratch {
    std::vector<uint8_t> mask;
    std::vector<uint32_t> layer;
};

class Renderer {
public:
    explicit Renderer(const Puppet& puppet) : puppet_(puppet) {}

    // Place every part's triangles on a screen of the given size for this frame, in this frame's order.
    void prepare(const Pose& pose, const Camera& camera, int width, int height);
    // Draw screen rows [y0, y0 + strip.height) into strip (its row 0 is screen row y0), over what it holds.
    void draw(Surface& strip, int y0, Filter filter, Scratch& scratch) const;
    void draw(Surface& strip, int y0, Filter filter = Filter::Bilinear) const { draw(strip, y0, filter, scratch_); }

    // The screen rows anything is drawn on this frame, [top, bottom): a strip outside them needs no drawing.
    int top() const { return top_; }
    int bottom() const { return bottom_; }
    size_t triangles() const { return drawn_triangles_; }

private:
    struct Tri {
        int32_t a[3], b[3];   // edge functions E = a x + b y + c, with x and y in 1/16 pixel
        int64_t c[3];
        bool own[3];          // whether the edge draws pixels exactly on it
        int row0, row1;       // pixel rows it may cover, inclusive
        int col0, col1;       // pixel columns it may cover, inclusive (within the screen)
        float s, dsdx, dsdy;  // texel column at a pixel's middle: s + dsdx x + dsdy y (x, y in pixels)
        float t, dtdx, dtdy;  // texel row, likewise
        uint16_t texture;
    };
    // A part's triangles in tris_, and the pixels they may cover.
    struct Range {
        uint32_t first = 0, count = 0;
        int row0 = INT_MAX, row1 = -1, col0 = INT_MAX, col1 = -1;
        bool empty() const { return count == 0 || row1 < row0; }
    };
    // How a part or composite is put down this frame.
    struct Paint {
        uint16_t opacity = 256;      // 0 to 256
        Blend blend = Blend::Normal;
        bool plain = true;           // no tint and no screen tint
        uint16_t tint[3] = {256, 256, 256};
        uint8_t screen[3] = {0, 0, 0};
        bool fast() const { return plain && blend == Blend::Normal; }
    };
    struct Box {
        int row0, row1, col0, col1;   // inclusive
    };

    const Puppet& puppet_;
    std::vector<Tri> tris_;
    std::vector<Range> ranges_;              // per part
    std::vector<Paint> part_paint_, composite_paint_;
    std::vector<DrawItem> order_;
    std::vector<std::vector<int>> composite_order_;
    std::vector<Vec2> screen_;
    mutable Scratch scratch_;
    int width_ = 0, height_ = 0, top_ = 0, bottom_ = 0;
    size_t drawn_triangles_ = 0;

    template <Encoding E, Filter F, bool Fast>
    void fill(const Tri& tri, const Paint& paint, Surface& out, int y0, const uint8_t* mask) const;
    template <Encoding E, Filter F>
    void fill_mask(const Tri& tri, uint8_t threshold, uint8_t value, uint8_t* mask, int stride, int y0, const Box& clip) const;
    void draw_part(int part, Surface& out, int y0, Filter filter, const uint8_t* mask) const;
    const uint8_t* make_mask(const Masks& masks, const Box& box, const Surface& strip, int y0, Filter filter, Scratch& scratch) const;
    bool visible(int part) const { return part_paint_[part].opacity > 0 && !ranges_[part].empty(); }
};

// Fill a surface with one opaque colour.
void clear(Surface& surface, uint32_t colour);

}  // namespace lite
