#include "image.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "third_party/stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/stb/stb_image_write.h"

namespace lite::host {

bool read_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool read_text(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool read_png(const std::string& path, Picture& out) {
    int w, h, channels;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!data) return false;
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.pixels.size(); ++i) {
        const unsigned char* p = data + 4 * i;
        out.pixels[i] = p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
    }
    stbi_image_free(data);
    return true;
}

bool read_picture(const std::string& path, Picture& out) { return read_png(path, out); }   // stb reads both

bool write_png(const std::string& path, const Picture& picture) {
    std::vector<unsigned char> bytes(picture.pixels.size() * 4);
    for (size_t i = 0; i < picture.pixels.size(); ++i)
        for (int k = 0; k < 4; ++k) bytes[4 * i + k] = (picture.pixels[i] >> (8 * k)) & 255;
    return stbi_write_png(path.c_str(), picture.width, picture.height, 4, bytes.data(), picture.width * 4) != 0;
}

bool write_jpeg_bytes(int width, int height, const std::vector<uint8_t>& rgb, std::string& out) {
    out.clear();
    auto put = [](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size)); };
    return stbi_write_jpg_to_func(put, &out, width, height, 3, rgb.data(), 90) != 0;
}

Difference compare(const Picture& a, const Picture& b, int far) {
    Difference d;
    if (a.width != b.width || a.height != b.height || a.pixels.empty()) {
        d.mean = 255;
        d.far_share = 1;
        d.max = 255;
        return d;
    }
    uint64_t sum = 0, far_count = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        int worst = 0;
        for (int k = 0; k < 3; ++k) {
            int diff = std::abs(static_cast<int>((a.pixels[i] >> (8 * k)) & 255) - static_cast<int>((b.pixels[i] >> (8 * k)) & 255));
            sum += diff;
            worst = std::max(worst, diff);
        }
        d.max = std::max(d.max, worst);
        if (worst > far) ++far_count;
    }
    d.mean = static_cast<double>(sum) / (3.0 * a.pixels.size());
    d.far_share = static_cast<double>(far_count) / a.pixels.size();
    return d;
}

}  // namespace lite::host
