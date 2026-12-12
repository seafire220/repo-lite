#include "lite/core/overlays.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "lite/core/speech_text.hpp"

namespace lite::core::overlays {

namespace {

using paint::Colour;
using paint::Image;
using paint::Point;

constexpr double kPi = std::numbers::pi;

// Python's round() to a whole number (halves to even), each step stored as Python's doubles are.
int py_round(double x) {
    volatile double v = x;
    return static_cast<int>(std::nearbyint(v));
}
double times(double a, double b) {
    volatile double v = a * b;
    return v;
}

const Colour kSun{255, 210, 90, 255}, kMoon{232, 230, 242, 255};
const Colour kCloud{236, 238, 244, 255}, kDarkCloud{176, 182, 198, 255};
const Colour kRain{120, 178, 255, 255}, kBolt{255, 214, 64, 255};

// A rounded box of centred lines (Standard's _box).
Image box(const std::vector<std::string>& lines, const paint::Font& font, int size, int box_width, Colour fill,
          Colour text_fill = {246, 246, 248, 255}) {
    const int pad_y = py_round(times(size, 0.42));
    const int line_height = py_round(times(size, 1.22));
    const int height = 2 * pad_y + line_height * static_cast<int>(lines.size());
    constexpr int scale = 2;   // drawn large, then shrunk: smooth corners
    Image big(box_width * scale, height * scale);
    paint::rounded_rectangle(big, 0, 0, box_width * scale - 1, height * scale - 1, py_round(times(size, 0.45)) * scale, fill);
    Image image = paint::resize(big, box_width, height);
    for (size_t i = 0; i < lines.size(); ++i) {
        const double w = font.length(lines[i], size);
        const int y = pad_y + static_cast<int>(i) * line_height + py_round(times(line_height - size, 0.35));
        font.draw(image, (box_width - w) / 2, y, lines[i], size, text_fill);
    }
    return image;
}

std::string squeeze(std::string_view text) {   // " ".join(text.split())
    return py_words(text);
}

}  // namespace

const char* anchor_of(std::string_view slot) {
    if (slot == kCaption) return "bottom";
    if (slot == kHeard) return "top";
    if (slot == kMic) return "top_right";
    if (slot == kClock) return "top_left";
    return "center";
}

int layer_of(std::string_view slot) {
    if (slot == kCaption || slot == kHeard) return 20;
    if (slot == kMic) return 25;
    if (slot == kHint) return 50;
    return 0;
}

Pages caption_pages(const Fonts& fonts, std::string_view text, Screen screen, std::string_view size) {
    const int side = std::min(screen.width, screen.height);
    const int font_size = std::max(16, py_round(times(side, size == "large" ? 0.075 : 0.058)));
    const int margin = py_round(times(side, 0.03));
    const int box_width = screen.width - 2 * margin;
    std::vector<std::string> lines =
        paint::wrap(squeeze(text), fonts.bold, font_size, box_width - 2 * py_round(times(font_size, 0.6)));
    if (lines.empty()) lines.push_back("");
    Pages out;
    size_t total = 0;
    for (const auto& l : lines) total += to_u32(l).size();
    if (!total) total = 1;
    for (size_t i = 0; i < lines.size(); i += kLinesPerPage) {
        std::vector<std::string> page(lines.begin() + static_cast<long>(i),
                                      lines.begin() + static_cast<long>(std::min(lines.size(), i + kLinesPerPage)));
        size_t chars = 0;
        for (const auto& l : page) chars += to_u32(l).size();
        out.shares.push_back(static_cast<double>(chars) / static_cast<double>(total));
        out.pictures.push_back(box(page, fonts.bold, font_size, box_width, {14, 14, 20, 205}));
    }
    return out;
}

Image heard(const Fonts& fonts, std::string_view text, Screen screen) {
    const int side = std::min(screen.width, screen.height);
    const int font_size = std::max(14, py_round(times(side, 0.042)));
    const int margin = py_round(times(side, 0.03));
    // Narrower than the screen by the microphone-off sign on each side, so the two never overlap.
    const int sign = std::max(48, py_round(times(side, 0.13)));
    const int box_width = screen.width - 2 * (2 * margin + sign);
    std::vector<std::string> lines = paint::wrap("“" + squeeze(text) + "”", fonts.regular, font_size,
                                                 box_width - 2 * py_round(times(font_size, 0.6)));
    if (lines.size() > 2) {
        lines.resize(2);
        std::string& last = lines[1];
        const std::string close = "”";
        while (last.size() >= close.size() && last.compare(last.size() - close.size(), close.size(), close) == 0)
            last.resize(last.size() - close.size());
        last += "…”";
    }
    return box(lines, fonts.regular, font_size, box_width, {44, 48, 70, 200}, {225, 228, 240, 255});
}

Image hint(const Fonts& fonts, std::string_view text, Screen screen) {
    const int side = std::min(screen.width, screen.height);
    const int font_size = std::max(16, py_round(times(side, 0.05)));
    const int box_width = py_round(times(screen.width, 0.86));
    const auto lines = paint::wrap(text, fonts.bold, font_size, box_width - 2 * py_round(times(font_size, 0.6)));
    return box(lines, fonts.bold, font_size, box_width, {20, 22, 34, 225});
}

Image mic_off(Screen screen) {
    const int side = std::max(48, py_round(times(std::min(screen.width, screen.height), 0.13)));
    constexpr int s = 4;   // drawn four times larger, then shrunk
    const int big = side * s;
    Image image(big, big);
    paint::ellipse(image, 0, 0, big - 1, big - 1, {16, 16, 22, 215});
    const Colour white{240, 240, 244, 255}, red{235, 72, 72, 255};
    const double c = big / 2.0, w = big * 0.07;
    paint::rounded_rectangle(image, c - big * 0.11, big * 0.2, c + big * 0.11, big * 0.56, big * 0.11, white);
    paint::arc(image, c - big * 0.2, big * 0.3, c + big * 0.2, big * 0.66, 0, 180, white, py_round(w * 0.7));
    paint::line(image, {c, big * 0.66}, {c, big * 0.77}, white, py_round(w * 0.7));
    paint::line(image, {c - big * 0.12, big * 0.78}, {c + big * 0.12, big * 0.78}, white, py_round(w * 0.7));
    // The strike: a dark edge, then red, so it reads on the white microphone.
    const Point a{big * 0.24, big * 0.22}, b{big * 0.76, big * 0.8};
    paint::line(image, a, b, {16, 16, 22, 255}, py_round(w * 1.9));
    paint::line(image, a, b, red, py_round(w));
    return paint::resize(image, side, side);
}

Image weather_icon(std::string_view kind, int size) {
    constexpr int s = 4;
    const int big = size * s;
    const double B = big;
    std::vector<Image> layers;
    auto layer = [&]() -> Image& {
        layers.emplace_back(big, big);
        return layers.back();
    };
    auto sun = [&](double cx, double cy, double r) {
        Image& d = layer();
        for (int k = 0; k < 8; ++k) {
            const double ang = kPi * k / 4;
            paint::line(d, {cx + std::cos(ang) * r * 1.35, cy + std::sin(ang) * r * 1.35},
                        {cx + std::cos(ang) * r * 1.8, cy + std::sin(ang) * r * 1.8}, kSun, std::max(2, py_round(r * 0.22)));
        }
        paint::ellipse(d, cx - r, cy - r, cx + r, cy + r, kSun);
    };
    auto moon = [&](double cx, double cy, double r) {
        Image& d = layer();
        paint::ellipse(d, cx - r, cy - r, cx + r, cy + r, kMoon);
        paint::ellipse(d, cx - r * 0.35, cy - r * 1.15, cx + r * 1.65, cy + r * 0.85, {0, 0, 0, 0});   // the crescent
    };
    auto cloud = [&](double cx, double cy, double w, Colour colour) {
        Image& d = layer();
        const double h = w * 0.5;
        paint::rounded_rectangle(d, cx - w / 2, cy - h * 0.15, cx + w / 2, cy + h / 2, h * 0.33, colour);
        const double parts[3][3] = {{-0.22, 0.02, 0.21}, {0.06, -0.12, 0.29}, {0.3, 0.06, 0.18}};
        for (const auto& p : parts)
            paint::ellipse(d, cx + p[0] * w - p[2] * w, cy + p[1] * w - p[2] * w, cx + p[0] * w + p[2] * w, cy + p[1] * w + p[2] * w, colour);
    };
    const bool night = kind.size() > 6 && kind.substr(kind.size() - 6) == "-night";
    const std::string_view base = night ? kind.substr(0, kind.size() - 6) : kind;
    auto light = [&](double cx, double cy, double r) { night ? moon(cx, cy, r) : sun(cx, cy, r); };
    if (base == "clear") {
        light(B * 0.5, B * 0.5, B * (night ? 0.3 : 0.24));
    } else if (base == "fair" || base == "partly") {
        light(B * 0.42, B * 0.4, B * (night ? 0.25 : 0.2));
        cloud(B * 0.6, B * 0.64, B * (base == "fair" ? 0.5 : 0.66), kCloud);
    } else if (base == "fog") {
        Image& d = layer();
        const double ys[3] = {0.36, 0.52, 0.68};
        for (int k = 0; k < 3; ++k) {
            const double inset = k % 2 ? 0.12 : 0.2;
            paint::rounded_rectangle(d, B * inset, B * ys[k] - B * 0.045, B * (1 - inset), B * ys[k] + B * 0.045, B * 0.045, kDarkCloud);
        }
    } else {
        const bool wet = base == "rain" || base == "snow" || base == "thunder";
        cloud(B * 0.5, B * (wet ? 0.38 : 0.5), B * 0.8, wet ? kDarkCloud : kCloud);
        Image& d = layer();
        if (base == "rain") {
            for (double x : {0.3, 0.5, 0.7}) paint::line(d, {B * x, B * 0.7}, {B * (x - 0.06), B * 0.88}, kRain, py_round(B * 0.07));
        } else if (base == "snow") {
            const double flakes[3][2] = {{0.3, 0.74}, {0.5, 0.86}, {0.7, 0.74}};
            for (const auto& f : flakes) {
                const double r = B * 0.055;
                paint::ellipse(d, B * f[0] - r, B * f[1] - r, B * f[0] + r, B * f[1] + r, {250, 250, 255, 255});
            }
        } else if (base == "thunder") {
            const Point bolt[7] = {{B * 0.54, B * 0.6},  {B * 0.4, B * 0.8},   {B * 0.5, B * 0.8}, {B * 0.44, B * 0.97},
                                   {B * 0.64, B * 0.72}, {B * 0.53, B * 0.72}, {B * 0.6, B * 0.6}};
            paint::polygon(d, bolt, kBolt);
        }
    }
    Image out(big, big);
    for (const auto& im : layers) paint::alpha_composite(out, im, 0, 0);
    return paint::resize(out, size, size);
}

Image clock(const Fonts& fonts, std::string_view shown_time, std::string_view suffix, std::string_view date,
            const std::optional<Glance>& glance, Screen screen) {
    const int side = std::min(screen.width, screen.height);
    const int big_size = std::max(28, py_round(times(side, 0.115)));
    const int small_size = std::max(14, py_round(times(side, 0.045)));
    const int little_size = std::max(12, py_round(times(big_size, 0.3)));
    const paint::Font &big = fonts.bold, &small = fonts.regular, &little = fonts.bold;
    const int top = big.bbox(shown_time, big_size)[1];
    const int gap = py_round(times(big_size, 0.08));
    const double time_width = big.length(shown_time, big_size) + (suffix.empty() ? 0.0 : gap + little.length(suffix, little_size));
    const int icon = py_round(times(small_size, 1.45));
    std::string degrees;
    if (glance) {
        const long long d = static_cast<long long>(std::trunc(glance->degrees));   // "%d", as Python formats it
        degrees = (d < 0 ? "−" + std::to_string(-d) : std::to_string(d)) + "°";
    }
    double line_width = small.length(date, small_size);
    if (glance)
        line_width += py_round(times(small_size, 0.7)) + icon + py_round(times(small_size, 0.2)) + small.length(degrees, small_size);
    const int pad_x = py_round(times(small_size, 0.8)), pad_y = py_round(times(small_size, 0.55));
    const int width = py_round(std::max(time_width, line_width)) + 2 * pad_x;
    const int baseline = pad_y - top;
    const int second = baseline + py_round(times(small_size, 0.6));   // the top of the second line
    const int row = std::max(icon, py_round(times(small_size, 1.25)));
    const int height = second + row + pad_y;
    constexpr int scale = 2;
    Image boxed(width * scale, height * scale);
    paint::rounded_rectangle(boxed, 0, 0, width * scale - 1, height * scale - 1, py_round(times(small_size, 0.7)) * scale, {14, 14, 20, 150});
    Image image = paint::resize(boxed, width, height);
    const Colour white{248, 248, 250, 255}, soft{226, 228, 236, 255};
    big.draw(image, pad_x, baseline, shown_time, big_size, white, paint::Font::Anchor::ls);
    if (!suffix.empty())
        little.draw(image, pad_x + big.length(shown_time, big_size) + gap, baseline, suffix, little_size, {214, 216, 226, 255},
                    paint::Font::Anchor::ls);
    const double middle = second + row / 2.0;
    small.draw(image, pad_x, middle, date, small_size, soft, paint::Font::Anchor::lm);
    if (glance) {
        const double x = pad_x + small.length(date, small_size) + py_round(times(small_size, 0.7));
        const Image picture = weather_icon(glance->picture, icon);
        paint::alpha_composite(image, picture, py_round(x), py_round(middle - icon / 2.0));
        small.draw(image, x + icon + py_round(times(small_size, 0.2)), middle, degrees, small_size, soft, paint::Font::Anchor::lm);
    }
    return image;
}

}  // namespace lite::core::overlays
