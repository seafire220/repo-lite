// The board's way to the AI services (core/src/lite/core/net.hpp's Net): ESP-IDF's HTTP client, its HTTPS checked
// against the certificate authorities in ESP-IDF's bundle (Mozilla's list), a reply's bytes handed on as they arrive
// (a language model's words, a voice's sound), and stopped between pieces when asked.
#pragma once

#include "lite/core/net.hpp"

namespace lite::firmware {

class BoardNet final : public core::Net {
public:
    core::Answer send(const core::Request& request, const Body& on_body, const std::atomic<bool>& stop) override;
};

}  // namespace lite::firmware
