#include "board_touch.hpp"

#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace lite::firmware {

namespace {

const char* TAG = "touch";
esp_lcd_touch_handle_t touch = nullptr;
std::function<void()> on_down;
std::function<void(double)> on_up;
constexpr int kPollMs = 20;
constexpr int kLetGoMs = 80;   // a finger off this long is let go (a touch's reading drops out now and then)

void touch_task(void*) {
    bool held = false;
    int64_t since = 0, last_seen = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
        esp_lcd_touch_read_data(touch);
        esp_lcd_touch_point_data_t points[1] = {};
        uint8_t count = 0;
        esp_lcd_touch_get_data(touch, points, &count, 1);
        const int64_t now = esp_timer_get_time();
        if (count > 0) {
            last_seen = now;
            if (!held) {
                held = true;
                since = now;
                on_down();
            }
        } else if (held && now - last_seen >= kLetGoMs * 1000) {
            held = false;
            on_up(static_cast<double>(last_seen - since) / 1e6);
        }
    }
}

}  // namespace

bool start_touch(std::function<void()> down, std::function<void(double held)> up, std::string& why) {
    bsp_touch_config_t config{};
    if (const esp_err_t e = bsp_touch_new(&config, &touch); e != ESP_OK)
        return why = std::string("the touch screen did not start: ") + esp_err_to_name(e), false;
    on_down = std::move(down);
    on_up = std::move(up);
    if (xTaskCreatePinnedToCore(touch_task, "touch", 6144, nullptr, 5, nullptr, 0) != pdPASS)
        return why = "the touch screen's task did not start", false;
    ESP_LOGI(TAG, "started");
    return true;
}

}  // namespace lite::firmware
