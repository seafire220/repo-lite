#include "board_wifi.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "lwip/ip4_addr.h"

namespace lite::firmware {

namespace {

const char* TAG = "wifi";
constexpr EventBits_t kGotAddress = 1, kFailed = 2;
constexpr int kJoinSeconds = 20;   // how long a join may take

EventGroupHandle_t events = nullptr;
esp_netif_t* station = nullptr;
esp_netif_t* access_point = nullptr;
std::atomic<bool> joining{false}, has_address{false}, clock_started{false};
std::atomic<int> last_reason{0};
std::mutex mutex;   // one change of mode or network at a time

void on_event(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        wifi_config_t kept{};
        if (esp_wifi_get_config(WIFI_IF_STA, &kept) == ESP_OK && kept.sta.ssid[0]) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        has_address = false;
        const auto* d = static_cast<const wifi_event_sta_disconnected_t*>(data);
        last_reason = d ? d->reason : 0;
        if (joining) {
            xEventGroupSetBits(events, kFailed);   // the join waiting on it says why
        } else {
            esp_wifi_connect();   // a network kept from before: keep trying it (the router may still be starting)
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        has_address = true;
        xEventGroupSetBits(events, kGotAddress);
        if (!clock_started.exchange(true)) {
            // The clock from the internet (the live camera's certificate and the day's alarms need it).
            esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            esp_netif_sntp_init(&sntp);
        }
    }
}

// What a refusal means, in the owner's words.
std::string why_failed(int reason, const std::string& ssid) {
    switch (reason) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
            return "no network called " + ssid + " answered";
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_MIC_FAILURE:
            return "the password was not accepted";
        default:
            return "the network did not let the device join (reason " + std::to_string(reason) + ")";
    }
}

void copy(uint8_t* to, size_t size, const std::string& from) {
    std::memset(to, 0, size);
    std::memcpy(to, from.data(), std::min(size, from.size()));
}

}  // namespace

std::string BoardWifi::serial() {
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_BASE);
    char text[13];
    std::snprintf(text, sizeof text, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return text;
}

bool BoardWifi::start(std::string& why) {
    events = xEventGroupCreate();
    esp_err_t e = esp_netif_init();
    if (e == ESP_OK) e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return why = std::string("the network stack did not start: ") + esp_err_to_name(e), false;
    station = esp_netif_create_default_wifi_sta();
    access_point = esp_netif_create_default_wifi_ap();
    // The setup hotspot at Standard's address (its NetworkManager hotspot's), which the card on the screen gives.
    esp_netif_ip_info_t ip{};
    IP4_ADDR(&ip.ip, 10, 42, 0, 1);
    IP4_ADDR(&ip.gw, 10, 42, 0, 1);
    IP4_ADDR(&ip.netmask, 255, 255, 255, 0);
    esp_netif_dhcps_stop(access_point);
    esp_netif_set_ip_info(access_point, &ip);
    esp_netif_dhcps_start(access_point);
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if ((e = esp_wifi_init(&config)) != ESP_OK) return why = std::string("the Wi-Fi chip did not start: ") + esp_err_to_name(e), false;
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);   // the network joined, kept for next time (in the chip's flash)
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr, nullptr);
    esp_wifi_set_mode(WIFI_MODE_STA);
    if ((e = esp_wifi_start()) != ESP_OK) return why = std::string("Wi-Fi did not start: ") + esp_err_to_name(e), false;
    ESP_LOGI(TAG, "started");
    return true;
}

bool BoardWifi::connected() { return has_address.load(); }

std::string BoardWifi::address() {
    esp_netif_ip_info_t ip{};
    if (!has_address || !station || esp_netif_get_ip_info(station, &ip) != ESP_OK) return "";
    char text[16];
    std::snprintf(text, sizeof text, IPSTR, IP2STR(&ip.ip));
    return text;
}

