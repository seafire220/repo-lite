// The buyer's keys on the board (core/src/lite/core/settings.hpp's Secrets): in the chip's flash, in an NVS partition
// encrypted with keys the chip derives from a secret of its own (ESP-IDF's NVS encryption, HMAC scheme: the secret is
// made at the first start and burnt into one of the chip's eFuse key blocks, where no program can read it), so the
// keys cannot be read off the flash chip. Kept together as one small JSON object; never in a backup, never logged.
#pragma once

#include <mutex>
#include <string>
#include <string_view>

#include "lite/core/settings.hpp"

namespace lite::firmware {

// Opens the chip's NVS (made afresh if it was written by a firmware without encryption). False, with why.
bool open_flash_store(std::string& why);

class BoardSecrets final : public core::Secrets {
public:
    std::string get(std::string_view name) override;
    bool put(std::string_view name, std::string_view value) override;

private:
    std::mutex mutex_;
};

}  // namespace lite::firmware
