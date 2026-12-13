// A QR code, as an SVG picture (for the settings page's link a phone opens to record a gesture; Standard draws its
// own with the Python qrcode package). Made with Nayuki's QR Code generator (third_party/qrcodegen, MIT).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lite::core {

// The text as a QR code (medium error correction, a quiet zone of four modules round it), black on white, as an
// SVG picture of `size` pixels; "" when the text is too long for a QR code.
std::string qr_svg(std::string_view text, int size = 200);

// The text's QR code, module by module, as the Python qrcode package makes it for Standard's screen cards
// (core/companion/screen.py: medium error correction, the smallest version that holds it): of the eight masks, the
// one that package's own scoring picks (its lost_point, which counts some patterns differently from the standard's),
// so the code is the same, module for module. Empty (size 0) when the text is too long.
struct QrModules {
    int size = 0;
    std::vector<uint8_t> dark;   // row by row, 1 for a dark module
    bool at(int x, int y) const { return dark[static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)] != 0; }
};
QrModules qr_modules(std::string_view text);
// That package's score for a matrix (lower is better), as it scores each mask.
int qr_lost_point(const QrModules& m);

}  // namespace lite::core
