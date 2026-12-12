// The pictures shown over the character (core/src/lite/core/overlays.*, drawn with stage/src/lite/paint.*), against
// Standard's own (fixtures/overlays/, recorded by tools/record_standard/record_overlays.py from the main project's
// overlays.py with the same fonts): each the same size, its captions' pages and shares the same, and its pixels alike
// but for the glyphs' edges (FreeType hints the fonts' outlines to the pixels; stb_truetype draws them as they are).
// With LITE_OVERLAY_SHEETS set to a folder, each pair is written there side by side, Standard's on the left.
// And the stage's part (stage/src/lite/overlay.*, Standard's overlay.rs): a picture left on the shelf and named in a
// command fades in where its anchor says, drawn as Standard blends it, the same in strips as whole; it fades out; the
// screen dims and goes dark under a veil (the character still while dark), pictures from layer 80 over it; and
// commands refused in Standard's words.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <mutex>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/overlays.hpp"
#include "lite/director/commands.hpp"
#include "lite/json.hpp"
#include "lite/overlay.hpp"
#include "lite/stage.hpp"

using namespace lite;
using lite::json::Value;
namespace ov = lite::core::overlays;

namespace {

struct Loaded {
    std::vector<uint8_t> bold, regular;
    ov::Fonts fonts;
    Loaded() {
        host::read_file(check::fixture("../third_party/dejavu/DejaVuSans-Bold.ttf"), bold);
        host::read_file(check::fixture("../third_party/dejavu/DejaVuSans.ttf"), regular);
        fonts.bold.load(bold);
        fonts.regular.load(regular);
    }
};

// The difference of two pictures, premultiplied (what shows over the character): mean per channel, and the share of
// pixels where a channel is far off.
struct Diff {
    double mean = 0, far = 0;
};
Diff difference(const paint::Image& lite, const host::Picture& standard) {
    Diff d;
    const size_t n = static_cast<size_t>(lite.width) * static_cast<size_t>(lite.height);
    if (!n) return d;
    double sum = 0;
    size_t far = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* a = lite.rgba.data() + i * 4;
        const uint32_t p = standard.pixels[i];
        const int sa = static_cast<int>(p >> 24);
        int worst = 0;
        for (int ch = 0; ch < 4; ++ch) {
            const int s = static_cast<int>((p >> (8 * ch)) & 0xFF);
            const int lv = ch == 3 ? a[3] : a[ch] * a[3] / 255, sv = ch == 3 ? sa : s * sa / 255;
            const int diff = std::abs(lv - sv);
            sum += diff;
            worst = std::max(worst, diff);
        }
        far += worst > 40;
    }
    d.mean = sum / static_cast<double>(n * 4);
    d.far = static_cast<double>(far) / static_cast<double>(n);
    return d;
}

void sheet(const std::string& folder, const std::string& name, const paint::Image& lite, const host::Picture& standard) {
    host::Picture both;
    both.width = standard.width + lite.width + 8;
    both.height = std::max(standard.height, lite.height);
    both.pixels.assign(static_cast<size_t>(both.width) * static_cast<size_t>(both.height), 0xFF808080u);
    for (int y = 0; y < standard.height; ++y)
        for (int x = 0; x < standard.width; ++x) both.pixels[static_cast<size_t>(y) * both.width + x] = standard.pixels[static_cast<size_t>(y) * standard.width + x];
    for (int y = 0; y < lite.height; ++y)
        for (int x = 0; x < lite.width; ++x) {
            const uint8_t* p = lite.at(x, y);
            both.pixels[static_cast<size_t>(y) * both.width + standard.width + 8 + x] =
                static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
        }
    host::write_png(folder + "/" + name, both);
}

}  // namespace

