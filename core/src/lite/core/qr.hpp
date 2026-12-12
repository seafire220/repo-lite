// A QR code, as an SVG picture (for the settings page's link a phone opens to record a gesture; Standard draws its
// own with the Python qrcode package). Made with Nayuki's QR Code generator (third_party/qrcodegen, MIT).
#pragma once

#include <string>
#include <string_view>

namespace lite::core {

// The text as a QR code (medium error correction, a quiet zone of four modules round it), black on white, as an
// SVG picture of `size` pixels; "" when the text is too long for a QR code.
std::string qr_svg(std::string_view text, int size = 200);

}  // namespace lite::core
