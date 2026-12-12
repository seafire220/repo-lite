// Pictures drawn in code, as Standard's core draws its overlays with Pillow (the main project's
// core/companion/overlays.py): shapes filled as Pillow's ImageDraw fills them (no smoothing: Standard draws two or
// four times larger and shrinks), Pillow's Lanczos resize through premultiplied alpha, alpha compositing, and text
// in the DejaVu fonts through stb_truetype, measured exactly as Pillow measures it (each advance and kerning pair
// rounded to 1/64 of a pixel, as HarfBuzz lays text out). Pictures keep straight alpha, as Pillow's do, and are
// handed to the stage premultiplied.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace lite::paint {

struct Colour {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

// An RGBA picture, 4 bytes a pixel, row by row, alpha not premultiplied.
struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;

    Image() = default;
    Image(int w, int h, Colour fill = {0, 0, 0, 0});
    uint8_t* at(int x, int y) { return rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4; }
    const uint8_t* at(int x, int y) const {
        return rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
    }
    // As the renderer's pixels are: premultiplied, R | G << 8 | B << 16 | A << 24.
    std::vector<uint32_t> premultiplied() const;
};

using Point = std::array<double, 2>;

// Shapes, each pixel whose centre is inside taking the colour (Pillow's boxes include their last row and column).
void rectangle(Image& im, double x0, double y0, double x1, double y1, Colour c);
void rounded_rectangle(Image& im, double x0, double y0, double x1, double y1, double radius, Colour c);
void ellipse(Image& im, double x0, double y0, double x1, double y1, Colour c);
// Part of the ellipse in the box, `width` thick inwards, from `start` to `end` degrees, clockwise from three o'clock.
void arc(Image& im, double x0, double y0, double x1, double y1, double start, double end, Colour c, double width);
// A straight line `width` wide, cut square at its ends.
void line(Image& im, Point a, Point b, Colour c, double width);
void polygon(Image& im, std::span<const Point> points, Colour c);

// The picture at another size, with Pillow's Lanczos filter, through premultiplied alpha as Pillow resizes.
Image resize(const Image& im, int width, int height);
// `top` laid over `im` with its corner at (x, y), as Pillow's alpha_composite.
void alpha_composite(Image& im, const Image& top, int x, int y);

// A TrueType font. The file's bytes stay the caller's, for as long as the font is used.
class Font {
public:
    Font();
    ~Font();
    Font(Font&&) noexcept;
    Font& operator=(Font&&) noexcept;

    bool load(std::span<const uint8_t> ttf);
    bool loaded() const;
    // Text's width in pixels at `size` (the em square in pixels, as Pillow's font size), as Pillow's textlength.
    double length(std::string_view text, double size) const;
    // As Pillow's getmetrics: above and below the baseline, in whole pixels, rounded up.
    int ascent(double size) const;
    int descent(double size) const;
    // The ink's box, with the baseline's left end at (0, 0) (Pillow's getbbox with anchor "ls"): left, top
    // (above is negative), right, bottom.
    std::array<int, 4> bbox(std::string_view text, double size) const;

    // Where (x, y) is on the text: the left end of its ascender line ("la", Pillow's default), of its baseline
    // ("ls"), or halfway between its ascender and descender lines ("lm").
    enum class Anchor { la, ls, lm };
    // The text drawn in `c`, laid over what is there.
    void draw(Image& im, double x, double y, std::string_view text, double size, Colour c, Anchor anchor = Anchor::la) const;

private:
    struct Info;
    std::unique_ptr<Info> info_;
};

// The text's lines no wider than `width` pixels, as Standard wraps a caption (a word too long for a line is broken
// with a hyphen).
std::vector<std::string> wrap(std::string_view text, const Font& font, double size, double width);

}  // namespace lite::paint