TEST(overlays_drawn_as_standards_are) {
    Loaded loaded;
    REQUIRE(loaded.fonts.bold.loaded() && loaded.fonts.regular.loaded());
    std::string text;
    REQUIRE(host::read_text(check::fixture("overlays/index.json"), text));
    Value index;
    REQUIRE(json::parse(text, index));
    const char* sheets = std::getenv("LITE_OVERLAY_SHEETS");
    if (sheets) std::filesystem::create_directories(sheets);
    double worst_mean = 0, worst_far = 0;
    std::string worst_name;
    int same_size = 0;
    for (const auto& e : index.items()) {
        const std::string kind = e["kind"].string(), file = e["file"].string();
        const ov::Screen screen{e["screen"].is_array() ? static_cast<int>(e["screen"][0].number()) : 0,
                                e["screen"].is_array() ? static_cast<int>(e["screen"][1].number()) : 0};
        paint::Image lite;
        if (kind == "caption") {
            const auto pages = ov::caption_pages(loaded.fonts, e["text"].string(), screen, e["size"].string());
            const size_t page = static_cast<size_t>(e["page"].number());
            CHECK(pages.pictures.size() == static_cast<size_t>(e["pages"].number()));
            if (page >= pages.pictures.size()) continue;
            CHECK(std::abs(pages.shares[page] - e["share"].number()) < 1e-12);
            lite = pages.pictures[page];
        } else if (kind == "heard") {
            lite = ov::heard(loaded.fonts, e["text"].string(), screen);
        } else if (kind == "hint") {
            lite = ov::hint(loaded.fonts, e["text"].string(), screen);
        } else if (kind == "mic-off") {
            lite = ov::mic_off(screen);
        } else if (kind == "icon") {
            lite = ov::weather_icon(e["icon"].string(), static_cast<int>(e["size"].number()));
        } else if (kind == "clock") {
            std::optional<ov::Glance> glance;
            if (e["glance"].is_array()) glance = ov::Glance{e["glance"][0].string(), e["glance"][1].number()};
            lite = ov::clock(loaded.fonts, e["time"].string(), e["suffix"].string(), e["date"].string(), glance, screen);
        }
        host::Picture standard;
        REQUIRE(host::read_png(check::fixture("overlays/" + file), standard));
        const bool size_alike = lite.width == standard.width && lite.height == standard.height;
        if (!size_alike) std::printf("  %s: %dx%d, Standard's %dx%d\n", file.c_str(), lite.width, lite.height, standard.width, standard.height);
        CHECK(size_alike);
        if (!size_alike) continue;
        ++same_size;
        const Diff d = difference(lite, standard);
        // The glyphs' edges differ (hinted there, not here); boxes, shapes and places do not. Measured: at most 4.4 a
        // channel on average, and 5.8% of a picture's pixels (its text's edges) far off.
        CHECK(d.mean < 6.0 && d.far < 0.08);
        if (d.mean > worst_mean) worst_mean = d.mean, worst_name = file;
        worst_far = std::max(worst_far, d.far);
        if (sheets) sheet(sheets, file, lite, standard);
        if (std::getenv("LITE_OVERLAY_VERBOSE")) std::printf("  %-34s mean %.2f, far %.2f%%\n", file.c_str(), d.mean, 100 * d.far);
    }
    std::printf("  %d of %zu pictures the same size as Standard's; the most different: %s, %.2f a channel on average; at most "
                "%.2f%% of a picture's pixels far off\n",
                same_size, index.size(), worst_name.c_str(), worst_mean, 100 * worst_far);
}

namespace {

std::unique_ptr<Puppet> load_puppet(const std::string& path) {
    std::vector<uint8_t> bytes;
    std::string error;
    if (!host::read_file(path, bytes)) return nullptr;
    return Puppet::load(bytes, error);
}

Library library() {
    std::string text, error;
    Library lib;
    host::read_text(check::shared("stage/motions/library.json"), text);
    Library::parse(text, lib, error);
    return lib;
}

bool send(Stage& stage, const std::string& line, std::string* why = nullptr) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    if (!parse_command_line(line, at, out, error)) {
        if (why) *why = error;
        return false;
    }
    for (const auto& c : out) stage.handle(c);
    return true;
}

std::shared_ptr<OverlayPicture> picture_of(const paint::Image& im) {
    auto p = std::make_shared<OverlayPicture>();
    p->width = im.width;
    p->height = im.height;
    p->pixels = im.premultiplied();
    return p;
}

// A frame's pixels as the platform draws them: the background colour, then the pictures over it (the character
// left out, so what the overlays do is all that shows), whole or a strip of rows at a time.
std::vector<uint32_t> frame(const Stage& stage, int w, int h, int rows) {
    std::vector<uint32_t> px(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y0 = 0; y0 < h; y0 += rows) {
        Surface s{px.data() + static_cast<size_t>(y0) * static_cast<size_t>(w), w, std::min(rows, h - y0), w};
        clear(s, rgba(40, 60, 90));
        stage.overlays().draw(s, y0, w, h);
    }
    return px;
}

}  // namespace

