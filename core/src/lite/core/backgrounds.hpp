// Backgrounds: a picture behind the character (the main project's core/companion/backgrounds.py, ported).
//
// The built-in pictures (soft gradients, skies, a room, and the festive ones for special days) are Standard's own,
// recorded from its drawing code (tools/record_standard/record_backgrounds.py) and carried on the microSD card
// (card/backgrounds/): drawing them on the chip would take its memory and seconds a picture. The owner's own
// pictures are kept in DATA/backgrounds as JPEGs, without what a camera stores with a photo (where it was taken, among
// it). "auto" follows the time of day; "photos" shows the owner's pictures in turn, like a photo frame, a new one
// every few minutes while nobody is talking; a special day shows its festive picture (unless the owner turned that off
// or chose no picture). One choice is the device's (the settings' "background"); a character can have its own.
//
// Standard turns each added picture upright and makes it no larger than 1920 pixels with Pillow; the chip has no such
// thing, so the settings page does both in the browser before sending it, and the device takes only a JPEG it can
// show: checked, its metadata taken out, the picture itself as sent.
#pragma once

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "lite/json.hpp"

namespace lite::core::backgrounds {

struct Named {
    const char* id;
    const char* title;
};
extern const std::vector<Named> kBuiltin;   // in the order the settings page shows them
extern const std::vector<Named> kFestive;
extern const std::vector<Named> kSpecial;   // "auto", "none", "photos"

inline constexpr size_t kMaxBytes = 20u << 20;
inline constexpr int kMaxPictures = 40;
inline constexpr int kSmallest = 200;     // pixels on each side, at least
inline constexpr int kLongest = 1920;     // pixels on the longest side, at most (Standard makes them so)

// The part of the day an hour is in: "morning", "afternoon", "evening" or "night" (Standard's).
const char* part_of_day(int hour);
bool builtin(std::string_view id);   // one of the built-in or festive pictures
bool festive(std::string_view id);

// A JPEG the device can show, without its metadata (EXIF, XMP, colour profiles, comments: Standard keeps none of
// them either), the picture itself untouched; its size. False, and why in the owner's words, otherwise.
bool clean_jpeg(std::string_view data, std::string& out, int& width, int& height, std::string& why);

class Store {
public:
    // `folder`: the owner's pictures (DATA/backgrounds); `builtin_folder`: the built-in ones (on the card).
    Store(std::string folder, std::string builtin_folder);

    json::Value index();      // the owner's pictures: {id: {"title", "added"}}
    json::Value pictures();   // every choice, for the settings page: the special ones, built-in, festive, the owner's
    bool known(std::string_view choice);
    // The picture a choice shows now ("" for none): "auto" by the hour; "photos" the owner's pictures in turn, a new
    // one every `every` minutes (by the time of day, until they add one); "none", or one not known, nothing.
    std::string resolve(std::string_view choice, int hour, double now, double every);
    std::string path(std::string_view picture);   // its file ("" when there is none)
    // Keep a picture of the owner's: its id, or false and why.
    bool add(std::string_view data, std::string_view title, double now, std::string& id, std::string& why);
    bool remove(std::string_view picture);

    struct Choice {
        std::string choice;
        double dim = 0;
        bool parallax = true;
    };
    // A character's own choice ("default" or none: the device's), how dim, and whether it drifts as the head turns.
    Choice choice_for(const json::Value& settings, const json::Value& character);
    // What the stage draws behind a character: {"path", "dim", "parallax"}, or null for nothing. `festive`: a special
    // day's picture, shown instead (unless the choice is no picture at all).
    json::Value stage_spec(const json::Value& settings, const json::Value& character, int hour, std::string_view festive, double now);

private:
    std::string folder_, builtin_folder_, index_path_;
    std::mutex mutex_;
    json::Value index_locked();
};

}  // namespace lite::core::backgrounds
