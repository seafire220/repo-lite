#include "lite/raster.hpp"

#include <algorithm>
#include <cmath>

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

}  // namespace

void Renderer::prepare(const Pose& pose, const Camera& camera, int width, int height) {
    width_ = width;
    height_ = height;
    tris_.clear();
    top_ = height;
    bottom_ = 0;
    for (int index : puppet_.order) {
        const Part& part = puppet_.parts[index];
        float opacity = std::clamp(pose.opacity(index), 0.0f, 1.0f);
        uint16_t alpha = static_cast<uint16_t>(std::lround(opacity * 256.0f));
        if (alpha == 0 || part.triangles == 0) continue;
        const Texture& texture = puppet_.textures[part.texture];
        auto points = pose.points(index);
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
            t.opacity = alpha;
            top_ = std::min(top_, t.row0);
            bottom_ = std::max(bottom_, t.row1 + 1);
            tris_.push_back(t);
        }
    }
}

template <Encoding E, Filter F>
void Renderer::fill(const Tri& tri, Surface& strip, int y0) const {
    const Texture& tex = puppet_.textures[tri.texture];
    const int last_x = tex.width - 1, last_y = tex.height - 1;
    int r0 = std::max(tri.row0, y0), r1 = std::min(tri.row1, y0 + strip.height - 1);
    for (int row = r0; row <= r1; ++row) {
        // This row's pixels inside all three edges.
        int64_t yc = 16 * static_cast<int64_t>(row) + 8;
        int64_t lo = tri.col0, hi = tri.col1;
        for (int e = 0; e < 3 && lo <= hi; ++e) {
            int64_t k = static_cast<int64_t>(tri.b[e]) * yc + tri.c[e];
            int64_t need = tri.own[e] ? 0 : 1;
            int64_t a = tri.a[e];
            if (a > 0) lo = std::max(lo, ceil_div(need - k - 8 * a, 16 * a));
            else if (a < 0) hi = std::min(hi, floor_div(need - k - 8 * a, 16 * a));
            else if (k < need) hi = lo - 1;
        }
        if (lo > hi) continue;
        uint32_t* out = strip.pixels + static_cast<size_t>(row - y0) * strip.stride;
        float fy = static_cast<float>(row) + 0.5f, fx = static_cast<float>(lo) + 0.5f;
        float s = tri.s + tri.dsdx * fx + tri.dsdy * fy;
        float t = tri.t + tri.dtdx * fx + tri.dtdy * fy;
        for (int64_t col = lo; col <= hi; ++col, s += tri.dsdx, t += tri.dtdx) {
            uint32_t c;
            if constexpr (F == Filter::Nearest) {
                int tx = std::clamp(static_cast<int>(std::floor(s + 0.5f)), 0, last_x);
                int ty = std::clamp(static_cast<int>(std::floor(t + 0.5f)), 0, last_y);
                c = fetch<E>(tex, tx, ty);
            } else {
                float fs = std::floor(s), ft = std::floor(t);
                int x0 = static_cast<int>(fs), y0t = static_cast<int>(ft);
                uint32_t wx = static_cast<uint32_t>((s - fs) * 256.0f + 0.5f);
                uint32_t wy = static_cast<uint32_t>((t - ft) * 256.0f + 0.5f);
                int xa = std::clamp(x0, 0, last_x), xb = std::clamp(x0 + 1, 0, last_x);
                int ya = std::clamp(y0t, 0, last_y), yb = std::clamp(y0t + 1, 0, last_y);
                uint32_t top = mix(fetch<E>(tex, xa, ya), fetch<E>(tex, xb, ya), wx);
                uint32_t bottom = mix(fetch<E>(tex, xa, yb), fetch<E>(tex, xb, yb), wx);
                c = mix(top, bottom, wy);
            }
            if (tri.opacity < 256) c = fade(c, tri.opacity);
            if (c == 0) continue;                       // nothing to add
            uint32_t& dst = out[col];
            dst = (c >> 24) == 255 ? c : over(c, dst);  // opaque: no blending needed
        }
    }
}

void Renderer::draw(Surface& strip, int y0, Filter filter) const {
    int y1 = y0 + strip.height;
    if (y1 <= top_ || y0 >= bottom_) return;
    for (const Tri& tri : tris_) {
        if (tri.row1 < y0 || tri.row0 >= y1) continue;
        Encoding e = puppet_.textures[tri.texture].encoding;
        if (filter == Filter::Bilinear) {
            switch (e) {
                case Encoding::P8: fill<Encoding::P8, Filter::Bilinear>(tri, strip, y0); break;
                case Encoding::RGB565A8: fill<Encoding::RGB565A8, Filter::Bilinear>(tri, strip, y0); break;
                case Encoding::RGBA8: fill<Encoding::RGBA8, Filter::Bilinear>(tri, strip, y0); break;
            }
        } else {
            switch (e) {
                case Encoding::P8: fill<Encoding::P8, Filter::Nearest>(tri, strip, y0); break;
                case Encoding::RGB565A8: fill<Encoding::RGB565A8, Filter::Nearest>(tri, strip, y0); break;
                case Encoding::RGBA8: fill<Encoding::RGBA8, Filter::Nearest>(tri, strip, y0); break;
            }
        }
    }
}

}  // namespace lite