TEST(overlays_on_the_stage_as_standards_are) {
    namespace o = overlay;
    // Standard's own cases (overlay.rs): where pictures sit, and fades that stop at their targets.
    CHECK(o::place(o::Anchor::Bottom, 600, 200, 720, 1280) == std::make_pair(60.0f, 1280.0f - 200 - 22));
    CHECK(o::place(o::Anchor::Top, 600, 100, 720, 1280) == std::make_pair(60.0f, 22.0f));
    CHECK(o::place(o::Anchor::TopRight, 96, 96, 720, 1280) == std::make_pair(720.0f - 96 - 22, 22.0f));
    CHECK(o::place(o::Anchor::Center, 100, 100, 720, 1280) == std::make_pair(310.0f, 590.0f));
    CHECK(o::parse_anchor("bottom") == o::Anchor::Bottom && !o::parse_anchor("left"));
    CHECK(o::parse_screen("off") == o::Screen::Off && !o::parse_screen("sleep"));
    for (const char* good : {"caption-12.png", "mic_off-1.png", "hint.png"}) CHECK(o::valid_name(good));
    for (const char* bad : {"../secrets.png", "/etc/x.png", "a/b.png", ".hidden.png", "caption.jpg", "x.png\n", ""}) CHECK(!o::valid_name(bad));
    CHECK(o::valid_slot("caption") && o::valid_slot("mic-off") && !o::valid_slot("Caption") && !o::valid_slot(""));

    auto puppet = load_puppet(check::fixture("fixture.lpup"));
    REQUIRE(puppet);
    Stage stage(*puppet, library());
    std::vector<std::string> events;
    stage.on_event = [&](const std::string& e) { events.push_back(e); };
    OverlayShelf shelf;
    // Without a shelf, nothing can be shown, and the stage says so.
    REQUIRE(send(stage, "{\"overlay\": {\"slot\": \"mic-off\", \"image\": \"mic-off-1.png\", \"anchor\": \"top_right\", \"layer\": 25}}"));
    CHECK(!events.empty() && events.back().find("cannot be shown") != std::string::npos);
    stage.shelf = &shelf;
    const int W = 1024, H = 600;
    const paint::Image sign = ov::mic_off({W, H});
    shelf.put("mic-off-1.png", picture_of(sign));
    REQUIRE(send(stage, "{\"overlay\": {\"slot\": \"mic-off\", \"image\": \"mic-off-1.png\", \"anchor\": \"top_right\", \"layer\": 25}}"));
    CHECK(stage.overlays().showing() == std::vector<std::string>{"mic-off"});
    stage.tick(0.09f);   // half way in
    const auto half = frame(stage, W, H, H);
    for (int i = 0; i < 3; ++i) stage.tick(0.05f);
    const auto full = frame(stage, W, H, H);
    // At the top right, with Standard's margin, drawn as Standard blends it: the picture over the background.
    const int m = 18, x0 = W - sign.width - m, y0 = m;
    const auto pre = sign.premultiplied();
    int exact = 0, total = 0;
    for (int y = 0; y < sign.height; ++y)
        for (int x = 0; x < sign.width; ++x) {
            const uint32_t src = pre[static_cast<size_t>(y) * sign.width + x], bg = rgba(40, 60, 90);
            const uint32_t a = src >> 24, inv = 255 - a;
            auto mix = [&](int sh) { return ((src >> sh) & 0xFF) + ((((bg >> sh) & 0xFF) * inv + 128) * 257 >> 16); };
            const uint32_t want = mix(0) | mix(8) << 8 | mix(16) << 16 | mix(24) << 24;
            exact += full[static_cast<size_t>(y0 + y) * W + x0 + x] == want;
            ++total;
        }
    CHECK(exact == total);
    CHECK(full[static_cast<size_t>(y0 - 1) * W + x0 + sign.width / 2] == rgba(40, 60, 90));   // nothing outside it
    const size_t middle = static_cast<size_t>(y0 + sign.height / 2) * W + x0 + sign.width / 2;
    CHECK(half[middle] != full[middle] && half[middle] != rgba(40, 60, 90));                // half faded in
    CHECK(frame(stage, W, H, 24) == full);                                                   // in strips, the same
    // Gone again: faded out, then nothing left.
    REQUIRE(send(stage, "{\"overlay\": {\"slot\": \"mic-off\", \"image\": null}}"));
    stage.tick(0.1f);
    CHECK(frame(stage, W, H, H)[middle] != rgba(40, 60, 90));
    stage.tick(0.1f);
    CHECK(stage.overlays().showing().empty() && frame(stage, W, H, H) == frame(Stage(*puppet, library()), W, H, H));

    // The screen at night: dimmed under a veil (the character still moving), then dark (the character still).
    events.clear();
    REQUIRE(send(stage, "{\"screen\": \"dim\"}"));
    CHECK(events == std::vector<std::string>{"{\"event\":\"screen\",\"screen\":\"dim\"}"});
    for (int i = 0; i < 9; ++i) stage.tick(0.1f);
    const uint32_t dimmed = frame(stage, W, H, H)[0];
    CHECK(std::abs(static_cast<int>(dimmed & 0xFF) - static_cast<int>(std::lround(40 * (1 - o::kDimVeil)))) <= 1);
    CHECK(!stage.dark());
    REQUIRE(send(stage, "{\"screen\": \"off\"}"));
    for (int i = 0; i < 4; ++i) stage.tick(0.1f);
    CHECK(stage.dark() && (frame(stage, W, H, H)[0] & 0xFFFFFF) == 0);
    const std::vector<Vec2> before(stage.values().begin(), stage.values().end());
    for (int i = 0; i < 10; ++i) stage.tick(0.1f);
    bool still = stage.values().size() == before.size();
    for (size_t i = 0; still && i < before.size(); ++i) still = stage.values()[i].x == before[i].x && stage.values()[i].y == before[i].y;
    CHECK(still);   // nothing moved while dark
    // A picture from layer 80 up shows over the dark (a clock at night), at full strength.
    const paint::Image glow = ov::mic_off({W, H});
    shelf.put("night-1.png", picture_of(glow));
    REQUIRE(send(stage, "{\"overlay\": {\"slot\": \"clock\", \"image\": \"night-1.png\", \"anchor\": \"top_right\", \"layer\": 85}}"));
    for (int i = 0; i < 3; ++i) stage.tick(0.1f);
    const uint32_t centre = pre[static_cast<size_t>(sign.height / 2) * sign.width + sign.width / 2];
    CHECK((frame(stage, W, H, H)[middle] & 0xFFFFFF) == (centre & 0xFFFFFF));   // over black: its own colour
    // Waking: lit again in a quarter of a second.
    REQUIRE(send(stage, "{\"screen\": \"on\"}"));
    for (int i = 0; i < 3; ++i) stage.tick(0.1f);
    CHECK(!stage.dark() && frame(stage, W, H, H)[0] == rgba(40, 60, 90));

    // Refused, in Standard's words; and a picture never left on the shelf.
    std::string why;
    CHECK(!send(stage, "{\"overlay\": {\"slot\": \"Caption\"}}", &why) && why == "\"overlay\" needs a \"slot\": lower-case letters, digits and dashes");
    CHECK(!send(stage, "{\"overlay\": {\"slot\": \"caption\", \"image\": \"../x.png\"}}", &why) &&
          why == "an overlay's \"image\" is the name of a .png file in the overlay folder");
    CHECK(!send(stage, "{\"overlay\": {\"slot\": \"caption\", \"anchor\": \"left\"}}", &why) &&
          why == "\"anchor\" is top, bottom, center, top_left, top_right, bottom_left or bottom_right");
    CHECK(!send(stage, "{\"overlay\": {\"slot\": \"caption\", \"layer\": 101}}", &why) && why == "an overlay's \"layer\" is a whole number from -100 to 100");
    CHECK(!send(stage, "{\"overlay\": {\"slot\": \"caption\", \"scrim\": 0.9}}", &why) && why == "an overlay's \"scrim\" is from 0 to 0.85");
    CHECK(!send(stage, "{\"screen\": \"sleep\"}", &why) && why == "\"screen\" is on, dim or off");
    events.clear();
    REQUIRE(send(stage, "{\"overlay\": {\"slot\": \"caption\", \"image\": \"never-left.png\"}}"));
    CHECK(events.size() == 1 && events[0].find("no picture named never-left.png") != std::string::npos);
}

