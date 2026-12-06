// Drawing whole frames on a computer, for the runner and the tests.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "image.hpp"
#include "lite/json.hpp"
#include "lite/puppet.hpp"
#include "lite/raster.hpp"

namespace lite::host {

// The puppet at the settings, drawn over an opaque background, `strip` rows at a time (0: all at once).
Picture render(const Puppet& puppet, std::span<const float> values, int width, int height, const Camera& camera,
               uint32_t background, Filter filter = Filter::Bilinear, int strip = 0);

// The defaults with the settings a JSON object names (setting name -> number); names in `skip` are left alone.
// Names the puppet does not have are reported in *unknown.
std::vector<float> settings(const Puppet& puppet, const json::Value& set, std::span<const std::string> skip = {},
                            std::vector<std::string>* unknown = nullptr);

// "RRGGBB" -> an opaque colour; false when it is not one.
bool parse_colour(std::string_view text, uint32_t& out);

}  // namespace lite::host
