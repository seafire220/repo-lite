#include "lite/raster.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lite {

Camera Camera::fit(const std::array<float, 4>& box, int width, int height, float margin) {
    float bw = box[2] - box[0], bh = box[3] - box[1];
    if (!(bw > 0.0f) || !(bh > 0.0f)) return {0.15f, {}};
    return {margin * std::min(static_cast<float>(width) / bw, static_cast<float>(height) / bh),
            {0.5f * (box[0] + box[2]), 0.5f * (box[1] + box[3])}};
}

void clear(Surface& surface, uint32_t colour) {
    for (int y = 0; y < surface.height; ++y) std::fill_n(surface.pixels + static_cast<size_t>(y) * surface.stride, surface.width, colour);
}

namespace {

constexpr int64_t kGuard = int64_t(1) << 26;   // 1/16 pixels: corners further off the screen are not drawn

int64_t floor_div(int64_t a, int64_t b) {   // b != 0
    int64_t q = a / b, r = a % b;
    return (r != 0 && ((r < 0) != (b < 0))) ? q - 1 : q;
}
int64_t ceil_div(int64_t a, int64_t b) { return -floor_div(-a, b); }

inline uint32_t widen5(uint32_t v) { return v << 3 | v >> 2; }
inline uint32_t widen6(uint32_t v) { return v << 2 | v >> 4; }

template <Encoding E>
inline uint32_t fetch(const Texture& t, int x, int y) {
    size_t i = static_cast<size_t>(y) * t.width + x;
    if constexpr (E == Encoding::P8) {
        const uint8_t* c = t.palette + 4u * t.texels[i];
        return rgba(c[0], c[1], c[2], c[3]);
    } else if constexpr (E == Encoding::RGB565A8) {
        uint32_t v = reinterpret_cast<const uint16_t*>(t.texels)[i];
        return rgba(widen5(v >> 11), widen6((v >> 5) & 63), widen5(v & 31), t.alpha[i]);
    } else {
        const uint8_t* c = t.texels + 4 * i;
        return rgba(c[0], c[1], c[2], c[3]);
    }
}

// Two colours' channels mixed: a weighted 0 to 256 towards b.
inline uint32_t mix(uint32_t a, uint32_t b, uint32_t w) {
    uint32_t rb = ((a & 0x00FF00FFu) * (256 - w) + (b & 0x00FF00FFu) * w) >> 8;
    uint32_t ga = (((a >> 8) & 0x00FF00FFu) * (256 - w) + ((b >> 8) & 0x00FF00FFu) * w) >> 8;
    return (rb & 0x00FF00FFu) | ((ga & 0x00FF00FFu) << 8);
}

// Every channel times f / 256 (f from 0 to 256).
inline uint32_t fade(uint32_t c, uint32_t f) {
    uint32_t rb = ((c & 0x00FF00FFu) * f) >> 8;
    uint32_t ga = (((c >> 8) & 0x00FF00FFu) * f) >> 8;
    return (rb & 0x00FF00FFu) | ((ga & 0x00FF00FFu) << 8);
}

inline uint32_t div255(uint32_t x) { return (x + 128 + ((x + 128) >> 8)) >> 8; }

// src over dst, both premultiplied.
inline uint32_t over(uint32_t src, uint32_t dst) {
    uint32_t inv = 255 - (src >> 24);
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        uint32_t v = ((src >> shift) & 255) + div255(((dst >> shift) & 255) * inv);
        out |= std::min<uint32_t>(v, 255u) << shift;
    }
    return out;
}

