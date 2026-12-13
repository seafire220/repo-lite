// The pictures shown over the character (the main project's core/companion/overlays.py, ported): captions as the
// character speaks, what it heard, the microphone-off sign, hints, and the clock with the date and the weather.
// Each is drawn here as Standard draws it (the same DejaVu fonts, sizes, boxes, colours and smoothing, through
// lite/paint.hpp), for the screen's size, and checked against Standard's own pictures (tests/test_overlays.cpp,
// fixtures/overlays/). The stage lays them over the character by their slot (stage/src/lite/overlay.hpp).
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "lite/overlay.hpp"
#include "lite/paint.hpp"

namespace lite::core::overlays {

// The slots, and where each sits on the screen; which shows over which (the stage draws by layer, 0 unless given).
inline constexpr const char* kCaption = "caption";
inline constexpr const char* kHeard = "heard";
inline constexpr const char* kMic = "mic-off";
inline constexpr const char* kHint = "hint";
inline constexpr const char* kClock = "clock";
// A message in place of the character (cards.hpp): the whole screen, over the clock, captions and the microphone sign,
// under a hint.
inline constexpr const char* kCard = "card";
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

// What shows over the character, through the stage (Standard's Overlays class): each picture drawn here, left on
// the stage's shelf and named in a command; a caption turning its pages as the voice goes and staying a moment after
// the character stops; a hint, or what it heard, going after a while. The pictures are drawn and the timed changes
// made on the manager's own thread, in the order asked, so a caption never holds up the voice; what shows is known
// at once (`shown`), as on Standard. Safe to use from any thread.
class Manager {
public:
    using Send = std::function<bool(const std::string& line)>;
    using Size = std::function<Screen()>;   // the screen's size, as the stage last said
    Manager(const Fonts& fonts, OverlayShelf& shelf, Send send, Size size);
    ~Manager();
    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;

    // A sentence as the character starts saying it; a long one turns its pages as it goes (`speed`: the voice's).
    void caption(const std::string& text, const std::string& size = "normal", double speed = 1.0);
    // The character stopped talking: the caption, and what it heard, go after a moment.
    void caption_done(double linger = kCaptionLinger);
    void heard(const std::string& text);
    void hint(const std::string& text, double seconds = 0);
    void microphone(bool muted);
    void clock(const std::string& shown_time, const std::string& suffix, const std::string& date, std::optional<Glance> glance);
    // A whole-screen picture in a slot (a card), drawn for the screen's size as it is when its turn comes.
    void picture(const std::string& slot, std::function<paint::Image(Screen)> draw);
    // Fade a slot out, now or after a while (a later show cancels it).
    void hide(const std::string& slot, double after = 0);
    void clear();
    // The stage started again with nothing over the character: forget what was shown, without telling it.
    void forget();
    bool shown(std::string_view slot) const;

    // The time in seconds, for the timed changes (a steady clock; fixed in tests, then poke() after moving it on).
    void set_time(std::function<double()> time);
    void poke();
    // Until all asked for so far is drawn and sent, and nothing timed is due (tests).
    void wait();
    void set_on_caption_change(std::function<void(bool)> f);   // a caption shows, or goes

private:
    struct Timed {
        double at;
        uint64_t id;
        std::function<void()> fn;
    };
    const Fonts& fonts_;
    OverlayShelf& shelf_;
    Send send_;
    Size size_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    std::vector<Timed> timed_;
    std::map<std::string, std::string> shown_;   // slot: the picture's name ("" until drawn)
    std::map<std::string, uint64_t> hide_;       // slot: its pending hide
    std::vector<uint64_t> pages_;                // the caption's later pages, waiting their turn
    double pages_end_ = 0;
    uint64_t next_id_ = 1, names_ = 0;
    bool busy_ = false, stopping_ = false;
    std::function<double()> time_;
    std::function<void(bool)> on_caption_change_;
    std::thread worker_;

    double now() const;            // with mutex_ held
    void caption_changed(bool on);   // on the worker
    void run();
    void enqueue(std::function<void()> task);   // with mutex_ held
    uint64_t later(double seconds, std::function<void()> fn);   // with mutex_ held
    void cancel(uint64_t id);                   // with mutex_ held
    void stop_pages();                          // with mutex_ held
    void show_now(const std::string& slot, std::function<paint::Image()> draw, bool keep_hide);   // with mutex_ held
    void hide_now(const std::string& slot);     // with mutex_ held
    void send_picture(const std::string& slot, const std::string& name, const paint::Image& picture);
};

}  // namespace lite::core::overlays
