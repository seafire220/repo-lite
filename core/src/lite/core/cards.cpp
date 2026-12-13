#include "lite/core/cards.hpp"

#include <algorithm>
#include <sstream>

#include "lite/core/qr.hpp"

namespace lite::core::cards {

namespace {

constexpr paint::Colour kBackground{22, 22, 28, 255};
constexpr paint::Colour kText{236, 236, 240, 255};
constexpr paint::Colour kAccent{142, 165, 255, 255};
constexpr paint::Colour kWhite{255, 255, 255, 255};

// Standard's _wrap: words onto lines no wider than `width`; a word too long for a line has one to itself, unbroken.
std::vector<std::string> wrap(const paint::Font& font, double size, std::string_view text, double width) {
    std::vector<std::string> lines;
    std::string line;
    std::istringstream words{std::string(text)};
    for (std::string word; words >> word;) {
        const std::string trial = line.empty() ? word : line + " " + word;
        if (font.length(trial, size) <= width || line.empty()) {
            line = trial;
        } else {
            lines.push_back(line);
            line = word;
        }
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

// Python's str.lstrip("> "): every ">" and space at the start.
std::string_view without_mark(std::string_view text) {
    while (!text.empty() && (text.front() == '>' || text.front() == ' ')) text.remove_prefix(1);
    return text;
}

// The QR code as Standard's qr_code draws it (eight pixels a module, two modules of quiet zone, black on white),
// made `side` pixels square with Pillow's nearest-pixel resize, and laid over the card at (x, y).
void draw_qr(paint::Image& im, const QrModules& code, int side, int x0, int y0) {
    const int source = (code.size + 4) * 8;
    std::vector<int> from(static_cast<size_t>(side));
    double at = static_cast<double>(source) / side * 0.5;   // as Pillow steps: from half a step, adding one each time
    for (int i = 0; i < side; ++i, at += static_cast<double>(source) / side) from[static_cast<size_t>(i)] = static_cast<int>(at);
    for (int y = 0; y < side; ++y) {
        const int my = from[static_cast<size_t>(y)] / 8 - 2;
        if (y0 + y < 0 || y0 + y >= im.height) continue;
        for (int x = 0; x < side; ++x) {
            if (x0 + x < 0 || x0 + x >= im.width) continue;
            const int mx = from[static_cast<size_t>(x)] / 8 - 2;
            const bool dark = mx >= 0 && my >= 0 && mx < code.size && my < code.size && code.at(mx, my);
            uint8_t* p = im.at(x0 + x, y0 + y);
            const uint8_t v = dark ? 0 : 255;
            p[0] = p[1] = p[2] = v;
            p[3] = 255;
        }
    }
}

struct Layout {
    double scale = 1;   // of Standard's type, spacing and margin
    int margin = 56, text_width = 0, top = 0;
};

// How tall the card's text stands at a scale (from its top), wrapped to `width`.
int text_height(const paint::Font& font, const Card& card, double s, int width) {
    int y = static_cast<int>(wrap(font, std::round(64 * s), card.title, width).size()) * static_cast<int>(std::lround(80 * s));
    y += static_cast<int>(std::lround(30 * s));
    for (const std::string& text : card.lines) {
        const bool big = !text.empty() && text.front() == '>';
        const auto lines = wrap(font, std::round((big ? 42 : 34) * s), without_mark(text), width);
        y += static_cast<int>(lines.size()) * static_cast<int>(std::lround((big ? 56 : 46) * s)) + static_cast<int>(std::lround(24 * s));
    }
    return y;
}

}  // namespace

std::string wifi_qr(std::string_view ssid, std::string_view password) {
    auto esc = [](std::string_view v) {
        std::string out;
        for (char c : v) {
            if (c == '\\' || c == ';' || c == ',' || c == ':' || c == '"') out += '\\';
            out += c;
        }
        return out;
    };
    return "WIFI:T:WPA;S:" + esc(ssid) + ";P:" + esc(password) + ";;";
}

Card setup_card(std::string_view address) {
    if (address.empty() || !(address.front() >= '0' && address.front() <= '9'))
        return {"Hello!", {"I'm starting up. In a moment this screen shows how to set me up from your phone."}, ""};
    const std::string url = "http://" + std::string(address);
    return {"Hello!",
            {"To set me up, scan this code or open this address on a phone or computer on the same Wi-Fi:", "> " + url,
             "There you add your AI service keys and a character."},
            url};
}

Card hotspot_card(std::string_view ssid, std::string_view password) {
    return {"Set up Wi-Fi",
            {"Scan this code with your phone to join my setup network, or join it by hand:", "> " + std::string(ssid), "Password:",
             "> " + std::string(password), "Then open http://" + std::string(kHotspotAddress) + " and choose your home Wi-Fi."},
            wifi_qr(ssid, password)};
}

Card message_card(std::string_view title, std::string_view text) { return {std::string(title), {std::string(text)}, ""}; }

paint::Image picture(const paint::Font& regular, const Card& card, overlays::Screen screen) {
    const int w = screen.width, h = screen.height;
    paint::Image image(w, h, kBackground);
    const QrModules code = card.qr.empty() ? QrModules{} : qr_modules(card.qr);
    const bool upright = h >= w;
    // Upright, Standard's own layout, at Standard's sizes. On its side: the QR code on the right, the text beside it
    // from nearer the top, smaller (in steps of a twentieth) until it fits.
    Layout l;
    int side = 0;
    if (upright) {
        l.text_width = w - 2 * l.margin;
        l.top = static_cast<int>(h * 0.18);
    } else {
        side = code.size ? std::min(h - 2 * l.margin, 360) : 0;
        l.top = static_cast<int>(h * 0.1);
        for (l.scale = 1.0; l.scale > 0.4; l.scale -= 0.05) {
            l.margin = static_cast<int>(std::lround(56 * l.scale));
            l.text_width = w - 2 * l.margin - (side ? side + l.margin : 0);
            if (l.top + text_height(regular, card, l.scale, l.text_width) <= h - l.margin) break;
        }
    }
    const double s = l.scale;
    auto px = [&](double v) { return static_cast<int>(std::lround(v * s)); };
    const double title_size = std::round(64 * s), body_size = std::round(34 * s), big_size = std::round(42 * s);
    int y = l.top;
    for (const std::string& line : wrap(regular, title_size, card.title, l.text_width)) {
        regular.draw(image, l.margin, y, line, title_size, kAccent);
        y += px(80);
    }
    y += px(30);
    for (const std::string& text : card.lines) {
        const bool big = !text.empty() && text.front() == '>';
        const double size = big ? big_size : body_size;
        for (const std::string& line : wrap(regular, size, without_mark(text), l.text_width)) {
            regular.draw(image, l.margin, y, line, size, big ? kWhite : kText);
            y += px(big ? 56 : 46);
        }
        y += px(24);
    }
    if (code.size) {
        if (upright) {
            side = std::min({w - 2 * l.margin, std::max(160, h - y - 60), 360});
            draw_qr(image, code, side, (w - side) / 2, y + 10);
        } else {
            draw_qr(image, code, side, w - l.margin - side, (h - side) / 2);
        }
    }
    return image;
}

}  // namespace lite::core::cards
