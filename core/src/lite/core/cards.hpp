// Messages on the device's screen in place of the character, such as how to set it up (the main project's
// core/companion/screen.py, ported): a title, lines of text (those to type shown larger) and a QR code under them, on
// Standard's dark background in its colours and DejaVu Sans. On a screen held upright each is drawn exactly as Standard
// draws it, checked against Standard's own pictures (tests/test_cards.cpp, fixtures/cards/); on Lite's screen held
// on its side, where Standard's upright layout does not fit, the text stands on the left and the QR code on the right,
// the type made smaller if the lines need it.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "lite/core/overlays.hpp"
#include "lite/paint.hpp"

namespace lite::core::cards {

struct Card {
    std::string title;
    std::vector<std::string> lines;   // a line starting with ">" is shown larger, as something to type
    std::string qr;                   // "" for none
};

// Standard's cards. The welcome card: before the device has an address, that it is starting; then how to reach the
// settings page (with the address as a QR code).
Card setup_card(std::string_view address = "");
// While it waits to be put on Wi-Fi: its own setup network's name and password (and a QR code a phone camera joins it
// with), and the address of the settings page there. Lite has no USB network yet, so Standard's line about one is not
// on Lite's card.
Card hotspot_card(std::string_view ssid, std::string_view password);
Card message_card(std::string_view title, std::string_view text);
// The standard Wi-Fi QR text, which phone cameras offer to join.
std::string wifi_qr(std::string_view ssid, std::string_view password);
// The setup network's address (Standard's NetworkManager hotspot's, which the board's hotspot takes too).
inline constexpr const char* kHotspotAddress = "10.42.0.1";

// The card as a picture of the screen's size (`regular`: DejaVu Sans).
paint::Image picture(const paint::Font& regular, const Card& card, overlays::Screen screen);

}  // namespace lite::core::cards
