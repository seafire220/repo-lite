// A picture behind the character, as Standard's stage draws one (its stage/src/background.rs, ported): drawn first
// in each frame, it fills the screen with no bars (the picture's middle kept, as a photo is cropped to fill a
// frame), moves a little the other way as the character turns and nods (a hint of depth), is darkened if asked so
// the character stands out, and fades from one picture to the next. Chosen with {"background": {"path": ...,
// "dim": 0.2, "parallax": 1}} (or null for none); the platform reads the picture (stage.hpp, load_picture).
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "lite/json.hpp"
#include "lite/math.hpp"
#include "lite/raster.hpp"

namespace lite {

// A picture: 32-bit pixels, bytes R, G, B, A (as Surface), top row first.
struct Image {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};

struct BackdropSpec {
    std::string path;
    float dim = 0;        // how much darker it is drawn: 0 as it is, up to 0.9
    float parallax = 1;   // how much it moves as the character turns: 0 not at all, 1 fully
    bool operator==(const BackdropSpec&) const = default;

    // {"path": "...", "dim": 0.2, "parallax": 1}, or null for none (out left empty); false, with why, as Standard
    // refuses it.
    static bool parse(const json::Value& v, std::optional<BackdropSpec>& out, std::string& why);
};

// The part of a picture (u, v, width, height, in 0..1) that fills a screen with no bars, its middle kept, zoomed by
// `zoom` (1 or more: room to move) and moved by `shift` (-1..1 on each side, of that room).
std::array<float, 4> cover(int picture_w, int picture_h, int screen_w, int screen_h, float zoom, Vec2 shift);

// A picture made no larger than the screen needs (it only ever fills the screen, with a tenth to spare for moving),
// as Standard's stage reads one; the largest picture read is 8192 on a side.
constexpr int kLargestPicture = 8192;
Image fit_for_screen(Image picture, int screen_w, int screen_h);

class Backdrop {
public:
    static constexpr float kFade = 0.6f;     // seconds from one picture to the next
    static constexpr float kDrift = 0.02f;   // how far the picture moves at the end of a turn, as a share of it
    static constexpr float kFollow = 0.4f;   // seconds for the picture to catch up with the character's turn

    // Show this picture (fading from the one shown), or none (fading to the plain colour). The same picture with
    // only its darkening or movement changed is redrawn at once, without fading.
    void set(std::optional<BackdropSpec> spec, std::shared_ptr<const Image> picture);
    const std::optional<BackdropSpec>& spec() const { return spec_; }
    // Whether anything is drawn (a picture, or one fading out).
    bool shown() const { return current_.has_value() || previous_.has_value(); }

    // Move on by dt seconds: the fade, and the picture following the character's turn and nod (-1..1).
    void update(float dt, float turn, float nod);

    // Draw it into a strip of the screen (rows y0 onwards of a screen_w x screen_h screen), over what is there:
    // sampled as a graphics card samples a texture (bilinear, edges clamped), darkened, then blended in by the fade.
    void draw(Surface& strip, int y0, int screen_w, int screen_h) const;

private:
    struct Layer {
        std::shared_ptr<const Image> picture;
        float dim = 0, parallax = 1;
    };
    void draw_layer(const Layer& layer, float alpha, Surface& strip, int y0, int screen_w, int screen_h) const;

    std::optional<Layer> current_, previous_;
    float fade_ = 1.0f;   // from the previous picture to the current one (0..1)
    Vec2 offset_{0, 0};
    std::optional<BackdropSpec> spec_;
};

}  // namespace lite
