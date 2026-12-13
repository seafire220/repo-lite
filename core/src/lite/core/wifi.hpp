// Wi-Fi as Standard's device keeps it (the main project's core/companion/network.py and device.py's network_watch and
// join_wifi): the owner's home network joined from the settings page, and, while there is none, a setup hotspot of the
// device's own, its name and password shown on the screen (cards.hpp). The board's Wi-Fi (its ESP32-C6, through
// ESP-IDF's Wi-Fi) is handed to the device as a Wifi; the tests use a stand-in, and a computer has none.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lite::core {

struct WifiNetwork {
    std::string ssid;
    int signal = 0;   // 0 to 100
    bool secure = false;
};

class Wifi {
public:
    virtual ~Wifi() = default;
    virtual bool connected() = 0;
    // The device's address on the home network ("" when it has none).
    virtual std::string address() = 0;
    // The networks in reach, as the radio finds them (best_networks sorts them); false, with why, when it cannot look.
    virtual bool scan(std::vector<WifiNetwork>& found, std::string& why) = 0;
    // Join a network and keep it for next time; true once connected, false with why (the network said no, or none
    // answered in time).
    virtual bool connect(const std::string& ssid, const std::string& password, std::string& why) = 0;
    // The networks joined before (not the setup hotspot).
    virtual std::vector<std::string> saved_networks() = 0;
    virtual bool open_hotspot(const std::string& ssid, const std::string& password, std::string& why) = 0;
    virtual void close_hotspot() = 0;
    // Forget every saved network (a setup reset).
    virtual void forget() = 0;
};

// Standard's list: each name once, at its strongest, the strongest first (in the order found, when as strong).
std::vector<WifiNetwork> best_networks(const std::vector<WifiNetwork>& scanned);
// Standard's checks before joining, in its words: a name of 1 to 32 characters, a password (if any) of 8 to 63.
bool wifi_join_allowed(std::string_view ssid, std::string_view password, std::string& why);
// The setup hotspot's name ("Companion-" and the last four of the device's serial, in capitals: "0000" without one)
// and a new password (eight digits from 2 to 9, as Standard's).
std::string hotspot_name(std::string_view serial);
std::string hotspot_password();

}  // namespace lite::core
