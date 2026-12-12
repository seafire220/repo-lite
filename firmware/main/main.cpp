// Lite's first firmware: the test character, alive on the board's screen. It loads the made-up test character and
// the animation library built into the firmware, lets the animation director run it (breathing, blinking, gaze,
// idle actions), and draws each frame through a strip of fast memory onto the 1024x600 screen, logging how long
// frames take: the first measurements step 5 of the plan needs. Conversation, sound, touch and Wi-Fi come next.
#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lite/director/motion.hpp"
#include "lite/puppet.hpp"
#include "lite/raster.hpp"
#include "lite/stage.hpp"

extern const uint8_t puppet_start[] asm("_binary_fixture_small_lpup_start");
extern const uint8_t puppet_end[] asm("_binary_fixture_small_lpup_end");
extern const uint8_t library_start[] asm("_binary_library_json_start");
extern const uint8_t library_end[] asm("_binary_library_json_end");

namespace {

const char* TAG = "lite";
constexpr int WIDTH = BSP_LCD_H_RES, HEIGHT = BSP_LCD_V_RES;
constexpr int ROWS = 24;   // rows drawn at a time, in fast internal memory

// 32-bit premultiplied (opaque after the background) to the screen's 16-bit colour.
void to_rgb565(const uint32_t* in, uint16_t* out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        uint32_t c = in[i];
        out[i] = static_cast<uint16_t>(((c & 0xF8) << 8) | ((c >> 5) & 0x7E0) | ((c >> 19) & 0x1F));
    }
}

}  // namespace

extern "C" void app_main(void) {
    esp_lcd_panel_handle_t panel = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    bsp_display_config_t display = {};
    ESP_ERROR_CHECK(bsp_display_new(&display, &panel, &io));
    ESP_ERROR_CHECK(bsp_display_backlight_on());

    std::string error;
    auto puppet = lite::Puppet::load(std::span<const uint8_t>(puppet_start, static_cast<size_t>(puppet_end - puppet_start)), error);
    if (!puppet) {
        ESP_LOGE(TAG, "the test character: %s", error.c_str());
        return;
    }
    lite::Library library;
    std::string_view text(reinterpret_cast<const char*>(library_start), static_cast<size_t>(library_end - library_start));
    while (!text.empty() && text.back() == '\0') text.remove_suffix(1);   // EMBED_FILES adds no terminator; be safe
    if (!lite::Library::parse(text, library, error)) {
        ESP_LOGE(TAG, "the animation library: %s", error.c_str());
        return;
    }
    lite::Stage stage(*puppet, std::move(library));
    stage.on_event = [](const std::string& line) { ESP_LOGI(TAG, "%s", line.c_str()); };
    stage.ready(WIDTH, HEIGHT);   // what the character can do, for the core (logged here until it runs on the board)
    lite::Renderer renderer(*puppet);

    auto* strip = static_cast<uint32_t*>(heap_caps_malloc(WIDTH * ROWS * 4, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    auto* out = static_cast<uint16_t*>(heap_caps_malloc(WIDTH * ROWS * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    if (!strip || !out) {
        ESP_LOGE(TAG, "no fast memory for the strips");
        return;
    }
    const uint32_t background = lite::rgba(32, 32, 40);
    int64_t last = esp_timer_get_time(), report = last;
    int64_t place_us = 0, draw_us = 0;
    int frames = 0;
    for (;;) {
        int64_t now = esp_timer_get_time();
        float dt = std::min(static_cast<float>(now - last) / 1e6f, 0.1f);
        last = now;
        stage.tick(dt);
        const bool dark = stage.dark();   // the screen dark at night: only what shows over the dark
        if (!dark) renderer.prepare(stage.pose(), lite::Camera::fit(stage.view(), WIDTH, HEIGHT), WIDTH, HEIGHT);   // the shot asked for
        int64_t placed = esp_timer_get_time();
        for (int y0 = 0; y0 < HEIGHT; y0 += ROWS) {
            int rows = std::min(ROWS, HEIGHT - y0);
            lite::Surface s{strip, WIDTH, rows, WIDTH};
            lite::clear(s, dark ? lite::rgba(0, 0, 0) : background);
            if (!dark) {
                stage.backdrop().draw(s, y0, WIDTH, HEIGHT);   // the picture behind, once the board reads pictures (none yet)
                renderer.draw(s, y0);
            }
            stage.overlays().draw(s, y0, WIDTH, HEIGHT);   // the pictures over it, and the veil at night
            to_rgb565(strip, out, static_cast<size_t>(WIDTH) * rows);
            esp_lcd_panel_draw_bitmap(panel, 0, y0, WIDTH, y0 + rows, out);
        }
        int64_t drawn = esp_timer_get_time();
        place_us += placed - now;
        draw_us += drawn - placed;
        if (++frames == 60 || drawn - report > 5000000) {
            ESP_LOGI(TAG, "%d frames: %.1f ms to move and place, %.1f ms to draw, a frame; %u triangles", frames,
                     place_us / 1000.0 / frames, draw_us / 1000.0 / frames, static_cast<unsigned>(renderer.triangles()));
            frames = 0;
            place_us = draw_us = 0;
            report = drawn;
        }
        vTaskDelay(1);   // let the idle task run
    }
}
