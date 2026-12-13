#include "board_picture.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "driver/jpeg_decode.h"

namespace lite::firmware {

namespace {

jpeg_decoder_handle_t decoder = nullptr;

struct Freed {
    void* p = nullptr;
    ~Freed() { std::free(p); }
};

}  // namespace

bool load_picture(const std::string& path, Image& out, std::string& why) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return why = "cannot read the background " + path, false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 16L << 20) {
        std::fclose(f);
        return why = "the background " + path + " is not a picture the board can read", false;
    }
    jpeg_decode_memory_alloc_cfg_t in_cfg{};
    in_cfg.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;
    size_t in_size = 0;
    Freed in{jpeg_alloc_decoder_mem(static_cast<size_t>(size), &in_cfg, &in_size)};
    const bool read = in.p && std::fread(in.p, 1, static_cast<size_t>(size), f) == static_cast<size_t>(size);
    std::fclose(f);
    if (!read) return why = "cannot read the background " + path, false;
    const auto* bits = static_cast<const uint8_t*>(in.p);
    jpeg_decode_picture_info_t info{};
    if (jpeg_decoder_get_info(bits, static_cast<uint32_t>(size), &info) != ESP_OK || !info.width || !info.height)
        return why = "the background " + path + " is not a JPEG picture", false;
    if (!decoder) {
        jpeg_decode_engine_cfg_t engine{};
        engine.timeout_ms = 2000;
        if (jpeg_new_decoder_engine(&engine, &decoder) != ESP_OK) return why = "the picture decoder did not start", false;
    }
    // The decoder writes whole 16-pixel blocks: rows and columns rounded up.
    const uint32_t stride = (info.width + 15) / 16 * 16, rows = (info.height + 15) / 16 * 16;
    jpeg_decode_memory_alloc_cfg_t out_cfg{};
    out_cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
    size_t out_size = 0;
    Freed rgb{jpeg_alloc_decoder_mem(static_cast<size_t>(stride) * rows * 3, &out_cfg, &out_size)};
    if (!rgb.p) return why = "no room to read the background " + path, false;
    jpeg_decode_cfg_t cfg{};
    cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB888;
    cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
    uint32_t written = 0;
    if (jpeg_decoder_process(decoder, &cfg, bits, static_cast<uint32_t>(size), static_cast<uint8_t*>(rgb.p),
                             static_cast<uint32_t>(out_size), &written) != ESP_OK)
        return why = "the background " + path + " could not be decoded", false;
    out.width = static_cast<int>(info.width);
    out.height = static_cast<int>(info.height);
    out.pixels.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
    const auto* p = static_cast<const uint8_t*>(rgb.p);
    for (uint32_t y = 0; y < info.height; ++y)
        for (uint32_t x = 0; x < info.width; ++x) {
            const uint8_t* c = p + (static_cast<size_t>(y) * stride + x) * 3;
            out.pixels[static_cast<size_t>(y) * info.width + x] = c[0] | c[1] << 8 | c[2] << 16 | 0xFF000000u;
        }
    return true;
}

}  // namespace lite::firmware
