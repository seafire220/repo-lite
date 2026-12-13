#include "board_secrets.hpp"

#include <vector>

#include "esp_log.h"
#include "lite/json.hpp"
#include "nvs.h"
#include "nvs_flash.h"

namespace lite::firmware {

namespace {

const char* TAG = "keys";
constexpr const char* kSpace = "lite";
constexpr const char* kEntry = "keys";

// The keys, as JSON ({} when there are none yet).
json::Value read_all() {
    json::Value out = json::Value::make_object();
    nvs_handle_t h;
    if (nvs_open(kSpace, NVS_READONLY, &h) != ESP_OK) return out;
    size_t size = 0;
    if (nvs_get_blob(h, kEntry, nullptr, &size) == ESP_OK && size) {
        std::string text(size, '\0');
        if (nvs_get_blob(h, kEntry, text.data(), &size) == ESP_OK) {
            json::Value v;
            if (json::parse(text, v) && v.is_object()) out = std::move(v);
        }
    }
    nvs_close(h);
    return out;
}

}  // namespace

bool open_flash_store(std::string& why) {
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND || e == ESP_ERR_NVS_CORRUPT_KEY_PART) {
        // Written by an older firmware (without encryption): made afresh. (Only the Wi-Fi network joined is lost.)
        ESP_LOGW(TAG, "the flash store was made afresh (%s)", esp_err_to_name(e));
        nvs_flash_erase();
        e = nvs_flash_init();
    }
    if (e != ESP_OK) return why = std::string("the chip's flash store did not open: ") + esp_err_to_name(e), false;
    return true;
}

std::string BoardSecrets::get(std::string_view name) {
    std::lock_guard lock(mutex_);
    const json::Value all = read_all();
    const json::Value& v = all[std::string(name)];
    return v.is_string() ? v.string() : "";
}

bool BoardSecrets::put(std::string_view name, std::string_view value) {
    std::lock_guard lock(mutex_);
    json::Value all = read_all(), kept = json::Value::make_object();
    for (const auto& [k, v] : all.members())
        if (k != name) kept.set(k, v);
    if (!value.empty()) kept.set(std::string(name), json::Value::make_string(std::string(value)));
    const std::string text = json::dump(kept);
    nvs_handle_t h;
    if (nvs_open(kSpace, NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_blob(h, kEntry, text.data(), text.size()) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

}  // namespace lite::firmware
