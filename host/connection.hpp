// One connection to lite-host serve, plain or over TLS (the live camera's HTTPS): what the request handling and the
// WebSocket read from and write to.
#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

namespace lite::host {

struct Connection {
    std::function<long(char* buffer, size_t size)> read;   // bytes read; 0 or less: closed, broken or waited too long
    std::function<bool(std::string_view data)> write;      // all of it, or false
    std::function<void(int seconds)> patience;             // how long a read may wait
};

}  // namespace lite::host
