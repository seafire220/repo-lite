// The board's sound: its ES8311 codec through the board's package (esp_codec_dev). The speaker is the device's
// SoundOut (core/src/lite/core/audio.hpp); the microphone's 20 ms frames go to the device. Speaker and microphone share
// one I2S clock, so both run at the voices' 24 kHz, and the microphone's sound is brought down to the listener's 16 kHz
// (core's Downsampler). The room's echo of the character's own voice is not taken out yet: while it speaks, only the
// button (the screen) interrupts it, as with Standard's setting "voice_interrupt" off.
#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>

#include "lite/core/audio.hpp"

namespace lite::firmware {

class BoardSound final : public core::SoundOut {
public:
    static constexpr int kRate = 24000;
    // The codec, its speaker and its microphone. False, with why.
    bool start(std::string& why);
    // 0 to 1, as the settings' volume.
    void set_volume(double volume);
    // The microphone's 20 ms frames at 16 kHz, from a task of its own, until the board stops.
    bool listen(std::function<void(std::span<const int16_t>)> on_frame, std::string& why);

    bool open(int rate) override;
    void write(std::span<const int16_t> samples) override;
    void close(bool at_once) override;
};

}  // namespace lite::firmware
