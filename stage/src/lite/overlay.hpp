// Pictures drawn over the character, and the screen dimmed or dark at night (Standard's stage/src/overlay.rs).
//
// The core draws each picture (captions, what it heard, the microphone-off sign, hints, the clock:
// core/src/lite/core/overlays.*) and names it in a command, as Standard's core does:
//
//   {"overlay": {"slot": "caption", "image": "caption-12.png", "anchor": "bottom"}}
//   {"overlay": {"slot": "caption", "image": null}}
//   {"screen": "dim"}        ("on", "dim" or "off")
//
// with "layer" (-100 to 100; from 80 up over the dimmed or dark screen's veil), "slide" ("up" or "down": in as it
// fades in) and "scrim" (0 to 0.85: the screen darkened behind it) as Standard takes them. On Standard the picture
// is a PNG file in a folder in memory; on Lite the core and the stage share the board's memory, so the core leaves
// the picture on the shelf (OverlayShelf) under its name, and the stage takes it from there.
//
// A slot shows one picture at a time: a new one replaces the old at once, and a slot fades in from nothing and out
// to nothing (0.18 s). Pictures are drawn at their own size in pixels, made smaller only if they would not fit.
// The veil dims the screen (0.72 dark) or darkens it fully, in 0.8 s, and lights it again in 0.25 s; when dark,
// the character need not be moved or drawn (Overlays::dark).
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lite/raster.hpp"

namespace lite {

// A picture to show, premultiplied as the renderer's pixels are.
struct OverlayPicture {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};

// Where the core leaves pictures for the stage, by name: the core puts one, then sends the command that names it;
// the stage takes it as it handles the command.
class OverlayShelf {
public:
    void put(const std::string& name, std::shared_ptr<const OverlayPicture> picture);
    std::shared_ptr<const OverlayPicture> take(const std::string& name);   // and forgets it; null if there is none

private:
    std::mutex mutex_;
    std::map<std::string, std::shared_ptr<const OverlayPicture>> pictures_;
};

namespace overlay {

enum class Anchor : uint8_t { Top, Bottom, Center, TopLeft, TopRight, BottomLeft, BottomRight };
enum class Slide : uint8_t { None, Up, Down };
enum class Screen : uint8_t { On, Dim, Off };

std::optional<Anchor> parse_anchor(std::string_view name);
std::optional<Slide> parse_slide(std::string_view name);
std::optional<Screen> parse_screen(std::string_view name);
const char* screen_name(Screen s);
// A picture's name: a plain .png file name, as Standard's overlay folder takes; a slot: lower-case letters, digits,
// dashes and underscores.
bool valid_name(std::string_view name);
bool valid_slot(std::string_view name);
// The top-left corner of a w by h picture on a sw by sh screen, with Standard's margin (3% of the shorter side).
std::pair<float, float> place(Anchor a, float w, float h, float sw, float sh);

inline constexpr int kTopLayer = 80;
inline constexpr float kMaxScrim = 0.85f;
inline constexpr float kDimVeil = 0.72f;
inline constexpr float kFade = 0.18f;       // seconds for a picture to fade in or out
inline constexpr float kVeilFade = 0.8f;    // seconds to dim, or to go dark
inline constexpr float kWakeFade = 0.25f;   // seconds to light up again

// How a picture comes and goes, and where it sits among the others.
struct Look {
    int layer = 0;
    Slide slide = Slide::None;
    float scrim = 0;
    bool operator==(const Look&) const = default;
};

}  // namespace overlay

class Overlays {
public:
    void show(const std::string& slot, overlay::Anchor anchor, overlay::Look look, std::shared_ptr<const OverlayPicture> picture);
    void hide(const std::string& slot);   // fades out
    void set_screen(overlay::Screen screen) { screen_ = screen; }
    overlay::Screen screen() const { return screen_; }
    // The screen is dark: the character need not be moved or drawn.
    bool dark() const { return screen_ == overlay::Screen::Off && veil_ >= 0.999f; }
    // Which slots show a picture now.
    std::vector<std::string> showing() const;
    // Move the fades on by dt seconds.
    void update(float dt);
    // Draw into `strip`, rows y0 onwards of a width by height screen: the pictures under the veil by layer, the
    // veil, then the pictures from layer 80 up. Nothing, at no cost, when nothing shows.
    void draw(Surface& strip, int y0, int width, int height) const;
    bool busy() const;   // anything to draw

private:
    struct Slot {
        overlay::Anchor anchor = overlay::Anchor::Bottom;
        overlay::Look look;
        std::shared_ptr<const OverlayPicture> picture;
        float alpha = 0;
        bool visible = false;
    };
    std::map<std::string, Slot> slots_;   // by name: slots of one layer drawn in this order
    overlay::Screen screen_ = overlay::Screen::On;
    float veil_ = 0;

    void draw_pictures(Surface& strip, int y0, int width, int height, bool top) const;
};

}  // namespace lite