// src laid over dst by a blend mode, as Standard's renderer has OpenGL do it (each channel; the result kept
// between 0 and 255): normal ONE, ONE_MINUS_SRC_ALPHA; multiply DST_COLOR, ONE_MINUS_SRC_ALPHA; colour dodge
// DST_COLOR, ONE; linear dodge ONE, ONE; screen ONE, ONE_MINUS_SRC_COLOR; clip to lower DST_ALPHA,
// ONE_MINUS_SRC_ALPHA; slice from lower ONE_MINUS_DST_ALPHA, ONE_MINUS_SRC_ALPHA, subtracted.
inline uint32_t blend_with(Blend mode, uint32_t s, uint32_t d) {
    if (mode == Blend::Normal) return over(s, d);
    const int sa = static_cast<int>(s >> 24), da = static_cast<int>(d >> 24);
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        int sc = static_cast<int>((s >> shift) & 255), dc = static_cast<int>((d >> shift) & 255), v = 0;
        switch (mode) {
            case Blend::Multiply: v = static_cast<int>(div255(sc * dc) + div255(dc * (255 - sa))); break;
            case Blend::ColorDodge: v = static_cast<int>(div255(sc * dc)) + dc; break;
            case Blend::LinearDodge: v = sc + dc; break;
            case Blend::Screen: v = sc + static_cast<int>(div255(dc * (255 - sc))); break;
            case Blend::ClipToLower: v = static_cast<int>(div255(sc * da) + div255(dc * (255 - sa))); break;
            case Blend::SliceFromLower:
                v = static_cast<int>(div255(sc * (255 - da))) - static_cast<int>(div255(dc * (255 - sa)));
                break;
            case Blend::Normal: break;
        }
        out |= static_cast<uint32_t>(std::clamp(v, 0, 255)) << shift;
    }
    return out;
}

// A picture's colour as Standard's part shader gives it: the screen tint (1 - (1 - colour)(1 - screen x
// opacity)), times the tint, kept within 0 to 255; then everything times the part's opacity (0 to 256).
inline uint32_t paint_colour(uint32_t c, const uint16_t tint[3], const uint8_t screen[3], uint32_t opacity) {
    const uint32_t a = c >> 24;
    uint32_t out = a << 24;
    for (int k = 0; k < 3; ++k) {
        uint32_t v = (c >> (8 * k)) & 255;
        if (screen[k]) v = 255 - div255((255 - v) * (255 - div255(screen[k] * a)));
        v = std::min<uint32_t>((v * tint[k] + 128) >> 8, 255u);
        out |= v << (8 * k);
    }
    return opacity < 256 ? fade(out, opacity) : out;
}

template <Encoding E, Filter F>
inline uint32_t sample(const Texture& tex, float s, float t) {
    const int last_x = tex.width - 1, last_y = tex.height - 1;
    if constexpr (F == Filter::Nearest) {
        int tx = std::clamp(static_cast<int>(std::floor(s + 0.5f)), 0, last_x);
        int ty = std::clamp(static_cast<int>(std::floor(t + 0.5f)), 0, last_y);
        return fetch<E>(tex, tx, ty);
    } else {
        float fs = std::floor(s), ft = std::floor(t);
        int x0 = static_cast<int>(fs), y0 = static_cast<int>(ft);
        uint32_t wx = static_cast<uint32_t>((s - fs) * 256.0f + 0.5f);
        uint32_t wy = static_cast<uint32_t>((t - ft) * 256.0f + 0.5f);
        int xa = std::clamp(x0, 0, last_x), xb = std::clamp(x0 + 1, 0, last_x);
        int ya = std::clamp(y0, 0, last_y), yb = std::clamp(y0 + 1, 0, last_y);
        uint32_t top = mix(fetch<E>(tex, xa, ya), fetch<E>(tex, xb, ya), wx);
        uint32_t bottom = mix(fetch<E>(tex, xa, yb), fetch<E>(tex, xb, yb), wx);
        return mix(top, bottom, wy);
    }
}

// The columns [lo, hi] of a row a triangle covers (none when lo > hi).
template <class Tri>
inline void row_span(const Tri& tri, int row, int64_t& lo, int64_t& hi) {
    int64_t yc = 16 * static_cast<int64_t>(row) + 8;
    lo = tri.col0, hi = tri.col1;
    for (int e = 0; e < 3 && lo <= hi; ++e) {
        int64_t k = static_cast<int64_t>(tri.b[e]) * yc + tri.c[e];
        int64_t need = tri.own[e] ? 0 : 1;
        int64_t a = tri.a[e];
        if (a > 0) lo = std::max(lo, ceil_div(need - k - 8 * a, 16 * a));
        else if (a < 0) hi = std::min(hi, floor_div(need - k - 8 * a, 16 * a));
        else if (k < need) hi = lo - 1;
    }
}

uint16_t fixed256(float v, float most) { return static_cast<uint16_t>(std::lround(std::clamp(v, 0.0f, most) * 256.0f)); }

}  // namespace

