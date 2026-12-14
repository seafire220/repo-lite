#include "board_updates.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"

namespace lite::firmware {
namespace {

const char* TAG = "updates";

std::string version_of(const esp_app_desc_t& d) { return std::string(d.version, strnlen(d.version, sizeof d.version)); }

std::string error_of(esp_err_t e) { return esp_err_to_name(e); }

// The slot not running, if it holds a version that can start.
const esp_partition_t* other_slot() {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    if (!slot || slot == running) return nullptr;
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(slot, &state) == ESP_OK && (state == ESP_OTA_IMG_INVALID || state == ESP_OTA_IMG_ABORTED))
        return nullptr;   // it was tried, and did not start
    esp_app_desc_t desc;
    return esp_ota_get_partition_description(slot, &desc) == ESP_OK ? slot : nullptr;
}

}  // namespace

bool BoardInstaller::install(const std::string& path, size_t offset, size_t size, std::string& why) {
    const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
    if (!slot) {
        why = "the board has no slot for a new version";
        return false;
    }
    if (size > slot->size) {
        why = "the firmware is larger than the board's slot for it";
        return false;
    }
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f || std::fseek(f, static_cast<long>(offset), SEEK_SET) != 0) {
        if (f) std::fclose(f);
        why = "the update file could not be read";
        return false;
    }
    struct Close {
        std::FILE* f;
        ~Close() { std::fclose(f); }
    } close{f};
    esp_ota_handle_t ota = 0;
    if (const esp_err_t e = esp_ota_begin(slot, size, &ota); e != ESP_OK) {
        why = "the board's other slot could not be made ready (" + error_of(e) + ")";
        return false;
    }
    std::unique_ptr<char[]> buffer(new char[16 * 1024]);
    for (size_t left = size; left > 0;) {
        const size_t n = std::fread(buffer.get(), 1, std::min<size_t>(left, 16 * 1024), f);
        if (n == 0) {
            esp_ota_abort(ota);
            why = "the update file could not be read";
            return false;
        }
        if (const esp_err_t e = esp_ota_write(ota, buffer.get(), n); e != ESP_OK) {
            esp_ota_abort(ota);
            why = "the firmware could not be written (" + error_of(e) + ")";
            return false;
        }
        left -= n;
    }
    // Checked as the board's start-up checks it (its segments, its checksum and SHA-256, the chip it is for).
    if (const esp_err_t e = esp_ota_end(ota); e != ESP_OK) {
        why = e == ESP_ERR_OTA_VALIDATE_FAILED ? std::string("the firmware is not one this board can start")
                                               : "the firmware could not be finished (" + error_of(e) + ")";
        return false;
    }
    if (const esp_err_t e = esp_ota_set_boot_partition(slot); e != ESP_OK) {
        why = "the board could not be set to start the new version (" + error_of(e) + ")";
        return false;
    }
    ESP_LOGI(TAG, "a new version is in %s: started from at the next start", slot->label);
    return true;
}

std::string BoardInstaller::other() {
    const esp_partition_t* slot = other_slot();
    esp_app_desc_t desc;
    if (!slot || esp_ota_get_partition_description(slot, &desc) != ESP_OK) return "";
    return version_of(desc);
}

bool BoardInstaller::go_back(std::string& why) {
    const esp_partition_t* slot = other_slot();
    if (!slot) {
        why = "the other slot holds no version that can start";
        return false;
    }
    if (const esp_err_t e = esp_ota_set_boot_partition(slot); e != ESP_OK) {
        why = error_of(e);
        return false;
    }
    ESP_LOGI(TAG, "going back to the version in %s at the next start", slot->label);
    return true;
}

void BoardInstaller::keep() {
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) ESP_LOGI(TAG, "this version started properly: kept");
    }
}

std::string firmware_version() {
    const std::string v = version_of(*esp_app_get_description());
    return v.empty() ? "0" : v;
}

}  // namespace lite::firmware
