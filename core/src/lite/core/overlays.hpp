// The pictures shown over the character (the main project's core/companion/overlays.py, ported): captions as the
// character speaks, what it heard, the microphone-off sign, hints, and the clock with the date and the weather.
// Each is drawn here as Standard draws it (the same DejaVu fonts, sizes, boxes, colours and smoothing, through
// lite/paint.hpp), for the screen's size, and checked against Standard's own pictures (tests/test_overlays.cpp,
// fixtures/overlays/). The stage lays them over the character by their slot (stage/src/lite/overlay.hpp).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/paint.hpp"

namespace lite::core::overlays {

// The slots, and where each sits on the screen; which shows over which (the stage draws by layer, 0 unless given).
inline constexpr const char* kCaption = "caption";
inline constexpr const char* kHeard = "heard";
inline constexpr const char* kMic = "mic-off";
inline constexpr const char* kHint = "hint";
inline constexpr const char* kClock = "clock";
const char* anchor_of(std::string_view slot);
int layer_of(std::string_view slot);

inline constexpr int kLinesPerPage = 3;
inline constexpr double kCharsPerSecond = 14.0;   // how fast the voices speak, roughly, at speed 1
inline constexpr double kCaptionLinger = 3.0;     // seconds a caption stays after the character stops talking

// DejaVu Sans, bold and regular (the caller keeps the files' bytes).
struct Fonts {
    paint::Font bold, regular;
};

struct Screen {
    int width = 720, height = 1280;
};

// A sentence as one or more caption pictures (at most three lines each), and the share of the sentence each page
// holds (for timing them against the voice). `size`: "normal" or "large".
struct Pages {
    std::vector<paint::Image> pictures;
    std::vector<double> shares;
};
Pages caption_pages(const Fonts& fonts, std::string_view text, Screen screen, std::string_view size = "normal");
// What the person said, smaller, at the top: two lines at most (the start is kept).
paint::Image heard(const Fonts& fonts, std::string_view text, Screen screen);
paint::Image hint(const Fonts& fonts, std::string_view text, Screen screen);
// The microphone-off sign: a microphone, struck through, on a dark disc.
paint::Image mic_off(Screen screen);
// A small picture of the weather (weather::symbol's: clear, fair, partly, each with -night; cloud, rain, snow,
// thunder, fog).
paint::Image weather_icon(std::string_view kind, int size);
// The clock: the time large, with "am" or "pm"; under it the date and, with `glance` (picture, degrees), the
// weather; a see-through dark box behind.
struct Glance {
    std::string picture;
    double degrees = 0;
};
paint::Image clock(const Fonts& fonts, std::string_view shown_time, std::string_view suffix, std::string_view date,
                   const std::optional<Glance>& glance, Screen screen);

}  // namespace lite::core::overlays
