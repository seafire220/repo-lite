// Lite on the board: the device itself. At start, as `lite-host serve` does on a computer (host/serve.cpp), with the
// board's own parts in place of the computer's: the chip's encrypted flash for the keys, the microSD card for
// everything else, Wi-Fi through the board's ESP32-C6, its sound chip, its touch screen standing in for the button,
// and the screen, on which the active character is moved by the core's commands and drawn a strip at a time through
// fast memory. The settings page is served over Wi-Fi (and over the setup hotspot while there is no network).
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "board_card.hpp"
#include "board_net.hpp"
#include "board_picture.hpp"
#include "board_secrets.hpp"
#include "board_sound.hpp"
#include "board_touch.hpp"
#include "board_updates.hpp"
#include "board_wifi.hpp"
#include "bsp/display.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lite/core/cards.hpp"
#include "lite/core/device.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/web.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/motion.hpp"
#include "lite/overlay.hpp"
#include "lite/puppet.hpp"
#include "lite/raster.hpp"
#include "lite/stage.hpp"
#include "web_server.hpp"

extern const uint8_t puppet_start[] asm("_binary_fixture_small_lpup_start");
extern const uint8_t puppet_end[] asm("_binary_fixture_small_lpup_end");
extern const uint8_t library_start[] asm("_binary_library_json_start");
extern const uint8_t library_end[] asm("_binary_library_json_end");
extern const uint8_t font_start[] asm("_binary_DejaVuSans_ttf_start");
extern const uint8_t font_end[] asm("_binary_DejaVuSans_ttf_end");
extern const uint8_t bold_start[] asm("_binary_DejaVuSans_Bold_ttf_start");
extern const uint8_t bold_end[] asm("_binary_DejaVuSans_Bold_ttf_end");
extern const uint8_t places_start[] asm("_binary_places_tsv_gz_start");
extern const uint8_t places_end[] asm("_binary_places_tsv_gz_end");
extern const char zone1970_start[] asm("_binary_zone1970_tab_start");
extern const char zone1970_end[] asm("_binary_zone1970_tab_end");
extern const char zones_start[] asm("_binary_zone_tab_start");
extern const char zones_end[] asm("_binary_zone_tab_end");
extern const char update_key_start[] asm("_binary_update_key_pem_start");
extern const char update_key_end[] asm("_binary_update_key_pem_end");

namespace {

using namespace lite;
const char* TAG = "lite";
constexpr int WIDTH = BSP_LCD_H_RES, HEIGHT = BSP_LCD_V_RES;
constexpr int ROWS = 24;   // rows drawn at a time, in fast internal memory

std::span<const uint8_t> bytes(const uint8_t* start, const uint8_t* end) { return {start, static_cast<size_t>(end - start)}; }
std::string_view text(const char* start, const char* end) {
    std::string_view t(start, static_cast<size_t>(end - start));
    while (!t.empty() && t.back() == '\0') t.remove_suffix(1);   // EMBED_TXTFILES ends them with a zero
    return t;
}

// 32-bit premultiplied (opaque after the background) to the screen's 16-bit colour.
void to_rgb565(const uint32_t* in, uint16_t* out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const uint32_t c = in[i];
        out[i] = static_cast<uint16_t>(((c & 0xF8) << 8) | ((c >> 5) & 0x7E0) | ((c >> 19) & 0x1F));
    }
}

