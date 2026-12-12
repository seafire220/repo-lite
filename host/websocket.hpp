// A WebSocket on a computer (lite-host serve: the phone's live camera, as on the board, whose own web server does
// this itself): the handshake's answer (RFC 6455: SHA-1 and base64 of the key) and the frames, read and written.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "connection.hpp"

namespace lite::host {

std::array<uint8_t, 20> sha1(std::string_view data);
std::string base64(std::string_view data);
// The Sec-WebSocket-Accept for a client's Sec-WebSocket-Key.
std::string websocket_accept(std::string_view key);
// A text frame from the server (not masked).
std::string websocket_text(std::string_view text);

// The connection after the handshake, until either side ends it: each text message (64 KB at most) goes to
// `message`, which puts any answer in `reply` and says false to close; pings are answered. `pending`: what was read
// past the request's head. Nothing for a minute ends it.
void websocket_serve(Connection& c, std::string pending,
                     const std::function<bool(std::string_view message, std::string& reply)>& message);

}  // namespace lite::host
