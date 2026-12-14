// The board's side of signed updates (core/src/lite/core/updates.hpp, docs/08-updates.md): its two firmware slots
// (partitions.csv: ota_0 and ota_1). A new version is written into the slot not running and started from at the next
// start; ESP-IDF's start-up (with CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) goes back to the slot before by itself if the
// new version stops before it says it is running properly (keep).
#pragma once

#include <string>

#include "lite/core/updates.hpp"

namespace lite::firmware {

class BoardInstaller final : public core::updates::Installer {
public:
    bool install(const std::string& path, size_t offset, size_t size, std::string& why) override;
    std::string other() override;
    bool go_back(std::string& why) override;
    void keep() override;
};

// This firmware's version, from its app description: a release's ("2026.12.14", given as LITE_VERSION when it is
// built), or "0" for any other build (a development copy).
std::string firmware_version();

}  // namespace lite::firmware
