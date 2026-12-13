// Pictures from the card on the board: the pictures behind the character (the built-in ones and the owner's, kept as
// JPEG: core/src/lite/core/backgrounds.*), decoded by the ESP32-P4's own JPEG decoder, for the stage
// (stage/src/lite/stage.hpp's load_picture), which fits them to the screen at once.
#pragma once

#include <string>

#include "lite/backdrop.hpp"

namespace lite::firmware {

bool load_picture(const std::string& path, Image& out, std::string& why);

}  // namespace lite::firmware