bool BoardWifi::scan(std::vector<core::WifiNetwork>& found, std::string& why) {
    std::lock_guard lock(mutex);
    found.clear();
    if (const esp_err_t e = esp_wifi_scan_start(nullptr, true); e != ESP_OK)
        return why = std::string("could not look for networks: ") + esp_err_to_name(e), false;
    uint16_t count = 0;
    esp_wifi_scan_get_ap_num(&count);
    std::vector<wifi_ap_record_t> records(count);
    if (count && esp_wifi_scan_get_ap_records(&count, records.data()) != ESP_OK) return why = "could not read the networks found", false;
    for (uint16_t i = 0; i < count; ++i) {
        const auto& r = records[i];
        core::WifiNetwork n;
        n.ssid.assign(reinterpret_cast<const char*>(r.ssid), strnlen(reinterpret_cast<const char*>(r.ssid), sizeof r.ssid));
        n.signal = std::clamp(2 * (r.rssi + 100), 0, 100);   // as NetworkManager puts dBm into a share
        n.secure = r.authmode != WIFI_AUTH_OPEN;
        found.push_back(std::move(n));
    }
    return true;
}

bool BoardWifi::connect(const std::string& ssid, const std::string& password, std::string& why) {
    std::lock_guard lock(mutex);
    wifi_config_t c{};
    copy(c.sta.ssid, sizeof c.sta.ssid, ssid);
    copy(c.sta.password, sizeof c.sta.password, password);
    c.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    c.sta.pmf_cfg.capable = true;
    joining = true;
    xEventGroupClearBits(events, kGotAddress | kFailed);
    esp_wifi_disconnect();
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &c);
    if (e == ESP_OK) e = esp_wifi_connect();
    if (e != ESP_OK) {
        joining = false;
        return why = std::string("could not join: ") + esp_err_to_name(e), false;
    }
    const EventBits_t got = xEventGroupWaitBits(events, kGotAddress | kFailed, pdTRUE, pdFALSE, pdMS_TO_TICKS(kJoinSeconds * 1000));
    joining = false;
    if (got & kGotAddress) return true;
    why = got & kFailed ? why_failed(last_reason, ssid) : "no answer from " + ssid + " in time";
    esp_wifi_connect();   // back to trying whatever is kept
    return false;
}

std::vector<std::string> BoardWifi::saved_networks() {
    wifi_config_t kept{};
    if (esp_wifi_get_config(WIFI_IF_STA, &kept) != ESP_OK || !kept.sta.ssid[0]) return {};
    return {std::string(reinterpret_cast<const char*>(kept.sta.ssid), strnlen(reinterpret_cast<const char*>(kept.sta.ssid), sizeof kept.sta.ssid))};
}

bool BoardWifi::open_hotspot(const std::string& ssid, const std::string& password, std::string& why) {
    std::lock_guard lock(mutex);
    wifi_config_t c{};
    copy(c.ap.ssid, sizeof c.ap.ssid, ssid);
    c.ap.ssid_len = static_cast<uint8_t>(std::min<size_t>(ssid.size(), sizeof c.ap.ssid));
    copy(c.ap.password, sizeof c.ap.password, password);
    c.ap.authmode = WIFI_AUTH_WPA2_PSK;
    c.ap.max_connection = 4;
    c.ap.channel = 6;
    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_APSTA);   // the station keeps trying the network kept, meanwhile
    if (e == ESP_OK) e = esp_wifi_set_config(WIFI_IF_AP, &c);
    if (e != ESP_OK) return why = std::string("the hotspot did not open: ") + esp_err_to_name(e), false;
    ESP_LOGI(TAG, "setup hotspot %s open", ssid.c_str());
    return true;
}

void BoardWifi::close_hotspot() {
    std::lock_guard lock(mutex);
    esp_wifi_set_mode(WIFI_MODE_STA);
}

void BoardWifi::forget() {
    std::lock_guard lock(mutex);
    wifi_config_t none{};
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &none);
}

}  // namespace lite::firmware
