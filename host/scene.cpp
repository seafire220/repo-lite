#include "scene.hpp"

#include <algorithm>

namespace lite::host {

Picture render(const Puppet& puppet, std::span<const float> values, int width, int height, const Camera& camera,
               uint32_t background, Filter filter, int strip) {
    Pose pose(puppet);
    pose.update(values);
    Renderer renderer(puppet);
    renderer.prepare(pose, camera, width, height);
    Picture out;
    out.width = width;
    out.height = height;
    out.pixels.assign(static_cast<size_t>(width) * height, background);
    int rows = strip > 0 ? strip : height;
    for (int y0 = 0; y0 < height; y0 += rows) {
        Surface s{out.pixels.data() + static_cast<size_t>(y0) * width, width, std::min(rows, height - y0), width};
        renderer.draw(s, y0, filter);
    }
    return out;
}

std::vector<float> settings(const Puppet& puppet, const json::Value& set, std::span<const std::string> skip,
                            std::vector<std::string>* unknown) {
    std::vector<float> values = puppet.defaults();
    for (const auto& [name, value] : set.members()) {
        if (std::find(skip.begin(), skip.end(), name) != skip.end()) continue;
        int i = puppet.param_index(name);
        if (i < 0) {
            if (unknown) unknown->push_back(name);
            continue;
        }
        values[i] = static_cast<float>(value.number(values[i]));
    }
    return values;
}

bool parse_colour(std::string_view text, uint32_t& out) {
    if (text.size() != 6) return false;
    uint32_t v = 0;
    for (char c : text) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return false;
    }
    out = rgba(v >> 16 & 255, v >> 8 & 255, v & 255, 255);
    return true;
}

}  // namespace lite::host
