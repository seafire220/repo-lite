#include "lite/core/qr.hpp"

#include <cmath>
#include <vector>

#include "qrcodegen.h"

namespace lite::core {

std::string qr_svg(std::string_view text, int size) {
    std::vector<uint8_t> code(qrcodegen_BUFFER_LEN_MAX), scratch(qrcodegen_BUFFER_LEN_MAX);
    const std::string zero_ended(text);
    if (!qrcodegen_encodeText(zero_ended.c_str(), scratch.data(), code.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                              qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return "";
    const int n = qrcodegen_getSize(code.data()), border = 4, all = n + 2 * border;
    std::string path;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (qrcodegen_getModule(code.data(), x, y))
                path += "M" + std::to_string(x + border) + "," + std::to_string(y + border) + "h1v1h-1z";
    const std::string side = std::to_string(all);
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + side + " " + side + "\" width=\"" +
           std::to_string(size) + "\" height=\"" + std::to_string(size) + "\" shape-rendering=\"crispEdges\">" +
           "<rect width=\"100%\" height=\"100%\" fill=\"#fff\"/><path fill=\"#000\" d=\"" + path + "\"/></svg>";
}

// ----- as the Python qrcode package picks its mask (its util.lost_point and QRCode.best_mask_pattern)

int qr_lost_point(const QrModules& m) {
    const int n = m.size;
    auto d = [&](int row, int col) { return m.at(col, row); };
    int lost = 0;
    // Level 1: runs of five or more alike, along rows and columns: their length less two each.
    for (int pass = 0; pass < 2; ++pass)
        for (int a = 0; a < n; ++a) {
            bool previous = pass == 0 ? d(a, 0) : d(0, a);
            int length = 0;
            for (int b = 0; b < n; ++b) {
                const bool here = pass == 0 ? d(a, b) : d(b, a);
                if (here == previous) {
                    ++length;
                } else {
                    if (length >= 5) lost += length - 2;
                    length = 1;
                    previous = here;
                }
            }
            if (length >= 5) lost += length - 2;
        }
    // Level 2: two-by-two blocks alike, 3 each, skipping as the package skips.
    for (int row = 0; row < n - 1; ++row)
        for (int col = 0; col < n - 1;) {
            const bool top_right = d(row, col + 1);
            if (top_right != d(row + 1, col + 1)) {
                col += 2;
                continue;
            }
            if (top_right == d(row, col) && top_right == d(row + 1, col)) lost += 3;
            ++col;
        }
    // Level 3: 1:1:3:1:1 with four light on one side (10111010000, 00001011101), 40 each, along rows and columns.
    for (int pass = 0; pass < 2; ++pass)
        for (int a = 0; a < n; ++a)
            for (int b = 0; b < n - 10;) {
                auto v = [&](int k) { return pass == 0 ? d(a, b + k) : d(b + k, a); };
                if (!v(1) && v(4) && !v(5) && v(6) && !v(9) &&
                    ((v(0) && v(2) && v(3) && !v(7) && !v(8) && !v(10)) || (!v(0) && !v(2) && !v(3) && v(7) && v(8) && v(10))))
                    lost += 40;
                b += v(10) ? 2 : 1;
            }
    // Level 4: 10 for each 5% the share of dark modules is off a half.
    long dark = 0;
    for (uint8_t x : m.dark) dark += x;
    const double percent = static_cast<double>(dark) / static_cast<double>(n * n);
    lost += static_cast<int>(std::abs(percent * 100 - 50) / 5) * 10;
    return lost;
}

QrModules qr_modules(std::string_view text) {
    std::vector<uint8_t> code(qrcodegen_BUFFER_LEN_MAX), scratch(qrcodegen_BUFFER_LEN_MAX);
    const std::string zero_ended(text);
    auto make = [&](int mask) {
        QrModules out;
        if (!qrcodegen_encodeText(zero_ended.c_str(), scratch.data(), code.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                                  qrcodegen_VERSION_MAX, static_cast<qrcodegen_Mask>(mask), false))
            return out;
        out.size = qrcodegen_getSize(code.data());
        out.dark.resize(static_cast<size_t>(out.size) * static_cast<size_t>(out.size));
        for (int y = 0; y < out.size; ++y)
            for (int x = 0; x < out.size; ++x) out.dark[static_cast<size_t>(y * out.size + x)] = qrcodegen_getModule(code.data(), x, y);
        return out;
    };
    int best = 0, best_lost = 0;
    for (int mask = 0; mask < 8; ++mask) {
        QrModules m = make(mask);
        if (!m.size) return {};
        // The package scores each mask with the format bits, the dark module and the version bits all light.
        const int n = m.size;
        auto light = [&](int row, int col) { m.dark[static_cast<size_t>(row * n + col)] = 0; };
        for (int i = 0; i < 15; ++i) {
            light(i < 6 ? i : i < 8 ? i + 1 : n - 15 + i, 8);
            light(8, i < 8 ? n - i - 1 : i < 9 ? 15 - i : 15 - i - 1);
        }
        light(n - 8, 8);
        if ((n - 17) / 4 >= 7)
            for (int i = 0; i < 18; ++i) {
                light(i / 3, i % 3 + n - 11);
                light(i % 3 + n - 11, i / 3);
            }
        const int lost = qr_lost_point(m);
        if (mask == 0 || lost < best_lost) best = mask, best_lost = lost;
    }
    return make(best);
}

}  // namespace lite::core