TEST(overlays_shown_and_timed_as_standards_are) {
    Loaded loaded;
    OverlayShelf shelf;
    std::mutex mutex;
    std::vector<std::string> sent;
    std::vector<bool> changes;
    std::atomic<double> t{1000.0};
    ov::Manager shown(loaded.fonts, shelf, [&](const std::string& line) {
        std::lock_guard lock(mutex);
        sent.push_back(line);
        return true;
    }, [] { return ov::Screen{1024, 600}; });
    shown.set_time([&] { return t.load(); });
    shown.set_on_caption_change([&](bool on) {
        std::lock_guard lock(mutex);
        changes.push_back(on);
    });
    auto lines = [&] {
        std::lock_guard lock(mutex);
        return sent;
    };
    auto at = [&](double later) {
        t = t.load() + later;
        shown.poke();
        shown.wait();
    };
    // A long sentence: its first page at once; the next when its share of the sentence has been said (at 14
    // characters a second); gone three seconds after the character stops talking.
    const std::string text = "I was thinking about what you said yesterday, about the garden and the old apple tree by the fence. "
                             "Shall we plan where the new beds go this weekend, before the rain comes back on Monday?";
    const auto pages = ov::caption_pages(loaded.fonts, text, {1024, 600});
    REQUIRE(pages.pictures.size() == 2);
    shown.caption(text);
    CHECK(shown.shown("caption"));   // known at once, as on Standard
    shown.wait();
    REQUIRE(lines().size() == 1);
    CHECK(lines()[0] == "{\"overlay\":{\"slot\":\"caption\",\"image\":\"caption-1.png\",\"anchor\":\"bottom\",\"layer\":20}}");
    const auto first = shelf.take("caption-1.png");
    REQUIRE(first);
    CHECK(first->width == pages.pictures[0].width && first->height == pages.pictures[0].height && first->pixels == pages.pictures[0].premultiplied());
    const double turn = pages.shares[0] * static_cast<double>(text.size()) / ov::kCharsPerSecond;
    at(turn - 0.01);
    CHECK(lines().size() == 1);
    at(0.02);
    REQUIRE(lines().size() == 2);
    CHECK(lines()[1].find("\"image\":\"caption-2.png\"") != std::string::npos && shelf.take("caption-2.png"));
    shown.caption_done();
    at(ov::kCaptionLinger - 0.1);
    CHECK(lines().size() == 2 && shown.shown("caption"));
    at(0.2);
    CHECK(lines().back() == "{\"overlay\":{\"slot\":\"caption\",\"image\":null}}" && !shown.shown("caption"));
    {
        std::lock_guard lock(mutex);
        CHECK((changes == std::vector<bool>{true, false}));
    }
    // A hint for two seconds; what it heard, kept by a newer one though it was about to go; the microphone sign; the
    // clock (no layer: 0).
    shown.hint("Microphone off", 2.0);
    shown.wait();
    CHECK(lines().back().find("\"slot\":\"hint\",\"image\":\"hint-3.png\",\"anchor\":\"center\",\"layer\":50") != std::string::npos);
    at(2.1);
    CHECK(lines().back() == "{\"overlay\":{\"slot\":\"hint\",\"image\":null}}" && !shown.shown("hint"));
    shown.heard("What time is it?");
    shown.caption_done();   // it goes in three seconds...
    at(2.0);
    shown.heard("And the weather?");   // ...unless it hears more
    at(2.0);
    CHECK(shown.shown("heard"));
    shown.microphone(true);
    shown.wait();
    CHECK(lines().back().find("\"slot\":\"mic-off\",\"image\":\"mic-off-6.png\",\"anchor\":\"top_right\",\"layer\":25") != std::string::npos);
    shown.microphone(false);
    shown.clock("7:05", "am", "Wed 9 Dec", ov::Glance{"partly", 21});
    shown.wait();
    const auto l = lines();
    CHECK(l[l.size() - 2] == "{\"overlay\":{\"slot\":\"mic-off\",\"image\":null}}");
    CHECK(l.back() == "{\"overlay\":{\"slot\":\"clock\",\"image\":\"clock-7.png\",\"anchor\":\"top_left\"}}");
    shown.clear();
    shown.wait();
    CHECK(!shown.shown("clock") && !shown.shown("heard"));
}

