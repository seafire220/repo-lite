#include "board_sound.hpp"

#include <atomic>
#include <cmath>
#include <vector>

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace lite::firmware {

namespace {

const char* TAG = "sound";
esp_codec_dev_handle_t speaker = nullptr, microphone = nullptr;
int playing_rate = 0;                    // the rate a sound was opened at (resampled to 24 kHz if not that)
std::function<void(std::span<const int16_t>)> frames;
std::atomic<bool> speaker_open{false};

esp_codec_dev_sample_info_t format() {
    esp_codec_dev_sample_info_t fs{};
    fs.bits_per_sample = 16;
    fs.channel = 1;
    fs.sample_rate = BoardSound::kRate;
    return fs;
}

// The microphone, a frame at a time: 20 ms at 24 kHz in, 20 ms at 16 kHz out.
void microphone_task(void*) {
    core::Downsampler down;
    std::vector<int16_t> block(BoardSound::kRate / 50), pending;
    for (;;) {
        if (esp_codec_dev_read(microphone, block.data(), static_cast<int>(block.size() * sizeof(int16_t))) != ESP_CODEC_DEV_OK) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const auto out = down.feed(block);
        pending.insert(pending.end(), out.begin(), out.end());
        while (pending.size() >= 320) {   // the listener's 20 ms
            frames(std::span<const int16_t>(pending.data(), 320));
            pending.erase(pending.begin(), pending.begin() + 320);
        }
    }
}

}  // namespace

bool BoardSound::start(std::string& why) {
    speaker = bsp_audio_codec_speaker_init();
    microphone = bsp_audio_codec_microphone_init();
    if (!speaker || !microphone) return why = "the board's sound chip did not start", false;
    // Both opened once, and kept open: opening the codec for each sentence would click.
    esp_codec_dev_sample_info_t fs = format();
    if (esp_codec_dev_open(speaker, &fs) != ESP_CODEC_DEV_OK) return why = "the speaker did not open", false;
    fs = format();
    if (esp_codec_dev_open(microphone, &fs) != ESP_CODEC_DEV_OK) return why = "the microphone did not open", false;
    esp_codec_dev_set_in_gain(microphone, 30.0f);
    ESP_LOGI(TAG, "started at %d Hz", kRate);
    return true;
}

void BoardSound::set_volume(double volume) {
    if (speaker) esp_codec_dev_set_out_vol(speaker, static_cast<int>(std::lround(std::clamp(volume, 0.0, 1.0) * 100)));
}

bool BoardSound::listen(std::function<void(std::span<const int16_t>)> on_frame, std::string& why) {
    if (!microphone) return why = "the microphone is not started", false;
    frames = std::move(on_frame);
    if (xTaskCreatePinnedToCore(microphone_task, "microphone", 8192, nullptr, 6, nullptr, 0) != pdPASS)
        return why = "the microphone's task did not start", false;
    return true;
}

bool BoardSound::open(int rate) {
    if (!speaker) return false;
    playing_rate = rate;
    speaker_open = true;
    return true;
}

void BoardSound::write(std::span<const int16_t> samples) {
    if (!speaker_open || samples.empty()) return;
    if (playing_rate == kRate) {
        esp_codec_dev_write(speaker, const_cast<int16_t*>(samples.data()), static_cast<int>(samples.size_bytes()));
        return;
    }
    // Another rate (a notice made at its own): stretched to 24 kHz, sample by nearest sample.
    std::vector<int16_t> out(samples.size() * static_cast<size_t>(kRate) / static_cast<size_t>(std::max(playing_rate, 1)));
    for (size_t i = 0; i < out.size(); ++i) out[i] = samples[std::min(samples.size() - 1, i * static_cast<size_t>(playing_rate) / kRate)];
    esp_codec_dev_write(speaker, out.data(), static_cast<int>(out.size() * sizeof(int16_t)));
}

void BoardSound::close(bool) { speaker_open = false; }   // (the codec stays open, silent)

}  // namespace lite::firmware
