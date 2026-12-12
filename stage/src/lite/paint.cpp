#include "lite/paint.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

#include "stb_truetype.h"

namespace lite::paint {

namespace {

constexpr double kPi = std::numbers::pi;

// Pillow's integer helpers (libImaging): a * b / 255 and a / 255, rounded.
inline unsigned muldiv255(unsigned a, unsigned b) {
    const unsigned t = a * b + 128;
    return ((t >> 8) + t) >> 8;
}
inline unsigned div255(unsigned a) {
    const unsigned t = a + 128;
    return ((t >> 8) + t) >> 8;
}
inline uint8_t clip8(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

void put(Image& im, int x, int y, Colour c) {
    uint8_t* p = im.at(x, y);
    p[0] = c.r;
    p[1] = c.g;
    p[2] = c.b;
    p[3] = c.a;
}

// Every pixel of the box [x0, x1) x [y0, y1) (clipped) whose centre `inside` says is in.
template <typename Inside>
void fill(Image& im, double x0, double y0, double x1, double y1, Colour c, Inside inside) {
    const int ix0 = std::max(0, static_cast<int>(std::floor(x0))), iy0 = std::max(0, static_cast<int>(std::floor(y0)));
    const int ix1 = std::min(im.width, static_cast<int>(std::ceil(x1))), iy1 = std::min(im.height, static_cast<int>(std::ceil(y1)));
    for (int y = iy0; y < iy1; ++y)
        for (int x = ix0; x < ix1; ++x)
            if (inside(x + 0.5, y + 0.5)) put(im, x, y, c);
}

// UTF-8 to code points (a broken sequence is skipped a byte at a time).
std::u32string decode(std::string_view s) {
    std::u32string out;
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        size_t n = 0;
        char32_t cp = 0;
        if (b < 0x80) cp = b;
        else if ((b >> 5) == 6) n = 1, cp = b & 0x1F;
        else if ((b >> 4) == 14) n = 2, cp = b & 0x0F;
        else if ((b >> 3) == 30) n = 3, cp = b & 0x07;
        else {
            ++i;
            continue;
        }
        bool ok = i + n < s.size();
        for (size_t k = 1; ok && k <= n; ++k) {
            const unsigned char c = static_cast<unsigned char>(s[i + k]);
            ok = (c & 0xC0) == 0x80;
            cp = (cp << 6) | (c & 0x3F);
        }
        if (!ok) {
            ++i;
            continue;
        }
        out += cp;
        i += n + 1;
    }
    return out;
}

std::string encode(std::u32string_view s) {
    std::string out;
    for (char32_t c : s) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

bool space(char32_t c) {   // Python's str.split() whitespace
    return c == ' ' || (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x1F) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// ----- Pillow's resize (libImaging/Resample.c): Lanczos, coefficients in 22-bit fixed point, one pass at a time

double lanczos(double x) {
    auto sinc = [](double v) {
        if (v == 0.0) return 1.0;
        v *= kPi;
        return std::sin(v) / v;
    };
    return (-3.0 <= x && x < 3.0) ? sinc(x) * sinc(x / 3.0) : 0.0;
}

struct Coeffs {
    int ksize = 0;
    std::vector<int> bounds;   // xmin, count for each output
    std::vector<int> k;        // ksize for each output
};

constexpr int kPrecision = 32 - 8 - 2;

Coeffs coeffs(int in_size, int out_size) {
    Coeffs c;
    const double scale = static_cast<double>(in_size) / out_size;
    const double filterscale = std::max(scale, 1.0);
    const double support = 3.0 * filterscale;
    c.ksize = static_cast<int>(std::ceil(support)) * 2 + 1;
    c.bounds.resize(static_cast<size_t>(out_size) * 2);
    c.k.assign(static_cast<size_t>(out_size) * static_cast<size_t>(c.ksize), 0);
    std::vector<double> w(static_cast<size_t>(c.ksize));
    for (int xx = 0; xx < out_size; ++xx) {
        const double center = (xx + 0.5) * scale;
        const double ss = 1.0 / filterscale;
        int xmin = static_cast<int>(center - support + 0.5);
        if (xmin < 0) xmin = 0;
        int xmax = static_cast<int>(center + support + 0.5);
        if (xmax > in_size) xmax = in_size;
        xmax -= xmin;
        double ww = 0.0;
        for (int x = 0; x < xmax; ++x) {
            w[static_cast<size_t>(x)] = lanczos((x + xmin - center + 0.5) * ss);
            ww += w[static_cast<size_t>(x)];
        }
        for (int x = 0; x < xmax; ++x) {
            double v = ww != 0.0 ? w[static_cast<size_t>(x)] / ww : w[static_cast<size_t>(x)];
            v *= (1 << kPrecision);
            c.k[static_cast<size_t>(xx) * static_cast<size_t>(c.ksize) + static_cast<size_t>(x)] =
                static_cast<int>(v < 0 ? std::trunc(-0.5 + v) : std::trunc(0.5 + v));
        }
        c.bounds[static_cast<size_t>(xx) * 2] = xmin;
        c.bounds[static_cast<size_t>(xx) * 2 + 1] = xmax;
    }
    return c;
}

// Premultiplied RGBa, as Pillow converts RGBA before resizing it, and back.
std::vector<uint8_t> premultiply(const Image& im) {
    std::vector<uint8_t> out(im.rgba.size());
    for (size_t i = 0; i < im.rgba.size(); i += 4) {
        const unsigned a = im.rgba[i + 3];
        out[i] = static_cast<uint8_t>(muldiv255(im.rgba[i], a));
        out[i + 1] = static_cast<uint8_t>(muldiv255(im.rgba[i + 1], a));
        out[i + 2] = static_cast<uint8_t>(muldiv255(im.rgba[i + 2], a));
        out[i + 3] = static_cast<uint8_t>(a);
    }
    return out;
}

}  // namespace

Image::Image(int w, int h, Colour fill) : width(w), height(h), rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4) {
    for (size_t i = 0; i < rgba.size(); i += 4) {
        rgba[i] = fill.r;
        rgba[i + 1] = fill.g;
        rgba[i + 2] = fill.b;
        rgba[i + 3] = fill.a;
    }
}

std::vector<uint32_t> Image::premultiplied() const {
    std::vector<uint32_t> out(static_cast<size_t>(width) * static_cast<size_t>(height));
    for (size_t i = 0; i < out.size(); ++i) {
        const uint8_t* p = rgba.data() + i * 4;
        const unsigned a = p[3];
        out[i] = muldiv255(p[0], a) | muldiv255(p[1], a) << 8 | muldiv255(p[2], a) << 16 | a << 24;
    }
    return out;
}

void rectangle(Image& im, double x0, double y0, double x1, double y1, Colour c) {
    fill(im, x0, y0, x1 + 1, y1 + 1, c, [&](double x, double y) { return x >= x0 && x <= x1 + 1 && y >= y0 && y <= y1 + 1; });
}

void rounded_rectangle(Image& im, double x0, double y0, double x1, double y1, double radius, Colour c) {
    const double r = std::max(0.0, std::min({radius, (x1 + 1 - x0) / 2, (y1 + 1 - y0) / 2}));
    fill(im, x0, y0, x1 + 1, y1 + 1, c, [&](double x, double y) {
        if (x < x0 || x > x1 + 1 || y < y0 || y > y1 + 1) return false;
        const double cx = std::clamp(x, x0 + r, x1 + 1 - r), cy = std::clamp(y, y0 + r, y1 + 1 - r);
        return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
    });
}

void ellipse(Image& im, double x0, double y0, double x1, double y1, Colour c) {
    const double a = (x1 + 1 - x0) / 2, b = (y1 + 1 - y0) / 2, xc = x0 + a, yc = y0 + b;
    if (a <= 0 || b <= 0) return;
    fill(im, x0, y0, x1 + 1, y1 + 1, c, [&](double x, double y) {
        const double u = (x - xc) / a, v = (y - yc) / b;
        return u * u + v * v <= 1.0;
    });
}

void arc(Image& im, double x0, double y0, double x1, double y1, double start, double end, Colour c, double width) {
    const double a = (x1 + 1 - x0) / 2, b = (y1 + 1 - y0) / 2, xc = x0 + a, yc = y0 + b;
    const double ia = a - width, ib = b - width;
    if (a <= 0 || b <= 0) return;
    auto norm = [](double d) { return std::fmod(std::fmod(d, 360.0) + 360.0, 360.0); };
    const double s = norm(start), sweep = end - start >= 360 ? 360.0 : norm(end - start);
    fill(im, x0, y0, x1 + 1, y1 + 1, c, [&](double x, double y) {
        const double u = (x - xc) / a, v = (y - yc) / b;
        if (u * u + v * v > 1.0) return false;
        if (ia > 0 && ib > 0) {
            const double iu = (x - xc) / ia, iv = (y - yc) / ib;
            if (iu * iu + iv * iv < 1.0) return false;
        }
        const double angle = norm(std::atan2(y - yc, x - xc) * 180.0 / kPi);
        return norm(angle - s) <= sweep;
    });
}

void polygon(Image& im, std::span<const Point> points, Colour c) {
    if (points.size() < 3) return;
    double miny = points[0][1], maxy = points[0][1];
    for (const auto& p : points) {
        miny = std::min(miny, p[1]);
        maxy = std::max(maxy, p[1]);
    }
    const int y0 = std::max(0, static_cast<int>(std::floor(miny))), y1 = std::min(im.height, static_cast<int>(std::ceil(maxy)) + 1);
    std::vector<double> xs;
    for (int y = y0; y < y1; ++y) {
        const double yc = y + 0.5;
        xs.clear();
        for (size_t i = 0; i < points.size(); ++i) {
            const Point& p = points[i];
            const Point& q = points[(i + 1) % points.size()];
            if ((p[1] <= yc) == (q[1] <= yc)) continue;   // half-open: each crossing counted once
            xs.push_back(p[0] + (yc - p[1]) * (q[0] - p[0]) / (q[1] - p[1]));
        }
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2) {
            const int from = std::max(0, static_cast<int>(std::ceil(xs[i] - 0.5)));
            const int to = std::min(im.width - 1, static_cast<int>(std::floor(xs[i + 1] - 0.5)));
            for (int x = from; x <= to; ++x) put(im, x, y, c);
        }
    }
}

void line(Image& im, Point a, Point b, Colour c, double width) {
    const double dx = b[0] - a[0], dy = b[1] - a[1];
    const double len = std::hypot(dx, dy);
    if (len == 0) return;
    const double nx = -dy / len * width / 2, ny = dx / len * width / 2;
    const Point quad[4] = {{a[0] + nx, a[1] + ny}, {b[0] + nx, b[1] + ny}, {b[0] - nx, b[1] - ny}, {a[0] - nx, a[1] - ny}};
    polygon(im, quad, c);
}

Image resize(const Image& im, int width, int height) {
    if (width == im.width && height == im.height) return im;
    std::vector<uint8_t> src = premultiply(im);
    int sw = im.width, sh = im.height;
    if (width != sw) {   // across first, as Pillow does
        const Coeffs c = coeffs(sw, width);
        std::vector<uint8_t> out(static_cast<size_t>(width) * static_cast<size_t>(sh) * 4);
        for (int y = 0; y < sh; ++y)
            for (int xx = 0; xx < width; ++xx) {
                const int xmin = c.bounds[static_cast<size_t>(xx) * 2], xmax = c.bounds[static_cast<size_t>(xx) * 2 + 1];
                const int* k = &c.k[static_cast<size_t>(xx) * static_cast<size_t>(c.ksize)];
                for (int ch = 0; ch < 4; ++ch) {
                    int64_t ss = 1 << (kPrecision - 1);
                    for (int x = 0; x < xmax; ++x)
                        ss += static_cast<int64_t>(src[(static_cast<size_t>(y) * static_cast<size_t>(sw) + static_cast<size_t>(x + xmin)) * 4 + static_cast<size_t>(ch)]) * k[x];
                    out[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(xx)) * 4 + static_cast<size_t>(ch)] =
                        clip8(static_cast<int>(ss >> kPrecision));
                }
            }
        src = std::move(out);
        sw = width;
    }
    if (height != sh) {
        const Coeffs c = coeffs(sh, height);
        std::vector<uint8_t> out(static_cast<size_t>(sw) * static_cast<size_t>(height) * 4);
        for (int yy = 0; yy < height; ++yy) {
            const int ymin = c.bounds[static_cast<size_t>(yy) * 2], ymax = c.bounds[static_cast<size_t>(yy) * 2 + 1];
            const int* k = &c.k[static_cast<size_t>(yy) * static_cast<size_t>(c.ksize)];
            for (int x = 0; x < sw; ++x)
                for (int ch = 0; ch < 4; ++ch) {
                    int64_t ss = 1 << (kPrecision - 1);
                    for (int y = 0; y < ymax; ++y)
                        ss += static_cast<int64_t>(src[(static_cast<size_t>(y + ymin) * static_cast<size_t>(sw) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(ch)]) * k[y];
                    out[(static_cast<size_t>(yy) * static_cast<size_t>(sw) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(ch)] =
                        clip8(static_cast<int>(ss >> kPrecision));
                }
        }
        src = std::move(out);
        sh = height;
    }
    Image result(width, height);
    for (size_t i = 0; i < src.size(); i += 4) {   // back to straight alpha, as Pillow's RGBa to RGBA
        const unsigned a = src[i + 3];
        for (int ch = 0; ch < 3; ++ch)
            result.rgba[i + static_cast<size_t>(ch)] =
                (a == 255 || a == 0) ? src[i + static_cast<size_t>(ch)] : clip8(static_cast<int>(255 * src[i + static_cast<size_t>(ch)] / a));
        result.rgba[i + 3] = static_cast<uint8_t>(a);
    }
    return result;
}

void alpha_composite(Image& im, const Image& top, int x0, int y0) {
    // Pillow's integer alpha compositing (libImaging/AlphaComposite.c), 7 bits of extra precision.
    constexpr unsigned kBits = 7;
    auto shift255 = [](unsigned a) { return ((a >> 8) + a) >> 8; };
    for (int y = 0; y < top.height; ++y) {
        const int dy = y0 + y;
        if (dy < 0 || dy >= im.height) continue;
        for (int x = 0; x < top.width; ++x) {
            const int dx = x0 + x;
            if (dx < 0 || dx >= im.width) continue;
            const uint8_t* s = top.at(x, y);
            uint8_t* d = im.at(dx, dy);
            if (s[3] == 0) continue;
            const unsigned blend = d[3] * (255u - s[3]);
            const unsigned outa255 = s[3] * 255u + blend;
            const unsigned coef1 = s[3] * 255u * 255u * (1u << kBits) / outa255;
            const unsigned coef2 = 255u * (1u << kBits) - coef1;
            for (int ch = 0; ch < 3; ++ch)
                d[ch] = static_cast<uint8_t>(shift255(s[ch] * coef1 + d[ch] * coef2 + (0x80u << kBits)) >> kBits);
            d[3] = static_cast<uint8_t>(shift255(outa255 + 0x80));
        }
    }
}

// ----- fonts

struct Font::Info {
    stbtt_fontinfo font{};
    int units_per_em = 2048, ascender = 0, descender = 0;
};

Font::Font() = default;
Font::~Font() = default;
Font::Font(Font&&) noexcept = default;
Font& Font::operator=(Font&&) noexcept = default;

bool Font::load(std::span<const uint8_t> ttf) {
    auto info = std::make_unique<Info>();
    if (ttf.empty() || !stbtt_InitFont(&info->font, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) return false;
    const uint8_t* head = ttf.data() + info->font.head;
    info->units_per_em = head[18] << 8 | head[19];
    int line_gap = 0;
    stbtt_GetFontVMetrics(&info->font, &info->ascender, &info->descender, &line_gap);
    info_ = std::move(info);
    return true;
}

bool Font::loaded() const { return info_ != nullptr; }

namespace {

// FreeType's size metrics, as Pillow reports them: the scale in 16.16, the ascender rounded up and the descender
// down to whole pixels.
int64_t ft_scale(double size, int upem) { return static_cast<int64_t>(std::llround(size * 64.0 * 65536.0 / upem)); }
int64_t ft_mul(int64_t a, int64_t b) {
    const int64_t p = a * b;
    return p >= 0 ? (p + 0x8000) >> 16 : -((-p + 0x8000) >> 16);
}

}  // namespace

int Font::ascent(double size) const {
    if (!info_) return 0;
    const int64_t a = ft_mul(info_->ascender, ft_scale(size, info_->units_per_em));
    return static_cast<int>((a + 63) / 64);
}

int Font::descent(double size) const {
    if (!info_) return 0;
    const int64_t d = ft_mul(-info_->descender, ft_scale(size, info_->units_per_em));
    return static_cast<int>((d + 63) / 64);
}

double Font::length(std::string_view text, double size) const {
    if (!info_) return 0;
    const std::u32string cps = decode(text);
    const double unit = size * 64.0 / info_->units_per_em;
    int64_t q = 0;
    int prev = 0;
    for (size_t i = 0; i < cps.size(); ++i) {
        const int g = stbtt_FindGlyphIndex(&info_->font, static_cast<int>(cps[i]));
        int advance = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&info_->font, g, &advance, &lsb);
        if (i > 0) q += std::llround(stbtt_GetGlyphKernAdvance(&info_->font, prev, g) * unit);
        q += std::llround(advance * unit);
        prev = g;
    }
    return static_cast<double>(q) / 64.0;
}

std::array<int, 4> Font::bbox(std::string_view text, double size) const {
    // The ink's top and bottom as Pillow reports them from FreeType's hinted glyphs: each glyph's height rounded to
    // the nearest pixel (alike with Pillow for the clock's digits at every size the clock is drawn at on Lite's
    // screens; stb_truetype's own box rounds outwards, a pixel taller).
    if (!info_) return {0, 0, 0, 0};
    const std::u32string cps = decode(text);
    const double scale = size / info_->units_per_em;
    int top = 0, bottom = 0;
    bool any = false;
    for (char32_t cp : cps) {
        const int g = stbtt_FindGlyphIndex(&info_->font, static_cast<int>(cp));
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (!stbtt_GetGlyphBox(&info_->font, g, &x0, &y0, &x1, &y1) || stbtt_IsGlyphEmpty(&info_->font, g)) continue;
        const int t = -static_cast<int>(std::lround(y1 * scale)), b = -static_cast<int>(std::lround(y0 * scale));
        top = any ? std::min(top, t) : t;
        bottom = any ? std::max(bottom, b) : b;
        any = true;
    }
    return {0, top, static_cast<int>(std::lround(length(text, size))), bottom};
}

void Font::draw(Image& im, double x, double y, std::string_view text, double size, Colour c, Anchor anchor) const {
    if (!info_) return;
    const std::u32string cps = decode(text);
    const float scale = static_cast<float>(size / info_->units_per_em);
    const double unit = size * 64.0 / info_->units_per_em;
    const double baseline = anchor == Anchor::la ? y + ascent(size)
                            : anchor == Anchor::lm ? y + (ascent(size) - descent(size)) / 2.0
                                                   : y;
    // The text's coverage, glyph by glyph at its exact place (overlaps keep the larger), as Pillow renders its mask.
    struct Glyph {
        int x, y, w, h;
        std::vector<uint8_t> cover;
    };
    std::vector<Glyph> glyphs;
    int64_t pen = 0;
    int prev = 0;
    const double by = std::floor(baseline), fy = baseline - by;
    for (size_t i = 0; i < cps.size(); ++i) {
        const int g = stbtt_FindGlyphIndex(&info_->font, static_cast<int>(cps[i]));
        if (i > 0) pen += std::llround(stbtt_GetGlyphKernAdvance(&info_->font, prev, g) * unit);
        const double px = x + static_cast<double>(pen) / 64.0;
        const double bx = std::floor(px), fx = px - bx;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBoxSubpixel(&info_->font, g, scale, scale, static_cast<float>(fx), static_cast<float>(fy), &x0, &y0, &x1, &y1);
        if (x1 > x0 && y1 > y0) {
            Glyph gl{static_cast<int>(bx) + x0, static_cast<int>(by) + y0, x1 - x0, y1 - y0, {}};
            gl.cover.assign(static_cast<size_t>(gl.w) * static_cast<size_t>(gl.h), 0);
            stbtt_MakeGlyphBitmapSubpixel(&info_->font, gl.cover.data(), gl.w, gl.h, gl.w, scale, scale,
                                          static_cast<float>(fx), static_cast<float>(fy), g);
            glyphs.push_back(std::move(gl));
        }
        int advance = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&info_->font, g, &advance, &lsb);
        pen += std::llround(advance * unit);
        prev = g;
    }
    if (glyphs.empty()) return;
    int left = glyphs[0].x, top = glyphs[0].y, right = left, bottom = top;
    for (const auto& gl : glyphs) {
        left = std::min(left, gl.x);
        top = std::min(top, gl.y);
        right = std::max(right, gl.x + gl.w);
        bottom = std::max(bottom, gl.y + gl.h);
    }
    const int mw = right - left, mh = bottom - top;
    std::vector<uint8_t> mask(static_cast<size_t>(mw) * static_cast<size_t>(mh), 0);
    for (const auto& gl : glyphs)
        for (int gy = 0; gy < gl.h; ++gy)
            for (int gx = 0; gx < gl.w; ++gx) {
                uint8_t& m = mask[static_cast<size_t>(gl.y - top + gy) * static_cast<size_t>(mw) + static_cast<size_t>(gl.x - left + gx)];
                m = std::max(m, gl.cover[static_cast<size_t>(gy) * static_cast<size_t>(gl.w) + static_cast<size_t>(gx)]);
            }
    // The ink pasted through the mask, as Pillow's draw.text does on an RGBA picture (libImaging/Paste.c,
    // fill_mask_L): the colour's share follows the alpha already there, the alpha blends plainly.
    const uint8_t ink[4] = {c.r, c.g, c.b, c.a};
    for (int my = 0; my < mh; ++my) {
        const int dy = top + my;
        if (dy < 0 || dy >= im.height) continue;
        for (int mx = 0; mx < mw; ++mx) {
            const int dx = left + mx;
            if (dx < 0 || dx >= im.width) continue;
            const unsigned m = mask[static_cast<size_t>(my) * static_cast<size_t>(mw) + static_cast<size_t>(mx)];
            if (!m) continue;
            uint8_t* out = im.at(dx, dy);
            const unsigned dst_alpha = out[3];
            for (int ch = 0; ch < 4; ++ch) {
                unsigned cm = m;
                if (ch != 3) cm = 255 - (255 - cm) * dst_alpha / 255;
                out[ch] = static_cast<uint8_t>(div255(out[ch] * (255 - cm) + ink[ch] * cm));
            }
        }
    }
}

std::vector<std::string> wrap(std::string_view text_in, const Font& font, double size, double width) {
    // Standard's wrap (overlays.py), word by word over Python's whitespace.
    const std::u32string text = decode(text_in);
    std::vector<std::u32string> words;
    std::u32string w;
    for (char32_t ch : text) {
        if (space(ch)) {
            if (!w.empty()) words.push_back(std::move(w));
            w.clear();
        } else {
            w += ch;
        }
    }
    if (!w.empty()) words.push_back(std::move(w));
    auto measure = [&](const std::u32string& s) { return font.length(encode(s), size); };
    std::vector<std::string> lines;
    std::u32string line;
    for (std::u32string word : words) {
        while (measure(word) > width && word.size() > 1) {
            size_t cut = word.size();
            while (cut > 1 && measure(word.substr(0, cut) + U"-") > width) --cut;
            if (!line.empty()) {
                lines.push_back(encode(line));
                line.clear();
            }
            lines.push_back(encode(word.substr(0, cut) + U"-"));
            word = word.substr(cut);
        }
        std::u32string trial = line.empty() ? word : line + U" " + word;
        if (line.empty() || measure(trial) <= width) {
            line = std::move(trial);
        } else {
            lines.push_back(encode(line));
            line = word;
        }
    }
    if (!line.empty()) lines.push_back(encode(line));
    return lines;
}

}  // namespace lite::paint