void Renderer::prepare(const Pose& pose, const Camera& camera, int width, int height) {
    width_ = width;
    height_ = height;
    tris_.clear();
    ranges_.assign(puppet_.parts.size(), Range{});
    part_paint_.resize(puppet_.parts.size());
    composite_paint_.resize(puppet_.composites.size());
    top_ = height;
    bottom_ = 0;
    drawn_triangles_ = 0;
    auto paint_of = [](const Look& look, float opacity, float most_tint) {
        Paint p;
        p.opacity = static_cast<uint16_t>(std::lround(std::clamp(opacity, 0.0f, 1.0f) * 256.0f));
        p.blend = look.blend;
        p.plain = look.plain();
        const float tint[3] = {look.tint.x, look.tint.y, look.tint.z}, screen[3] = {look.screen.x, look.screen.y, look.screen.z};
        for (int k = 0; k < 3; ++k) {
            p.tint[k] = fixed256(tint[k], most_tint);
            p.screen[k] = static_cast<uint8_t>(std::lround(std::clamp(screen[k], 0.0f, 1.0f) * 255.0f));
        }
        return p;
    };
    for (size_t c = 0; c < puppet_.composites.size(); ++c)
        composite_paint_[c] = paint_of(puppet_.composites[c].look, pose.composite_opacity(static_cast<int>(c)), 1.0f);
    // Every part's triangles, whether it shows or not: a part can mask others while it does not show itself.
    for (size_t index = 0; index < puppet_.parts.size(); ++index) {
        const Part& part = puppet_.parts[index];
        part_paint_[index] = paint_of(part.look, pose.opacity(static_cast<int>(index)), 4.0f);
        Range& range = ranges_[index];
        range.first = static_cast<uint32_t>(tris_.size());
        if (part.triangles == 0) continue;
        const Texture& texture = puppet_.textures[part.texture];
        auto points = pose.points(static_cast<int>(index));
        screen_.resize(points.size());
        for (size_t k = 0; k < points.size(); ++k) screen_[k] = camera.to_screen(points[k], width, height);
        for (uint32_t n = 0; n < part.triangles; ++n) {
            int v[3] = {part.indices[3 * n], part.indices[3 * n + 1], part.indices[3 * n + 2]};
            int64_t x[3], y[3];
            bool off = false;
            for (int k = 0; k < 3; ++k) {
                float fx = screen_[v[k]].x * 16.0f, fy = screen_[v[k]].y * 16.0f;
                if (!(std::fabs(fx) < kGuard) || !(std::fabs(fy) < kGuard)) off = true;
                x[k] = off ? 0 : std::llround(fx);
                y[k] = off ? 0 : std::llround(fy);
            }
            if (off) continue;
            int64_t area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
            if (area == 0) continue;
            if (area < 0) {   // drawn either way round, as OpenGL draws both
                std::swap(v[1], v[2]);
                std::swap(x[1], x[2]);
                std::swap(y[1], y[2]);
                area = -area;
            }
            int64_t xmin = std::min({x[0], x[1], x[2]}), xmax = std::max({x[0], x[1], x[2]});
            int64_t ymin = std::min({y[0], y[1], y[2]}), ymax = std::max({y[0], y[1], y[2]});
            Tri t;
            t.row0 = static_cast<int>(std::max<int64_t>(ceil_div(ymin - 8, 16), 0));
            t.row1 = static_cast<int>(std::min<int64_t>(floor_div(ymax - 8, 16), height - 1));
            t.col0 = static_cast<int>(std::max<int64_t>(ceil_div(xmin - 8, 16), 0));
            t.col1 = static_cast<int>(std::min<int64_t>(floor_div(xmax - 8, 16), width - 1));
            if (t.row0 > t.row1 || t.col0 > t.col1) continue;
            for (int e = 0; e < 3; ++e) {   // edge e runs between the other two corners
                int p = (e + 1) % 3, q = (e + 2) % 3;
                t.a[e] = static_cast<int32_t>(y[p] - y[q]);
                t.b[e] = static_cast<int32_t>(x[q] - x[p]);
                t.c[e] = -(static_cast<int64_t>(t.a[e]) * x[p] + static_cast<int64_t>(t.b[e]) * y[p]);
                t.own[e] = t.a[e] > 0 || (t.a[e] == 0 && t.b[e] < 0);
            }
            // Texel coordinates across the triangle (texel middles at whole numbers, as OpenGL samples).
            float px[3], py[3], ts[3], tt[3];
            for (int k = 0; k < 3; ++k) {
                px[k] = static_cast<float>(x[k]) / 16.0f;
                py[k] = static_cast<float>(y[k]) / 16.0f;
                ts[k] = part.uv[2 * v[k]] * static_cast<float>(texture.width) - 0.5f;
                tt[k] = part.uv[2 * v[k] + 1] * static_cast<float>(texture.height) - 0.5f;
            }
            float det = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
            t.dsdx = ((ts[1] - ts[0]) * (py[2] - py[0]) - (ts[2] - ts[0]) * (py[1] - py[0])) / det;
            t.dsdy = ((ts[2] - ts[0]) * (px[1] - px[0]) - (ts[1] - ts[0]) * (px[2] - px[0])) / det;
            t.dtdx = ((tt[1] - tt[0]) * (py[2] - py[0]) - (tt[2] - tt[0]) * (py[1] - py[0])) / det;
            t.dtdy = ((tt[2] - tt[0]) * (px[1] - px[0]) - (tt[1] - tt[0]) * (px[2] - px[0])) / det;
            t.s = ts[0] - t.dsdx * px[0] - t.dsdy * py[0];
            t.t = tt[0] - t.dtdx * px[0] - t.dtdy * py[0];
            t.texture = static_cast<uint16_t>(part.texture);
            range.row0 = std::min(range.row0, t.row0);
            range.row1 = std::max(range.row1, t.row1);
            range.col0 = std::min(range.col0, t.col0);
            range.col1 = std::max(range.col1, t.col1);
            tris_.push_back(t);
        }
        range.count = static_cast<uint32_t>(tris_.size()) - range.first;
    }
    // This frame's order, and the rows anything shows on.
    order_.assign(pose.order().begin(), pose.order().end());
    composite_order_.resize(puppet_.composites.size());
    for (size_t c = 0; c < puppet_.composites.size(); ++c) {
        auto inside = pose.composite_order(static_cast<int>(c));
        composite_order_[c].assign(inside.begin(), inside.end());
    }
    auto shows = [&](int part) {
        if (!visible(part)) return;
        top_ = std::min(top_, ranges_[part].row0);
        bottom_ = std::max(bottom_, ranges_[part].row1 + 1);
        drawn_triangles_ += ranges_[part].count;
    };
    for (const DrawItem& item : order_) {
        if (!item.composite) {
            shows(item.index);
        } else if (composite_paint_[item.index].opacity > 0) {
            for (int part : composite_order_[item.index]) shows(part);
        }
    }
}

