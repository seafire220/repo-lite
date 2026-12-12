#include "lite/overlay.hpp"

#include <algorithm>
#include <cmath>

namespace lite {

void OverlayShelf::put(const std::string& name, std::shared_ptr<const OverlayPicture> picture) {
    std::lock_guard lock(mutex_);
    pictures_[name] = std::move(picture);
    // A command that never came for a picture leaves it here; keep only the latest few.
    while (pictures_.size() > 16) pictures_.erase(pictures_.begin());
}

std::shared_ptr<const OverlayPicture> OverlayShelf::take(const std::string& name) {
    std::lock_guard lock(mutex_);
    auto it = pictures_.find(name);
    if (it == pictures_.end()) return nullptr;
    auto picture = std::move(it->second);
    pictures_.erase(it);
    return picture;
}

namespace overlay {

std::optional<Anchor> parse_anchor(std::string_view n) {
    if (n == "top") return Anchor::Top;
    if (n == "bottom") return Anchor::Bottom;
    if (n == "center" || n == "centre") return Anchor::Center;
    if (n == "top_left") return Anchor::TopLeft;
    if (n == "top_right") return Anchor::TopRight;
    if (n == "bottom_left") return Anchor::BottomLeft;
    if (n == "bottom_right") return Anchor::BottomRight;
    return std::nullopt;
}

std::optional<Slide> parse_slide(std::string_view n) {
    if (n == "none") return Slide::None;
    if (n == "up") return Slide::Up;
    if (n == "down") return Slide::Down;
    return std::nullopt;
}

std::optional<Screen> parse_screen(std::string_view n) {
    if (n == "on") return Screen::On;
    if (n == "dim") return Screen::Dim;
    if (n == "off") return Screen::Off;
    return std::nullopt;
}

const char* screen_name(Screen s) { return s == Screen::On ? "on" : s == Screen::Dim ? "dim" : "off"; }

bool valid_name(std::string_view n) {
    if (n.size() > 80 || n.size() < 5 || n.substr(n.size() - 4) != ".png" || n.front() == '.') return false;
    return std::all_of(n.begin(), n.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    });
}

bool valid_slot(std::string_view n) {
    if (n.empty() || n.size() > 32) return false;
    return std::all_of(n.begin(), n.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
}

std::pair<float, float> place(Anchor a, float w, float h, float sw, float sh) {
    const float m = std::round(std::min(sw, sh) * 0.03f);
    const float cx = std::round((sw - w) * 0.5f), cy = std::round((sh - h) * 0.5f);
    switch (a) {
        case Anchor::Top: return {cx, m};
        case Anchor::Bottom: return {cx, sh - h - m};
        case Anchor::Center: return {cx, cy};
        case Anchor::TopLeft: return {m, m};
        case Anchor::TopRight: return {sw - w - m, m};
        case Anchor::BottomLeft: return {m, sh - h - m};
        case Anchor::BottomRight: return {sw - w - m, sh - h - m};
    }
    return {cx, cy};
}

}  // namespace overlay

namespace {

float step(float value, float target, float by) { return value < target ? std::min(value + by, target) : std::max(value - by, target); }

// Fades that start quickly and settle (for pictures that slide).
float ease_out(float t) {
    const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

// How far a sliding picture is from its place: some way at the start of its fade, none at the end.
float slide_offset(overlay::Slide slide, float ease, float h) {
    const float travel = std::min(h * 0.16f, 72.0f) * (1.0f - ease);
    return slide == overlay::Slide::Up ? travel : slide == overlay::Slide::Down ? -travel : 0.0f;
}

// `src` (premultiplied) at strength k (0 to 256) over `dst`: Standard's blend, src * k + dst * (1 - src alpha * k).
inline uint32_t over(uint32_t dst, uint32_t src, uint32_t k) {
    uint32_t r = (src & 0xFF) * k >> 8, g = (src >> 8 & 0xFF) * k >> 8, b = (src >> 16 & 0xFF) * k >> 8, a = (src >> 24) * k >> 8;
    const uint32_t inv = 255 - a;
    auto mix = [inv](uint32_t s, uint32_t d) { return s + ((d * inv + 128) * 257 >> 16); };
    return mix(r, dst & 0xFF) | mix(g, dst >> 8 & 0xFF) << 8 | mix(b, dst >> 16 & 0xFF) << 16 | mix(a, dst >> 24) << 24;
}

// A flat colour at strength `s` (0 to 1) over the strip: the veil, a scrim.
void wash(Surface& strip, float r, float g, float b, float s) {
    if (s <= 0) return;
    const uint32_t k = static_cast<uint32_t>(std::lround(std::min(s, 1.0f) * 256));
    const uint32_t src = static_cast<uint32_t>(std::lround(r * 255)) | static_cast<uint32_t>(std::lround(g * 255)) << 8 |
                         static_cast<uint32_t>(std::lround(b * 255)) << 16 | 255u << 24;
    for (int y = 0; y < strip.height; ++y) {
        uint32_t* row = strip.pixels + static_cast<size_t>(y) * static_cast<size_t>(strip.stride);
        for (int x = 0; x < strip.width; ++x) row[x] = over(row[x], src, k);
    }
}

}  // namespace

void Overlays::show(const std::string& slot, overlay::Anchor anchor, overlay::Look look, std::shared_ptr<const OverlayPicture> picture) {
    Slot& s = slots_[slot];
    s.anchor = anchor;
    look.scrim = std::clamp(look.scrim, 0.0f, overlay::kMaxScrim);
    s.look = look;
    s.picture = std::move(picture);
    s.visible = true;
}

void Overlays::hide(const std::string& slot) {
    if (auto it = slots_.find(slot); it != slots_.end()) it->second.visible = false;
}

std::vector<std::string> Overlays::showing() const {
    std::vector<std::string> out;
    for (const auto& [name, s] : slots_)
        if (s.visible && s.picture) out.push_back(name);
    return out;
}

void Overlays::update(float dt) {
    const float target = screen_ == overlay::Screen::On ? 0.0f : screen_ == overlay::Screen::Dim ? overlay::kDimVeil : 1.0f;
    const float speed = target < veil_ ? 1.0f / overlay::kWakeFade : 1.0f / overlay::kVeilFade;
    veil_ = step(veil_, target, speed * dt);
    for (auto it = slots_.begin(); it != slots_.end();) {
        Slot& s = it->second;
        s.alpha = step(s.alpha, s.visible ? 1.0f : 0.0f, dt / overlay::kFade);
        if (!s.visible && s.alpha <= 0.0f) {
            it = slots_.erase(it);
            continue;
        }
        ++it;
    }
}

bool Overlays::busy() const {
    if (veil_ > 0) return true;
    return std::any_of(slots_.begin(), slots_.end(), [](const auto& kv) { return kv.second.alpha > 0 && kv.second.picture; });
}

void Overlays::draw(Surface& strip, int y0, int width, int height) const {
    draw_pictures(strip, y0, width, height, false);
    if (veil_ > 0) wash(strip, 0, 0, 0, veil_);
    draw_pictures(strip, y0, width, height, true);
}

void Overlays::draw_pictures(Surface& strip, int y0, int width, int height, bool top) const {
    std::vector<const Slot*> pictures;
    for (const auto& [name, s] : slots_)
        if (s.alpha > 0 && s.picture && s.picture->width > 0 && s.picture->height > 0 && (s.look.layer >= overlay::kTopLayer) == top)
            pictures.push_back(&s);
    if (pictures.empty()) return;
    std::stable_sort(pictures.begin(), pictures.end(), [](const Slot* a, const Slot* b) { return a->look.layer < b->look.layer; });
    const float sw = static_cast<float>(std::max(width, 1)), sh = static_cast<float>(std::max(height, 1));
    for (const Slot* s : pictures) {
        const OverlayPicture& p = *s->picture;
        const float ease = ease_out(s->alpha);
        if (s->look.scrim > 0) wash(strip, 0.03f, 0.04f, 0.07f, s->look.scrim * ease);
        // Drawn at its own size; smaller only if it would not fit.
        const float fit = std::min({sw * 0.96f / static_cast<float>(p.width), sh * 0.96f / static_cast<float>(p.height), 1.0f});
        const float w = static_cast<float>(p.width) * fit, h = static_cast<float>(p.height) * fit;
        auto [x, y] = overlay::place(s->anchor, w, h, sw, sh);
        y += slide_offset(s->look.slide, ease, h);
        const float strength = s->look == overlay::Look{} ? s->alpha : ease;
        const uint32_t k = static_cast<uint32_t>(std::lround(std::clamp(strength, 0.0f, 1.0f) * 256));
        if (!k) continue;
        const int px = static_cast<int>(std::lround(x)), py = static_cast<int>(std::lround(y));
        const int pw = static_cast<int>(std::lround(w)), ph = static_cast<int>(std::lround(h));
        const int from = std::max(py, y0), to = std::min(py + ph, y0 + strip.height);
        for (int sy = from; sy < to; ++sy) {
            uint32_t* row = strip.pixels + static_cast<size_t>(sy - y0) * static_cast<size_t>(strip.stride);
            // The picture's row for this screen row (exact at its own size; nearest when made smaller).
            const int iy = fit >= 1.0f ? sy - py : std::min(p.height - 1, static_cast<int>((static_cast<float>(sy - py) + 0.5f) / fit));
            const uint32_t* src = p.pixels.data() + static_cast<size_t>(iy) * static_cast<size_t>(p.width);
            const int left = std::max(px, 0), right = std::min(px + pw, strip.width);
            for (int sx = left; sx < right; ++sx) {
                const int ix = fit >= 1.0f ? sx - px : std::min(p.width - 1, static_cast<int>((static_cast<float>(sx - px) + 0.5f) / fit));
                const uint32_t c = src[ix];
                if (c >> 24) row[sx] = over(row[sx], c, k);
            }
        }
    }
}

}  // namespace lite
