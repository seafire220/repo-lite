// The renderer: draws the puppet's parts, back to front, into a strip of screen rows at a time, so a frame can be
// drawn through a small buffer in the chip's fast memory and copied out to the screen strip by strip.
//
// Triangles are filled the way a graphics card fills them (corners snapped to 1/16 pixel, a pixel drawn when its
// middle is inside, edges shared by two triangles drawn exactly once), pictures sampled bilinearly with their
// edges clamped and blended premultiplied: what Standard's renderer does with OpenGL.
#pragma once

#include <array>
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

class Renderer {
public:
    explicit Renderer(const Puppet& puppet) : puppet_(puppet) {}

    // Place the visible parts' triangles on a screen of the given size for this frame.
    void prepare(const Pose& pose, const Camera& camera, int width, int height);
    // Draw screen rows [y0, y0 + strip.height) into strip (its row 0 is screen row y0), over what it holds.
    void draw(Surface& strip, int y0, Filter filter = Filter::Bilinear) const;

    // The screen rows anything is drawn on this frame, [top, bottom): a strip outside them needs no drawing.
    int top() const { return top_; }
    int bottom() const { return bottom_; }
    size_t triangles() const { return tris_.size(); }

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
        uint16_t opacity;     // 0 to 256
    };

    const Puppet& puppet_;
    std::vector<Tri> tris_;
    std::vector<Vec2> screen_;
    int width_ = 0, height_ = 0, top_ = 0, bottom_ = 0;

    template <Encoding E, Filter F>
    void fill(const Tri& tri, Surface& strip, int y0) const;
};

// Fill a surface with one opaque colour.
void clear(Surface& surface, uint32_t colour);

}  // namespace lite
