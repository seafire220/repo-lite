#include "lite/core/wifi.hpp"

#include <algorithm>
#include <random>

#include "lite/core/speech_text.hpp"

namespace lite::core {

std::vector<WifiNetwork> best_networks(const std::vector<WifiNetwork>& scanned) {
    std::vector<WifiNetwork> best;   // first-found order, as Standard's dict keeps it
    for (const WifiNetwork& n : scanned) {
        if (n.ssid.empty()) continue;
        auto it = std::find_if(best.begin(), best.end(), [&](const WifiNetwork& b) { return b.ssid == n.ssid; });
        if (it == best.end()) best.push_back(n);
        else if (it->signal < n.signal) *it = n;
    }
    std::stable_sort(best.begin(), best.end(), [](const WifiNetwork& a, const WifiNetwork& b) { return a.signal > b.signal; });
    return best;
}

bool wifi_join_allowed(std::string_view ssid, std::string_view password, std::string& why) {
    const size_t name = to_u32(ssid).size(), secret = to_u32(password).size();   // Python counts characters
    if (!name || name > 32) return why = "a Wi-Fi name is 1 to 32 characters", false;
    if (secret && (secret < 8 || secret > 63)) return why = "a Wi-Fi password is 8 to 63 characters", false;
    return true;
}

std::string hotspot_name(std::string_view serial) {
    std::string suffix(serial.size() > 4 ? serial.substr(serial.size() - 4) : serial);
    for (char& c : suffix) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return "Companion-" + (suffix.empty() ? std::string("0000") : suffix);
}

std::string hotspot_password() {
    std::random_device device;
    std::uniform_int_distribution<int> digit(2, 9);
    std::string out;
    for (int i = 0; i < 8; ++i) out += static_cast<char>('0' + digit(device));
    return out;
}

}  // namespace lite::core
