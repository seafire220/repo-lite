#include "board_card.hpp"

#include <cstdio>
#include <sys/stat.h>
#include <vector>

#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "lite/core/crypto.hpp"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

namespace lite::firmware {

namespace {

const char* TAG = "card";
// third_party/babytalk/MODELS.md: the 8-bit model fine-tuned for real rooms.
constexpr const char* kModelSha256 = "ddc3780ebabd4aae479c0809c23d96100243afe28ef2e85413c35fe952ba1c60";
sdmmc_card_t* card = nullptr;

}  // namespace

bool mount_card(std::string& why) {
    // As the board's package mounts it (slot 0, four lines, the on-chip regulator's channel 4 powering the slot), with
    // more files open at once: memories, the voice's files, an upload, a picture.
    esp_vfs_fat_sdmmc_mount_config_t mount{};
    mount.format_if_mount_failed = false;   // never wipe the owner's card
    mount.max_files = 16;
    mount.allocation_unit_size = 64 * 1024;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    sd_pwr_ctrl_ldo_config_t ldo{};
    ldo.ldo_chan_id = 4;
    sd_pwr_ctrl_handle_t power = nullptr;
    if (sd_pwr_ctrl_new_on_chip_ldo(&ldo, &power) != ESP_OK) return why = "the card slot's power did not start", false;
    host.pwr_ctrl_handle = power;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    const esp_err_t e = esp_vfs_fat_sdmmc_mount(kCardFolder, &host, &slot, &mount, &card);
    if (e != ESP_OK)
        return why = e == ESP_FAIL ? "the microSD card is not one the board can read (it should be formatted FAT32)"
                                   : std::string("no microSD card (") + esp_err_to_name(e) + ")",
               false;
    mkdir(kDataFolder, 0755);
    ESP_LOGI(TAG, "mounted: %s, %llu MB", card->cid.name, static_cast<unsigned long long>(card->csd.capacity) * card->csd.sector_size / (1024 * 1024));
    return true;
}

bool load_listening_model(core::OnBoardListener& listener, std::string& why) {
    FILE* f = std::fopen(kListeningModel, "rb");
    if (!f) return why = "the listening model is not on the card (citrinet256_noisy_int8.mmrt)", false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> model;
    if (size > 0) model.resize(static_cast<size_t>(size));   // in PSRAM: far over the chip's own memory's threshold
    const bool read = size > 0 && std::fread(model.data(), 1, model.size(), f) == model.size();
    std::fclose(f);
    if (!read) return why = "the listening model could not be read from the card", false;
    const auto digest = core::crypto::sha256(std::string_view(reinterpret_cast<const char*>(model.data()), model.size()));
    if (core::crypto::hex(digest) != kModelSha256) return why = "the listening model on the card is not the one Lite was made with", false;
    return listener.open(std::move(model), why);
}

}  // namespace lite::firmware