template <Encoding E, Filter F, bool Fast>
void Renderer::fill(const Tri& tri, const Paint& paint, Surface& out, int y0, const uint8_t* mask) const {
    const Texture& tex = puppet_.textures[tri.texture];
    int r0 = std::max(tri.row0, y0), r1 = std::min(tri.row1, y0 + out.height - 1);
    for (int row = r0; row <= r1; ++row) {
        int64_t lo, hi;
        row_span(tri, row, lo, hi);
        if (lo > hi) continue;
        uint32_t* line = out.pixels + static_cast<size_t>(row - y0) * out.stride;
        const uint8_t* open = mask ? mask + static_cast<size_t>(row - y0) * out.width : nullptr;
        float fy = static_cast<float>(row) + 0.5f, fx = static_cast<float>(lo) + 0.5f;
        float s = tri.s + tri.dsdx * fx + tri.dsdy * fy;
        float t = tri.t + tri.dtdx * fx + tri.dtdy * fy;
        for (int64_t col = lo; col <= hi; ++col, s += tri.dsdx, t += tri.dtdx) {
            if constexpr (!Fast) {
                if (open && !open[col]) continue;   // masked off
            }
            uint32_t c = sample<E, F>(tex, s, t);
            uint32_t& dst = line[col];
            if constexpr (Fast) {
                if (paint.opacity < 256) c = fade(c, paint.opacity);
                if (c == 0) continue;                       // nothing to add
                dst = (c >> 24) == 255 ? c : over(c, dst);  // opaque: no blending needed
            } else {
                c = paint.plain ? (paint.opacity < 256 ? fade(c, paint.opacity) : c)
                                : paint_colour(c, paint.tint, paint.screen, paint.opacity);
                if (c == 0 && (paint.blend == Blend::Normal || paint.blend == Blend::LinearDodge ||
                               paint.blend == Blend::Screen))
                    continue;                               // adds nothing in these modes
                dst = blend_with(paint.blend, c, dst);
            }
        }
    }
}

