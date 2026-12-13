#include "lite/core/overlays.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

#include "lite/core/speech_text.hpp"
#include "lite/core/threads.hpp"
#include "lite/json.hpp"

namespace lite::core::overlays {

namespace {

using paint::Colour;
using paint::Image;
using paint::Point;

constexpr double kPi = std::numbers::pi;

// Python's round() to a whole number (halves to even), each step stored as Python's doubles are.
int py_round(double x) {
    volatile double v = x;
    return static_cast<int>(std::nearbyint(v));
}
double times(double a, double b) {
    volatile double v = a * b;
    return v;
}

const Colour kSun{255, 210, 90, 255}, kMoon{232, 230, 242, 255};
const Colour kCloud{236, 238, 244, 255}, kDarkCloud{176, 182, 198, 255};
const Colour kRain{120, 178, 255, 255}, kBolt{255, 214, 64, 255};

// A rounded box of centred lines (Standard's _box).
Image box(const std::vector<std::string>& lines, const paint::Font& font, int size, int box_width, Colour fill,
          Colour text_fill = {246, 246, 248, 255}) {
    const int pad_y = py_round(times(size, 0.42));
    const int line_height = py_round(times(size, 1.22));
    const int height = 2 * pad_y + line_height * static_cast<int>(lines.size());
    constexpr int scale = 2;   // drawn large, then shrunk: smooth corners
    Image big(box_width * scale, height * scale);
    paint::rounded_rectangle(big, 0, 0, box_width * scale - 1, height * scale - 1, py_round(times(size, 0.45)) * scale, fill);
    Image image = paint::resize(big, box_width, height);
    for (size_t i = 0; i < lines.size(); ++i) {
        const double w = font.length(lines[i], size);
        const int y = pad_y + static_cast<int>(i) * line_height + py_round(times(line_height - size, 0.35));
        font.draw(image, (box_width - w) / 2, y, lines[i], size, text_fill);
    }
    return image;
}

std::string squeeze(std::string_view text) {   // " ".join(text.split())
    return py_words(text);
}

}  // namespace

const char* anchor_of(std::string_view slot) {
    if (slot == kCaption) return "bottom";
    if (slot == kHeard) return "top";
    if (slot == kMic) return "top_right";
    if (slot == kClock) return "top_left";
    return "center";
}

int layer_of(std::string_view slot) {
    if (slot == kCard) return 40;
    if (slot == kCaption || slot == kHeard) return 20;
    if (slot == kMic) return 25;
    if (slot == kHint) return 50;
    return 0;
}

Pages caption_pages(const Fonts& fonts, std::string_view text, Screen screen, std::string_view size) {
    const int side = std::min(screen.width, screen.height);
    const int font_size = std::max(16, py_round(times(side, size == "large" ? 0.075 : 0.058)));
    const int margin = py_round(times(side, 0.03));
    const int box_width = screen.width - 2 * margin;
    std::vector<std::string> lines =
        paint::wrap(squeeze(text), fonts.bold, font_size, box_width - 2 * py_round(times(font_size, 0.6)));
    if (lines.empty()) lines.push_back("");
    Pages out;
    size_t total = 0;
    for (const auto& l : lines) total += to_u32(l).size();
    if (!total) total = 1;
    for (size_t i = 0; i < lines.size(); i += kLinesPerPage) {
        std::vector<std::string> page(lines.begin() + static_cast<long>(i),
                                      lines.begin() + static_cast<long>(std::min(lines.size(), i + kLinesPerPage)));
        size_t chars = 0;
        for (const auto& l : page) chars += to_u32(l).size();
        out.shares.push_back(static_cast<double>(chars) / static_cast<double>(total));
        out.pictures.push_back(box(page, fonts.bold, font_size, box_width, {14, 14, 20, 205}));
    }
    return out;
}

Image heard(const Fonts& fonts, std::string_view text, Screen screen) {
    const int side = std::min(screen.width, screen.height);
    const int font_size = std::max(14, py_round(times(side, 0.042)));
    const int margin = py_round(times(side, 0.03));
    // Narrower than the screen by the microphone-off sign on each side, so the two never overlap.
    const int sign = std::max(48, py_round(times(side, 0.13)));
    const int box_width = screen.width - 2 * (2 * margin + sign);
    std::vector<std::string> lines = paint::wrap("“" + squeeze(text) + "”", fonts.regular, font_size,
                                                 box_width - 2 * py_round(times(font_size, 0.6)));
    if (lines.size() > 2) {
        lines.resize(2);
        std::string& last = lines[1];
        const std::string close = "”";
        while (last.size() >= close.size() && last.compare(last.size() - close.size(), close.size(), close) == 0)
            last.resize(last.size() - close.size());
        last += "…”";
    }
    return box(lines, fonts.regular, font_size, box_width, {44, 48, 70, 200}, {225, 228, 240, 255});
}

Image hint(const Fonts& fonts, std::string_view text, Screen screen) {
    const int side = std::min(screen.width, screen.height);
    const int font_size = std::max(16, py_round(times(side, 0.05)));
    const int box_width = py_round(times(screen.width, 0.86));
    const auto lines = paint::wrap(text, fonts.bold, font_size, box_width - 2 * py_round(times(font_size, 0.6)));
    return box(lines, fonts.bold, font_size, box_width, {20, 22, 34, 225});
}

Image mic_off(Screen screen) {
    const int side = std::max(48, py_round(times(std::min(screen.width, screen.height), 0.13)));
    constexpr int s = 4;   // drawn four times larger, then shrunk
    const int big = side * s;
    Image image(big, big);
    paint::ellipse(image, 0, 0, big - 1, big - 1, {16, 16, 22, 215});
    const Colour white{240, 240, 244, 255}, red{235, 72, 72, 255};
    const double c = big / 2.0, w = big * 0.07;
    paint::rounded_rectangle(image, c - big * 0.11, big * 0.2, c + big * 0.11, big * 0.56, big * 0.11, white);
    paint::arc(image, c - big * 0.2, big * 0.3, c + big * 0.2, big * 0.66, 0, 180, white, py_round(w * 0.7));
    paint::line(image, {c, big * 0.66}, {c, big * 0.77}, white, py_round(w * 0.7));
    paint::line(image, {c - big * 0.12, big * 0.78}, {c + big * 0.12, big * 0.78}, white, py_round(w * 0.7));
    // The strike: a dark edge, then red, so it reads on the white microphone.
    const Point a{big * 0.24, big * 0.22}, b{big * 0.76, big * 0.8};
    paint::line(image, a, b, {16, 16, 22, 255}, py_round(w * 1.9));
    paint::line(image, a, b, red, py_round(w));
    return paint::resize(image, side, side);
}

Image weather_icon(std::string_view kind, int size) {
    constexpr int s = 4;
    const int big = size * s;
    const double B = big;
    std::vector<Image> layers;
    auto layer = [&]() -> Image& {
        layers.emplace_back(big, big);
        return layers.back();
    };
    auto sun = [&](double cx, double cy, double r) {
        Image& d = layer();
        for (int k = 0; k < 8; ++k) {
            const double ang = kPi * k / 4;
            paint::line(d, {cx + std::cos(ang) * r * 1.35, cy + std::sin(ang) * r * 1.35},
                        {cx + std::cos(ang) * r * 1.8, cy + std::sin(ang) * r * 1.8}, kSun, std::max(2, py_round(r * 0.22)));
        }
        paint::ellipse(d, cx - r, cy - r, cx + r, cy + r, kSun);
    };
    auto moon = [&](double cx, double cy, double r) {
        Image& d = layer();
        paint::ellipse(d, cx - r, cy - r, cx + r, cy + r, kMoon);
        paint::ellipse(d, cx - r * 0.35, cy - r * 1.15, cx + r * 1.65, cy + r * 0.85, {0, 0, 0, 0});   // the crescent
    };
    auto cloud = [&](double cx, double cy, double w, Colour colour) {
        Image& d = layer();
        const double h = w * 0.5;
        paint::rounded_rectangle(d, cx - w / 2, cy - h * 0.15, cx + w / 2, cy + h / 2, h * 0.33, colour);
        const double parts[3][3] = {{-0.22, 0.02, 0.21}, {0.06, -0.12, 0.29}, {0.3, 0.06, 0.18}};
        for (const auto& p : parts)
            paint::ellipse(d, cx + p[0] * w - p[2] * w, cy + p[1] * w - p[2] * w, cx + p[0] * w + p[2] * w, cy + p[1] * w + p[2] * w, colour);
    };
    const bool night = kind.size() > 6 && kind.substr(kind.size() - 6) == "-night";
    const std::string_view base = night ? kind.substr(0, kind.size() - 6) : kind;
    auto light = [&](double cx, double cy, double r) { night ? moon(cx, cy, r) : sun(cx, cy, r); };
    if (base == "clear") {
        light(B * 0.5, B * 0.5, B * (night ? 0.3 : 0.24));
    } else if (base == "fair" || base == "partly") {
        light(B * 0.42, B * 0.4, B * (night ? 0.25 : 0.2));
        cloud(B * 0.6, B * 0.64, B * (base == "fair" ? 0.5 : 0.66), kCloud);
    } else if (base == "fog") {
        Image& d = layer();
        const double ys[3] = {0.36, 0.52, 0.68};
        for (int k = 0; k < 3; ++k) {
            const double inset = k % 2 ? 0.12 : 0.2;
            paint::rounded_rectangle(d, B * inset, B * ys[k] - B * 0.045, B * (1 - inset), B * ys[k] + B * 0.045, B * 0.045, kDarkCloud);
        }
    } else {
        const bool wet = base == "rain" || base == "snow" || base == "thunder";
        cloud(B * 0.5, B * (wet ? 0.38 : 0.5), B * 0.8, wet ? kDarkCloud : kCloud);
        Image& d = layer();
        if (base == "rain") {
            for (double x : {0.3, 0.5, 0.7}) paint::line(d, {B * x, B * 0.7}, {B * (x - 0.06), B * 0.88}, kRain, py_round(B * 0.07));
        } else if (base == "snow") {
            const double flakes[3][2] = {{0.3, 0.74}, {0.5, 0.86}, {0.7, 0.74}};
            for (const auto& f : flakes) {
                const double r = B * 0.055;
                paint::ellipse(d, B * f[0] - r, B * f[1] - r, B * f[0] + r, B * f[1] + r, {250, 250, 255, 255});
            }
        } else if (base == "thunder") {
            const Point bolt[7] = {{B * 0.54, B * 0.6},  {B * 0.4, B * 0.8},   {B * 0.5, B * 0.8}, {B * 0.44, B * 0.97},
                                   {B * 0.64, B * 0.72}, {B * 0.53, B * 0.72}, {B * 0.6, B * 0.6}};
            paint::polygon(d, bolt, kBolt);
        }
    }
    Image out(big, big);
    for (const auto& im : layers) paint::alpha_composite(out, im, 0, 0);
    return paint::resize(out, size, size);
}

Image clock(const Fonts& fonts, std::string_view shown_time, std::string_view suffix, std::string_view date,
            const std::optional<Glance>& glance, Screen screen) {
    const int side = std::min(screen.width, screen.height);
    const int big_size = std::max(28, py_round(times(side, 0.115)));
    const int small_size = std::max(14, py_round(times(side, 0.045)));
    const int little_size = std::max(12, py_round(times(big_size, 0.3)));
    const paint::Font &big = fonts.bold, &small = fonts.regular, &little = fonts.bold;
    const int top = big.bbox(shown_time, big_size)[1];
    const int gap = py_round(times(big_size, 0.08));
    const double time_width = big.length(shown_time, big_size) + (suffix.empty() ? 0.0 : gap + little.length(suffix, little_size));
    const int icon = py_round(times(small_size, 1.45));
    std::string degrees;
    if (glance) {
        const long long d = static_cast<long long>(std::trunc(glance->degrees));   // "%d", as Python formats it
        degrees = (d < 0 ? "−" + std::to_string(-d) : std::to_string(d)) + "°";
    }
    double line_width = small.length(date, small_size);
    if (glance)
        line_width += py_round(times(small_size, 0.7)) + icon + py_round(times(small_size, 0.2)) + small.length(degrees, small_size);
    const int pad_x = py_round(times(small_size, 0.8)), pad_y = py_round(times(small_size, 0.55));
    const int width = py_round(std::max(time_width, line_width)) + 2 * pad_x;
    const int baseline = pad_y - top;
    const int second = baseline + py_round(times(small_size, 0.6));   // the top of the second line
    const int row = std::max(icon, py_round(times(small_size, 1.25)));
    const int height = second + row + pad_y;
    constexpr int scale = 2;
    Image boxed(width * scale, height * scale);
    paint::rounded_rectangle(boxed, 0, 0, width * scale - 1, height * scale - 1, py_round(times(small_size, 0.7)) * scale, {14, 14, 20, 150});
    Image image = paint::resize(boxed, width, height);
    const Colour white{248, 248, 250, 255}, soft{226, 228, 236, 255};
    big.draw(image, pad_x, baseline, shown_time, big_size, white, paint::Font::Anchor::ls);
    if (!suffix.empty())
        little.draw(image, pad_x + big.length(shown_time, big_size) + gap, baseline, suffix, little_size, {214, 216, 226, 255},
                    paint::Font::Anchor::ls);
    const double middle = second + row / 2.0;
    small.draw(image, pad_x, middle, date, small_size, soft, paint::Font::Anchor::lm);
    if (glance) {
        const double x = pad_x + small.length(date, small_size) + py_round(times(small_size, 0.7));
        const Image picture = weather_icon(glance->picture, icon);
        paint::alpha_composite(image, picture, py_round(x), py_round(middle - icon / 2.0));
        small.draw(image, x + icon + py_round(times(small_size, 0.2)), middle, degrees, small_size, soft, paint::Font::Anchor::lm);
    }
    return image;
}

// ----- the manager (Standard's Overlays class)

Manager::Manager(const Fonts& fonts, OverlayShelf& shelf, Send send, Size size)
    : fonts_(fonts), shelf_(shelf), send_(std::move(send)), size_(std::move(size)) {
    worker_ = start_thread("overlays", kReplyStack, [this] { run(); });
}

Manager::~Manager() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

double Manager::now() const {
    if (time_) return time_();
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Manager::set_time(std::function<double()> time) {
    std::lock_guard lock(mutex_);
    time_ = std::move(time);
}

void Manager::set_on_caption_change(std::function<void(bool)> f) {
    std::lock_guard lock(mutex_);
    on_caption_change_ = std::move(f);
}

void Manager::caption_changed(bool on) {
    std::function<void(bool)> f;
    {
        std::lock_guard lock(mutex_);
        f = on_caption_change_;
    }
    if (f) f(on);
}

void Manager::run() {
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        // Timed changes whose time has come join the tasks, soonest first.
        std::stable_sort(timed_.begin(), timed_.end(), [](const Timed& a, const Timed& b) { return a.at < b.at; });
        const double t = now();
        while (!timed_.empty() && timed_.front().at <= t) {
            tasks_.push_back(std::move(timed_.front().fn));
            timed_.erase(timed_.begin());
        }
        if (!tasks_.empty()) {
            auto task = std::move(tasks_.front());
            tasks_.pop_front();
            busy_ = true;
            lock.unlock();
            task();
            lock.lock();
            busy_ = false;
            cv_.notify_all();
            continue;
        }
        cv_.notify_all();   // anyone waiting for a quiet moment
        if (timed_.empty()) cv_.wait(lock);
        else cv_.wait_for(lock, std::chrono::duration<double>(std::clamp(timed_.front().at - t, 0.001, 0.25)));
    }
}

void Manager::poke() { cv_.notify_all(); }

void Manager::wait() {
    std::unique_lock lock(mutex_);
    cv_.wait(lock, [&] {
        if (stopping_) return true;
        if (!tasks_.empty() || busy_) return false;
        const double t = now();
        return std::none_of(timed_.begin(), timed_.end(), [t](const Timed& x) { return x.at <= t; });
    });
}

void Manager::enqueue(std::function<void()> task) {
    tasks_.push_back(std::move(task));
    cv_.notify_all();
}

uint64_t Manager::later(double seconds, std::function<void()> fn) {
    const uint64_t id = next_id_++;
    timed_.push_back(Timed{now() + seconds, id, std::move(fn)});
    cv_.notify_all();
    return id;
}

void Manager::cancel(uint64_t id) {
    timed_.erase(std::remove_if(timed_.begin(), timed_.end(), [id](const Timed& x) { return x.id == id; }), timed_.end());
}

void Manager::stop_pages() {
    for (uint64_t id : pages_) cancel(id);
    pages_.clear();
}

void Manager::send_picture(const std::string& slot, const std::string& name, const paint::Image& image) {
    auto picture = std::make_shared<OverlayPicture>();
    picture->width = image.width;
    picture->height = image.height;
    picture->pixels = image.premultiplied();
    shelf_.put(name, std::move(picture));
    // As Standard's core names it: {"overlay": {"slot", "image", "anchor", "layer" when there is one}}.
    std::string command = "{\"overlay\":{\"slot\":" + json::quote(slot) + ",\"image\":" + json::quote(name) +
                          ",\"anchor\":" + json::quote(anchor_of(slot));
    if (const int layer = layer_of(slot)) command += ",\"layer\":" + std::to_string(layer);
    if (send_) send_(command + "}}");
}

void Manager::show_now(const std::string& slot, std::function<paint::Image()> draw, bool keep_hide) {
    if (!keep_hide) {
        if (auto it = hide_.find(slot); it != hide_.end()) {
            cancel(it->second);
            hide_.erase(it);
        }
    }
    const bool captioned = shown_.count(kCaption) > 0;
    const std::string name = slot + "-" + std::to_string(++names_) + ".png";
    shown_[slot] = name;
    enqueue([this, slot, name, draw = std::move(draw)] { send_picture(slot, name, draw()); });
    if (slot == kCaption && !captioned)
        enqueue([this] { caption_changed(true); });
}

void Manager::hide_now(const std::string& slot) {
    if (auto it = hide_.find(slot); it != hide_.end()) {
        cancel(it->second);
        hide_.erase(it);
    }
    if (slot == kCaption) stop_pages();
    if (!shown_.erase(slot)) return;
    enqueue([this, slot] {
        if (send_) send_("{\"overlay\":{\"slot\":" + json::quote(slot) + ",\"image\":null}}");
    });
    if (slot == kCaption)
        enqueue([this] { caption_changed(false); });
}

void Manager::hide(const std::string& slot, double after) {
    std::lock_guard lock(mutex_);
    if (auto it = hide_.find(slot); it != hide_.end()) {
        cancel(it->second);
        hide_.erase(it);
    }
    if (after > 0) {
        hide_[slot] = later(after, [this, slot] {
            std::lock_guard inner(mutex_);
            hide_.erase(slot);
            hide_now(slot);
        });
        return;
    }
    hide_now(slot);
}

void Manager::clear() {
    std::lock_guard lock(mutex_);
    std::vector<std::string> slots;
    for (const auto& [slot, name] : shown_) slots.push_back(slot);
    for (const auto& slot : slots) hide_now(slot);
}

void Manager::forget() {
    std::lock_guard lock(mutex_);
    for (const auto& [slot, id] : hide_) cancel(id);
    hide_.clear();
    stop_pages();
    shown_.clear();
}

bool Manager::shown(std::string_view slot) const {
    std::lock_guard lock(mutex_);
    return shown_.count(std::string(slot)) > 0;
}

void Manager::caption(const std::string& text, const std::string& size, double speed) {
    std::lock_guard lock(mutex_);
    stop_pages();
    if (auto it = hide_.find(kCaption); it != hide_.end()) {
        cancel(it->second);
        hide_.erase(it);
    }
    const bool captioned = shown_.count(kCaption) > 0;
    const std::string first = std::string(kCaption) + "-" + std::to_string(++names_) + ".png";
    shown_[kCaption] = first;
    const double start = now();
    // Drawn on the manager's thread; the later pages timed from when the sentence started (Standard's call_later).
    enqueue([this, text, size, speed, start, first] {
        Pages pages = caption_pages(fonts_, text, size_(), size);
        {
            std::lock_guard inner(mutex_);
            auto it = shown_.find(kCaption);
            if (it == shown_.end() || it->second != first) return;   // hidden, or a newer caption, meanwhile
            if (pages.pictures.size() > 1) {
                const double seconds = static_cast<double>(to_u32(text).size()) / kCharsPerSecond / std::max(0.5, speed > 0 ? speed : 1.0);
                double at = 0;
                for (size_t i = 1; i < pages.pictures.size(); ++i) {
                    at += pages.shares[i - 1] * seconds;
                    auto page = std::make_shared<paint::Image>(std::move(pages.pictures[i]));
                    const uint64_t id = next_id_++;
                    timed_.push_back(Timed{start + at, id, [this, page, first] {
                                               std::string name;
                                               {
                                                   std::lock_guard again(mutex_);
                                                   if (!shown_.count(kCaption)) return;
                                                   name = std::string(kCaption) + "-" + std::to_string(++names_) + ".png";
                                                   shown_[kCaption] = name;
                                               }
                                               send_picture(kCaption, name, *page);
                                           }});
                    pages_.push_back(id);
                }
                pages_end_ = start + at;
                cv_.notify_all();
            }
        }
        send_picture(kCaption, first, pages.pictures[0]);
    });
    if (!captioned)
        enqueue([this] { caption_changed(true); });
}

void Manager::caption_done(double linger) {
    std::unique_lock lock(mutex_);
    const bool captioned = shown_.count(kCaption) > 0, heard_shown = shown_.count(kHeard) > 0;
    const double later_by = pages_.empty() ? 0.0 : std::max(0.0, pages_end_ - now());
    lock.unlock();
    if (captioned) hide(kCaption, linger + later_by);
    if (heard_shown) hide(kHeard, linger);
}

void Manager::heard(const std::string& text) {
    std::lock_guard lock(mutex_);
    show_now(kHeard, [this, text] { return overlays::heard(fonts_, text, size_()); }, false);
}

void Manager::hint(const std::string& text, double seconds) {
    {
        std::lock_guard lock(mutex_);
        show_now(kHint, [this, text] { return overlays::hint(fonts_, text, size_()); }, false);
    }
    if (seconds > 0) hide(kHint, seconds);
}

void Manager::picture(const std::string& slot, std::function<paint::Image(Screen)> draw) {
    std::lock_guard lock(mutex_);
    show_now(slot, [this, draw = std::move(draw)] { return draw(size_()); }, false);
}

void Manager::microphone(bool muted) {
    std::lock_guard lock(mutex_);
    if (muted) show_now(kMic, [this] { return mic_off(size_()); }, false);
    else hide_now(kMic);
}

void Manager::clock(const std::string& shown_time, const std::string& suffix, const std::string& date, std::optional<Glance> glance) {
    std::lock_guard lock(mutex_);
    show_now(kClock, [this, shown_time, suffix, date, glance] { return overlays::clock(fonts_, shown_time, suffix, date, glance, size_()); }, false);
}

}  // namespace lite::core::overlays
