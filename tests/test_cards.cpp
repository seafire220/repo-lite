// The messages on the screen in place of the character (core/src/lite/core/cards.*), against Standard's own
// (fixtures/cards/, recorded from its screen.py by tools/record_standard/record_cards.py): what each says, the QR
// codes module for module (the Python qrcode package's choice of mask), and the pictures, upright at Standard's size
// and on Lite's screen; and on Lite's screen on its side, where Standard's layout does not fit, that all of it shows.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/cards.hpp"
#include "lite/core/qr.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using lite::json::Value;

namespace {

Value index_json() {
    std::string text;
    Value v;
    if (host::read_text(check::fixture("cards/index.json"), text)) json::parse(text, v);
    return v;
}

struct Font {
    std::vector<uint8_t> bytes;
    paint::Font font;
    Font() {
        host::read_file(check::fixture("../third_party/dejavu/DejaVuSans.ttf"), bytes);
        font.load(bytes);
    }
};

cards::Card lite_card(const std::string& name, const Value& kept) {
    if (name == "setup") return cards::setup_card();
    if (name == "setup-address") return cards::setup_card("192.168.1.20");
    if (name == "hotspot") return cards::hotspot_card("Companion-1A2B", "23456789");
    return cards::message_card(kept["title"].string(), kept["lines"][0].string());
}

host::Picture as_picture(const paint::Image& im) {
    host::Picture p;
    p.width = im.width;
    p.height = im.height;
    for (int y = 0; y < im.height; ++y)
        for (int x = 0; x < im.width; ++x) {
            const uint8_t* c = im.at(x, y);
            p.pixels.push_back(c[0] | c[1] << 8 | c[2] << 16 | static_cast<uint32_t>(c[3]) << 24);
        }
    return p;
}

}  // namespace

TEST(cards_qr_codes_are_standards_module_for_module) {
    const Value index = index_json();
    REQUIRE(index["qr"].size() >= 5);
    for (const auto& item : index["qr"].items()) {
        const QrModules m = qr_modules(item["text"].string());
        const auto& rows = item["modules"];
        CHECK(m.size == static_cast<int>(rows.size()));
        if (m.size != static_cast<int>(rows.size())) continue;
        int wrong = 0;
        for (int y = 0; y < m.size; ++y)
            for (int x = 0; x < m.size; ++x) wrong += m.at(x, y) != (rows[static_cast<size_t>(y)].string()[static_cast<size_t>(x)] == '1');
        if (wrong) std::printf("  %s: %d modules differ\n", item["text"].string().c_str(), wrong);
        CHECK(wrong == 0);
    }
    CHECK(qr_modules(std::string(3000, 'x')).size == 0);   // too long for any QR code
}

TEST(cards_say_what_standards_say) {
    const Value index = index_json();
    REQUIRE(index["cards"].size() == 4);
    for (const auto& kept : index["cards"].items()) {
        const cards::Card card = lite_card(kept["name"].string(), kept);
        std::vector<std::string> lines;
        for (const auto& l : kept["lines"].items())
            if (l.string().find("USB-C") == std::string::npos) lines.push_back(l.string());   // no USB network on Lite yet
        CHECK(card.title == kept["title"].string());
        CHECK(card.lines == lines);
        CHECK(card.qr == kept["qr"].string());
    }
    CHECK(cards::wifi_qr("My;Home:Net", "pass,word\\1") == "WIFI:T:WPA;S:My\\;Home\\:Net;P:pass\\,word\\\\1;;");
}

TEST(cards_are_drawn_as_standard_draws_them) {
    const Value index = index_json();
    Font f;
    REQUIRE(f.font.loaded());
    REQUIRE(index["pictures"].size() == 8);
    const char* sheets = std::getenv("LITE_CARD_SHEETS");
    for (const auto& item : index["pictures"].items()) {
        const std::string file = item["file"].string();
        const cards::Card card = lite_card(item["card"].string(), index["cards"][static_cast<size_t>(
                                               item["card"].string() == "message" ? 3 : 0)]);
        const overlays::Screen screen{static_cast<int>(item["screen"][0].number()), static_cast<int>(item["screen"][1].number())};
        const paint::Image lite = cards::picture(f.font, card, screen);
        host::Picture standard;
        REQUIRE(host::read_png(check::fixture("cards/" + file), standard));
        REQUIRE(lite.width == standard.width && lite.height == standard.height);
        const host::Picture mine = as_picture(lite);
        const host::Difference d = host::compare(mine, standard, 40);
        // The glyphs' edges differ (hinted there, not here); the background, places, sizes and the QR code do not.
        std::printf("  %-28s mean %.2f, %.2f%% of pixels far off\n", file.c_str(), d.mean, 100 * d.far_share);
        CHECK(d.mean < 2.0 && d.far_share < 0.02);
        if (!card.qr.empty()) {
            // The QR code, pixel for pixel: where it is, its size and every module. Only its dark modules are pure
            // black on a card, so their box is the code (less its quiet zone).
            int x0 = standard.width, y0 = standard.height, x1 = -1, y1 = -1;
            for (int y = 0; y < standard.height; ++y)
                for (int x = 0; x < standard.width; ++x)
                    if ((standard.pixels[static_cast<size_t>(y * standard.width + x)] & 0xFFFFFF) == 0)
                        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            REQUIRE(x1 - x0 > 120 && y1 - y0 > 120);
            int qr_wrong = 0;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const size_t i = static_cast<size_t>(y * standard.width + x);
                    qr_wrong += mine.pixels[i] != standard.pixels[i];
                }
            CHECK(qr_wrong == 0);
        }
        if (sheets) host::write_png(std::string(sheets) + "/" + file, mine);
    }
}

TEST(cards_on_lites_screen_on_its_side_show_everything) {
    Font f;
    REQUIRE(f.font.loaded());
    for (const cards::Card& card : {cards::hotspot_card("Companion-1A2B", "23456789"), cards::setup_card("192.168.100.200"),
                                    cards::setup_card(), cards::message_card("Joining Wi-Fi", "Connecting to Home…")}) {
        const paint::Image im = cards::picture(f.font, card, {1024, 600});
        REQUIRE(im.width == 1024 && im.height == 600);
        // Nothing but the background along the edges: the text and the code are all on the screen.
        int on_edges = 0;
        for (int x = 0; x < im.width; ++x)
            for (int y : {0, 1, im.height - 2, im.height - 1}) on_edges += im.at(x, y)[0] != 22;
        for (int y = 0; y < im.height; ++y)
            for (int x : {0, 1, im.width - 2, im.width - 1}) on_edges += im.at(x, y)[0] != 22;
        CHECK(on_edges == 0);
        // The QR code whole, on the right: its quiet zone's white all round.
        if (!card.qr.empty()) {
            int white_rows = 0;
            for (int y = 0; y < im.height; ++y) white_rows += im.at(im.width - 60, y)[0] == 255;
            CHECK(white_rows > 200);
        }
        if (const char* sheets = std::getenv("LITE_CARD_SHEETS"))
            host::write_png(std::string(sheets) + "/side-" + card.title.substr(0, 5) + "-" + std::to_string(card.lines.size()) + ".png",
                            as_picture(im));
    }
}