template <Encoding E, Filter F>
void Renderer::fill_mask(const Tri& tri, uint8_t threshold, uint8_t value, uint8_t* mask, int stride, int y0,
                         const Box& clip) const {
    const Texture& tex = puppet_.textures[tri.texture];
    int r0 = std::max(tri.row0, clip.row0), r1 = std::min(tri.row1, clip.row1);
    for (int row = r0; row <= r1; ++row) {
        int64_t lo, hi;
        row_span(tri, row, lo, hi);
        lo = std::max<int64_t>(lo, clip.col0);
        hi = std::min<int64_t>(hi, clip.col1);
        if (lo > hi) continue;
        uint8_t* line = mask + static_cast<size_t>(row - y0) * stride;
        float fy = static_cast<float>(row) + 0.5f, fx = static_cast<float>(lo) + 0.5f;
        float s = tri.s + tri.dsdx * fx + tri.dsdy * fy;
        float t = tri.t + tri.dtdx * fx + tri.dtdy * fy;
        for (int64_t col = lo; col <= hi; ++col, s += tri.dsdx, t += tri.dtdx)
            if ((sample<E, F>(tex, s, t) >> 24) > threshold) line[col] = value;   // as the mask shader: alpha above
    }
}

void Renderer::draw_part(int part, Surface& out, int y0, Filter filter, const uint8_t* mask) const {
    const Range& range = ranges_[part];
    const Paint& paint = part_paint_[part];
    const bool fast = paint.fast() && !mask;
    Encoding e = puppet_.textures[puppet_.parts[part].texture].encoding;
    int y1 = y0 + out.height;
    for (uint32_t i = range.first; i < range.first + range.count; ++i) {
        const Tri& tri = tris_[i];
        if (tri.row1 < y0 || tri.row0 >= y1) continue;
#define LITE_FILL(ENC, FIL)                                                    \
    (fast ? fill<ENC, FIL, true>(tri, paint, out, y0, nullptr)                 \
          : fill<ENC, FIL, false>(tri, paint, out, y0, mask))
        if (filter == Filter::Bilinear) {
            switch (e) {
                case Encoding::P8: LITE_FILL(Encoding::P8, Filter::Bilinear); break;
                case Encoding::RGB565A8: LITE_FILL(Encoding::RGB565A8, Filter::Bilinear); break;
                case Encoding::RGBA8: LITE_FILL(Encoding::RGBA8, Filter::Bilinear); break;
            }
        } else {
            switch (e) {
                case Encoding::P8: LITE_FILL(Encoding::P8, Filter::Nearest); break;
                case Encoding::RGB565A8: LITE_FILL(Encoding::RGB565A8, Filter::Nearest); break;
                case Encoding::RGBA8: LITE_FILL(Encoding::RGBA8, Filter::Nearest); break;
            }
        }
#undef LITE_FILL
    }
}

const uint8_t* Renderer::make_mask(const Masks& masks, const Box& box, const Surface& strip, int y0, Filter filter,
                                   Scratch& scratch) const {
    // As Standard's stencil: the area starts closed when any source is a plain mask (open when all dodge), each
    // source in turn opens it (a mask) or closes it (a dodge) where its picture is more opaque than the
    // threshold. Only the pixels the masked thing can cover matter.
    const size_t size = static_cast<size_t>(strip.width) * strip.height;
    if (scratch.mask.size() < size) scratch.mask.resize(size);
    uint8_t* mask = scratch.mask.data();
    const uint8_t start = masks.any_mask() ? 0 : 1;
    for (int row = box.row0; row <= box.row1; ++row)
        std::memset(mask + static_cast<size_t>(row - y0) * strip.width + box.col0, start, static_cast<size_t>(box.col1 - box.col0 + 1));
    const float threshold = std::clamp(masks.threshold, 0.0f, 1.0f) * 255.0f;
    const uint8_t cut = static_cast<uint8_t>(std::min(std::floor(threshold), 255.0f));
    for (const MaskSource& source : masks.by) {
        const Range& range = ranges_[source.part];
        if (range.empty() || range.row1 < box.row0 || range.row0 > box.row1 || range.col1 < box.col0 || range.col0 > box.col1)
            continue;
        const uint8_t value = source.dodge ? 0 : 1;
        Encoding e = puppet_.textures[puppet_.parts[source.part].texture].encoding;
        for (uint32_t i = range.first; i < range.first + range.count; ++i) {
            const Tri& tri = tris_[i];
            if (tri.row1 < box.row0 || tri.row0 > box.row1) continue;
#define LITE_MASK(ENC, FIL) fill_mask<ENC, FIL>(tri, cut, value, mask, strip.width, y0, box)
            if (filter == Filter::Bilinear) {
                switch (e) {
                    case Encoding::P8: LITE_MASK(Encoding::P8, Filter::Bilinear); break;
                    case Encoding::RGB565A8: LITE_MASK(Encoding::RGB565A8, Filter::Bilinear); break;
                    case Encoding::RGBA8: LITE_MASK(Encoding::RGBA8, Filter::Bilinear); break;
                }
            } else {
                switch (e) {
                    case Encoding::P8: LITE_MASK(Encoding::P8, Filter::Nearest); break;
                    case Encoding::RGB565A8: LITE_MASK(Encoding::RGB565A8, Filter::Nearest); break;
                    case Encoding::RGBA8: LITE_MASK(Encoding::RGBA8, Filter::Nearest); break;
                }
            }
#undef LITE_MASK
        }
    }
    return mask;
}

