// The pictures shown over the character (core/src/lite/core/overlays.*, drawn with stage/src/lite/paint.*), against
// Standard's own (fixtures/overlays/, recorded by tools/record_standard/record_overlays.py from the main project's
// overlays.py with the same fonts): each the same size, its captions' pages and shares the same, and its pixels alike
// but for the glyphs' edges (FreeType hints the fonts' outlines to the pixels; stb_truetype draws them as they are).
// With LITE_OVERLAY_SHEETS set to a folder, each pair is written there side by side, Standard's on the left.
#include <cmath>
#include <cstdlib>
#include <filesystem>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/overlays.hpp"
#include "lite/json.hpp"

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
