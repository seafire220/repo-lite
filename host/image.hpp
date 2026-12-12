// Pictures and files on a computer (the Linux runner and the tests; never the firmware).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace lite::host {

// 32-bit pixels, bytes R, G, B, A (as lite::Surface).
struct Picture {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};

bool read_file(const std::string& path, std::vector<uint8_t>& out);
bool read_text(const std::string& path, std::string& out);
bool read_png(const std::string& path, Picture& out);
// A PNG or JPEG picture (a background, a photo).
bool read_picture(const std::string& path, Picture& out);
bool write_png(const std::string& path, const Picture& picture);
// A JPEG of RGB pixels (3 bytes each), made in memory (tests' pictures to add).
bool write_jpeg_bytes(int width, int height, const std::vector<uint8_t>& rgb, std::string& out);

// How far two pictures of the same size differ: the mean difference per channel (0 to 255) and the share of
// pixels where some channel differs by more than `far`.
struct Difference {
    double mean = 0, far_share = 0;
    int max = 0;
};
Difference compare(const Picture& a, const Picture& b, int far = 40);

}  // namespace lite::host