void Renderer::draw(Surface& strip, int y0, Filter filter, Scratch& scratch) const {
    const int y1 = y0 + strip.height;
    if (y1 <= top_ || y0 >= bottom_) return;
    auto clip = [&](int row0, int row1, int col0, int col1, Box& box) {
        box = {std::max(row0, y0), std::min(row1, y1 - 1), std::max(col0, 0), std::min(col1, strip.width - 1)};
        return box.row0 <= box.row1 && box.col0 <= box.col1;
    };
    for (const DrawItem& item : order_) {
        if (!item.composite) {
            const int part = item.index;
            const Range& range = ranges_[part];
            Box box;
            if (!visible(part) || !clip(range.row0, range.row1, range.col0, range.col1, box)) continue;
            const Masks& masks = puppet_.parts[part].look.masks;
            const uint8_t* mask = masks.by.empty() ? nullptr : make_mask(masks, box, strip, y0, filter, scratch);
            draw_part(part, strip, y0, filter, mask);
            continue;
        }
        // A composite: its parts drawn together on a layer (as on Standard, without their own masks), then the
        // layer laid on the picture with the composite's opacity, tints, blend mode and masks.
        const Composite& composite = puppet_.composites[item.index];
        const Paint& paint = composite_paint_[item.index];
        if (paint.opacity == 0) continue;
        int row0 = INT_MAX, row1 = -1, col0 = INT_MAX, col1 = -1;
        for (int part : composite_order_[item.index]) {
            if (!visible(part)) continue;
            const Range& r = ranges_[part];
            row0 = std::min(row0, r.row0), row1 = std::max(row1, r.row1);
            col0 = std::min(col0, r.col0), col1 = std::max(col1, r.col1);
        }
        Box box;
        if (row1 < 0 || !clip(row0, row1, col0, col1, box)) continue;
        const size_t size = static_cast<size_t>(strip.width) * strip.height;
        if (scratch.layer.size() < size) scratch.layer.resize(size);
        Surface layer{scratch.layer.data(), strip.width, strip.height, strip.width};
        for (int row = box.row0; row <= box.row1; ++row)
            std::fill_n(layer.pixels + static_cast<size_t>(row - y0) * layer.stride + box.col0, box.col1 - box.col0 + 1, 0u);
        for (int part : composite_order_[item.index])
            if (visible(part)) draw_part(part, layer, y0, filter, nullptr);
        const uint8_t* mask =
            composite.look.masks.by.empty() ? nullptr : make_mask(composite.look.masks, box, strip, y0, filter, scratch);
        for (int row = box.row0; row <= box.row1; ++row) {
            const uint32_t* from = layer.pixels + static_cast<size_t>(row - y0) * layer.stride;
            uint32_t* to = strip.pixels + static_cast<size_t>(row - y0) * strip.stride;
            const uint8_t* open = mask ? mask + static_cast<size_t>(row - y0) * strip.width : nullptr;
            for (int col = box.col0; col <= box.col1; ++col) {
                if (open && !open[col]) continue;
                uint32_t c = from[col];
                c = paint.plain ? (paint.opacity < 256 ? fade(c, paint.opacity) : c)
                                : paint_colour(c, paint.tint, paint.screen, paint.opacity);
                if (c == 0 && paint.blend == Blend::Normal) continue;
                to[col] = blend_with(paint.blend, c, to[col]);
            }
        }
    }
}

}  // namespace lite
