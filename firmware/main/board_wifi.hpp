// The board's Wi-Fi for the device (core/src/lite/core/wifi.hpp): ESP-IDF's Wi-Fi, which this board's ESP32-P4 does
// through its ESP32-C6 (esp_wifi_remote and ESP-Hosted, over SDIO). The network joined is kept in the chip's flash
// (never in a backup); the setup hotspot sits at Standard's address, 10.42.0.1; and the clock is set from the internet
// (SNTP) once a network answers.
#pragma once

#include <string>
#include <vector>

#include "lite/core/wifi.hpp"

namespace lite::firmware {

class BoardWifi final : public core::Wifi {
public:
    // Starts Wi-Fi, and joins the network kept from before, if there is one. False (and why) if the radio did not start.
    bool start(std::string& why);
    // The board's serial: its factory MAC address, in hex.
    static std::string serial();

    bool connected() override;
    std::string address() override;
    bool scan(std::vector<core::WifiNetwork>& found, std::string& why) override;
    bool connect(const std::string& ssid, const std::string& password, std::string& why) override;
    std::vector<std::string> saved_networks() override;
    bool open_hotspot(const std::string& ssid, const std::string& password, std::string& why) override;
    void close_hotspot() override;
    void forget() override;
};

}  // namespace lite::firmware
