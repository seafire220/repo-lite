#include "lite/core/qr.hpp"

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

}  // namespace lite::core