// The screen and its strips of fast memory.
struct Screen {
    esp_lcd_panel_handle_t panel = nullptr;
    uint32_t* strip = nullptr;
    uint16_t* out = nullptr;
    bool start() {
        esp_lcd_panel_io_handle_t io = nullptr;
        bsp_display_config_t display = {};
        if (bsp_display_new(&display, &panel, &io) != ESP_OK) return false;
        bsp_display_brightness_init();
        bsp_display_backlight_on();
        strip = static_cast<uint32_t*>(heap_caps_malloc(WIDTH * ROWS * 4, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        out = static_cast<uint16_t*>(heap_caps_malloc(WIDTH * ROWS * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        return strip && out;
    }
    void put(int y0, int rows) {
        to_rgb565(strip, out, static_cast<size_t>(WIDTH) * static_cast<size_t>(rows));
        esp_lcd_panel_draw_bitmap(panel, 0, y0, WIDTH, y0 + rows, out);
    }
    // A message on its own, before the device is running (no card): drawn once.
    void message(const paint::Font& font, const core::cards::Card& card) {
        const paint::Image im = core::cards::picture(font, card, {WIDTH, HEIGHT});
        const std::vector<uint32_t> px = im.premultiplied();
        for (int y0 = 0; y0 < HEIGHT; y0 += ROWS) {
            const int rows = std::min(ROWS, HEIGHT - y0);
            std::copy_n(px.begin() + static_cast<long>(y0) * WIDTH, static_cast<long>(rows) * WIDTH, strip);
            put(y0, rows);
        }
    }
};

// The stage on the board: the active character (loaded again when it changes, as lite-host's), moved by the core's
// commands from a queue and drawn on this task. With no character yet, only what is shown over it (a card).
class BoardStage {
public:
    BoardStage(Screen& screen, OverlayShelf& shelf) : screen_(screen), shelf_(shelf) {}
    bool put(const std::string& line) { return lines_.put(line); }
    void attach(core::Device& device) { device_ = &device; }

    [[noreturn]] void run() {
        int64_t last = esp_timer_get_time(), looked = last - 2000000, report = last;
        int64_t place_us = 0, draw_us = 0;
        int frames = 0;
        for (;;) {
            const int64_t now = esp_timer_get_time();
            if (now - looked >= 1000000) {   // the active character, once a second
                looked = now;
                load();
            }
            for (const std::string& line : lines_.take()) {
                std::optional<float> at;
                std::vector<Command> commands;
                std::string error;
                if (!parse_command_line(line, at, commands, error)) {
                    device_->stage_event("{\"event\":\"error\",\"message\":" + json::quote(error) + "}");
                    continue;
                }
                for (const auto& c : commands) stage_->handle(c);
            }
            const float dt = std::min(static_cast<float>(now - last) / 1e6f, 0.1f);
            last = now;
            stage_->tick(dt);
            const bool dark = stage_->dark();
            if (character_ && !dark) renderer_->prepare(stage_->pose(), Camera::fit(stage_->view(), WIDTH, HEIGHT), WIDTH, HEIGHT);
            const int64_t placed = esp_timer_get_time();
            for (int y0 = 0; y0 < HEIGHT; y0 += ROWS) {
                const int rows = std::min(ROWS, HEIGHT - y0);
                Surface s{screen_.strip, WIDTH, rows, WIDTH};
                clear(s, dark ? rgba(0, 0, 0) : rgba(32, 32, 40));
                if (!dark) {
                    stage_->backdrop().draw(s, y0, WIDTH, HEIGHT);
                    if (character_) renderer_->draw(s, y0);
                    stage_->fx().draw_under(s, y0, WIDTH, HEIGHT);   // touch's light, glow, hearts and sparkles
                }
                stage_->overlays().draw(s, y0, WIDTH, HEIGHT);
                if (!dark) stage_->fx().draw_over(s, y0, WIDTH, HEIGHT);   // the ripples, over everything
                screen_.put(y0, rows);
            }
            const int64_t drawn = esp_timer_get_time();
            place_us += placed - now;
            draw_us += drawn - placed;
            stage_->note_draw(static_cast<double>(drawn - placed) / 1e6);
            if (++frames == 300 || drawn - report > 30000000) {
                ESP_LOGI(TAG, "%d frames: %.1f ms to move and place, %.1f ms to draw, a frame", frames, place_us / 1000.0 / frames,
                         draw_us / 1000.0 / frames);
                frames = 0;
                place_us = draw_us = 0;
                report = drawn;
            }
            vTaskDelay(1);   // let the idle task run
        }
    }

private:
    Screen& screen_;
    OverlayShelf& shelf_;
    core::Device* device_ = nullptr;
    core::StageLink::Lines lines_;
    std::unique_ptr<Puppet> puppet_;
    std::unique_ptr<Stage> stage_;
    std::unique_ptr<Renderer> renderer_;
    bool character_ = false;
    std::string shown_ = "-";

    void load() {
        const std::string id = device_->active_id();
        const std::string key = device_->stage_key(id);   // without reading the puppet, once a second
        if (key == shown_) return;
        shown_ = key;
        std::string data;
        if (!id.empty()) device_->characters.read(id, "visual/lite.lpup", data);
        std::string error;
        Library library;
        if (!Library::parse(text(reinterpret_cast<const char*>(library_start), reinterpret_cast<const char*>(library_end)), library, error)) {
            ESP_LOGE(TAG, "the animation library: %s", error.c_str());
            return;
        }
        renderer_.reset();
        stage_.reset();
        puppet_.reset();
        character_ = !data.empty();
        if (character_) puppet_ = Puppet::load(std::vector<uint8_t>(data.begin(), data.end()), error);
        if (!puppet_) {   // none yet, or one that could not be read: a still stand-in, never drawn, holds what is shown over it
            if (character_) ESP_LOGE(TAG, "the character %s: %s", id.c_str(), error.c_str());
            character_ = false;
            puppet_ = Puppet::load(bytes(puppet_start, puppet_end), error);
        }
        stage_ = std::make_unique<Stage>(*puppet_, std::move(library), Stage::Options{1, !character_});
        stage_->shelf = &shelf_;
        stage_->load_picture = [](const std::string& path, Image& out, std::string& why) { return firmware::load_picture(path, out, why); };
        if (character_) {
            // The owner's movement settings never stop the character showing (as Standard's): if they do not fit it,
            // the character file's own are used.
            if (!stage_->set_mapping(device_->movement_map(id), error)) {
                ESP_LOGW(TAG, "the movement settings were not used: %s", error.c_str());
                stage_->set_mapping(device_->movement_map(id, false), error);
            }
            stage_->set_shot(device_->shot(id));   // as much of it as the owner chose to show, from the first frame
            renderer_ = std::make_unique<Renderer>(*puppet_);
        }
        stage_->on_event = [this](const std::string& line) { device_->stage_event(line); };
        stage_->ready(WIDTH, HEIGHT);
    }
};

}  // namespace

extern "C" void app_main(void) {
    std::string why;
    if (!firmware::open_flash_store(why)) ESP_LOGE(TAG, "%s", why.c_str());
    static Screen screen;
    if (!screen.start()) {
        ESP_LOGE(TAG, "the screen did not start");
        return;
    }
    static paint::Font regular, bold;
    regular.load(bytes(font_start, font_end));
    bold.load(bytes(bold_start, bold_end));

    // The microSD card: without it, nothing can be kept, so the screen says so.
    if (!firmware::mount_card(why)) {
        ESP_LOGE(TAG, "%s", why.c_str());
        screen.message(regular, core::cards::message_card("No microSD card", "Put Lite's microSD card in (" + why +
                                                                                 "), then switch the device off and on again."));
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }

    static firmware::BoardWifi wifi;
    if (!wifi.start(why)) ESP_LOGE(TAG, "%s", why.c_str());
    static firmware::BoardSound sound;
    if (!sound.start(why)) ESP_LOGE(TAG, "%s", why.c_str());
    sound.set_volume(0.85);   // (the speaker scales the settings' volume itself)
    static core::OnBoardListener listener;
    if (!firmware::load_listening_model(listener, why)) ESP_LOGE(TAG, "%s", why.c_str());

    static firmware::BoardSecrets secrets;
    static firmware::BoardNet net;
    static core::Speaker speaker(&sound, core::kOutputLatency, true);
    static OverlayShelf shelf;
    static BoardStage drawing(screen, shelf);
    static core::StageLink stage([](const std::string& line) { return drawing.put(line); });
    core::Device::Parts parts;
    parts.data = firmware::kDataFolder;
    parts.secrets = &secrets;
    parts.net = &net;
    parts.speaker = &speaker;
    parts.stage = &stage;
    parts.board = listener.is_open() ? &listener : nullptr;
    parts.places = bytes(places_start, places_end);
    parts.zones = {text(zone1970_start, zone1970_end), text(zones_start, zones_end)};
    parts.font = bytes(font_start, font_end);
    parts.font_bold = bytes(bold_start, bold_end);
    parts.shelf = &shelf;
    parts.card = firmware::kCardFolder;
    parts.wifi = &wifi;
    parts.serial = firmware::BoardWifi::serial();
    // Signed updates (docs/08-updates.md): this firmware's version, its two slots, and the maker's key.
    static firmware::BoardInstaller installer;
    parts.version = firmware::firmware_version();
    parts.installer = &installer;
    parts.update_key = std::string(text(update_key_start, update_key_end));
    ESP_LOGI(TAG, "version %s", parts.version.c_str());
    static core::Device device(std::move(parts));
    static core::Web web(device, firmware::kDataFolder, firmware::page_files(), firmware::firmware_version());
    device.on_event = [](std::string_view kind, const std::string& d) { web.event(kind, d); };
    device.lan_address = [] { return wifi.address(); };
    device.set_clock_zone = [](std::string_view rule) {
        setenv("TZ", std::string(rule).c_str(), 1);
        tzset();
    };
    device.backlight = [](double level) { bsp_display_brightness_set(static_cast<int>(std::clamp(level, 0.0, 1.0) * 100)); };
    device.restart = [] { esp_restart(); };
    drawing.attach(device);

    device.apply_timezone();
    device.start();
    web.start();   // the live camera's HTTPS again, if it was left on
    if (!firmware::start_web(web, why)) ESP_LOGE(TAG, "%s", why.c_str());
    firmware::offer_https(web, std::string(firmware::kDataFolder) + "/settings/tls");
    device.start_network();
    if (!sound.listen([](std::span<const int16_t> frame) { device.frame(frame); }, why)) ESP_LOGE(TAG, "%s", why.c_str());
    if (!firmware::start_touch([] { device.button_down(); }, [](double held) { device.button_up(held); }, why))
        ESP_LOGE(TAG, "%s", why.c_str());
    ESP_LOGI(TAG, "started");
    drawing.run();
}
