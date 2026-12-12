#include "websocket.hpp"

#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstring>

namespace lite::host {

namespace {

uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

bool send_all(int fd, std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n <= 0) return false;
        data.remove_prefix(static_cast<size_t>(n));
    }
    return true;
}

std::string frame(uint8_t opcode, std::string_view payload) {
    std::string out;
    out += static_cast<char>(0x80 | opcode);
    const size_t n = payload.size();
    if (n < 126) {
        out += static_cast<char>(n);
    } else if (n < 65536) {
        out += static_cast<char>(126);
        out += static_cast<char>((n >> 8) & 0xff);
        out += static_cast<char>(n & 0xff);
    } else {
        out += static_cast<char>(127);
        for (int i = 7; i >= 0; --i) out += static_cast<char>((static_cast<uint64_t>(n) >> (8 * i)) & 0xff);
    }
    out.append(payload);
    return out;
}

}  // namespace

std::array<uint8_t, 20> sha1(std::string_view data) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::string m(data);
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    m += static_cast<char>(0x80);
    while (m.size() % 64 != 56) m += '\0';
    for (int i = 7; i >= 0; --i) m += static_cast<char>((bits >> (8 * i)) & 0xff);
    for (size_t chunk = 0; chunk < m.size(); chunk += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            const auto* p = reinterpret_cast<const unsigned char*>(m.data() + chunk + 4 * i);
            w[i] = static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
            else f = b ^ c ^ d, k = 0xCA62C1D6;
            const uint32_t t = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    }
    std::array<uint8_t, 20> out{};
    for (int i = 0; i < 5; ++i)
        for (int k = 0; k < 4; ++k) out[static_cast<size_t>(4 * i + k)] = static_cast<uint8_t>((h[i] >> (24 - 8 * k)) & 0xff);
    return out;
}

std::string base64(std::string_view data) {
    static const char* const kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < data.size(); i += 3) {
        const uint32_t b0 = static_cast<unsigned char>(data[i]);
        const uint32_t b1 = i + 1 < data.size() ? static_cast<unsigned char>(data[i + 1]) : 0;
        const uint32_t b2 = i + 2 < data.size() ? static_cast<unsigned char>(data[i + 2]) : 0;
        const uint32_t n = b0 << 16 | b1 << 8 | b2;
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        out += i + 1 < data.size() ? kAlphabet[(n >> 6) & 63] : '=';
        out += i + 2 < data.size() ? kAlphabet[n & 63] : '=';
    }
    return out;
}

std::string websocket_accept(std::string_view key) {
    const auto digest = sha1(std::string(key) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
    return base64(std::string_view(reinterpret_cast<const char*>(digest.data()), digest.size()));
}

std::string websocket_text(std::string_view text) { return frame(0x1, text); }

void websocket_serve(int fd, std::string pending,
                     const std::function<bool(std::string_view message, std::string& reply)>& message) {
    constexpr size_t kMaxMessage = 64 * 1024;
    timeval wait{60, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    std::string data = std::move(pending), whole;
    uint8_t kind = 0;   // the message's own type (text or binary), from its first frame
    // At least `n` bytes in `data`, or false when the connection ends.
    const auto need = [&](size_t n) {
        char buffer[16384];
        while (data.size() < n) {
            const ssize_t got = ::recv(fd, buffer, sizeof buffer, 0);
            if (got <= 0) return false;
            data.append(buffer, static_cast<size_t>(got));
        }
        return true;
    };
    for (;;) {
        if (!need(2)) return;
        const auto b0 = static_cast<unsigned char>(data[0]), b1 = static_cast<unsigned char>(data[1]);
        const bool fin = b0 & 0x80, masked = b1 & 0x80;
        const uint8_t opcode = b0 & 0x0f;
        uint64_t length = b1 & 0x7f;
        size_t at = 2;
        if (length == 126) {
            if (!need(4)) return;
            length = static_cast<uint64_t>(static_cast<unsigned char>(data[2])) << 8 | static_cast<unsigned char>(data[3]);
            at = 4;
        } else if (length == 127) {
            if (!need(10)) return;
            length = 0;
            for (int i = 0; i < 8; ++i) length = length << 8 | static_cast<unsigned char>(data[static_cast<size_t>(2 + i)]);
            at = 10;
        }
        if (!masked || length > kMaxMessage || whole.size() + length > kMaxMessage) {   // a browser always masks
            send_all(fd, frame(0x8, std::string("\x03\xf1", 2)));                     // 1009: too big / 1002
            return;
        }
        if (!need(at + 4 + length)) return;
        const std::string key = data.substr(at, 4);
        std::string payload = data.substr(at + 4, static_cast<size_t>(length));
        for (size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>(payload[i] ^ key[i % 4]);
        data.erase(0, at + 4 + static_cast<size_t>(length));
        if (opcode == 0x8) {   // closing: say so back
            send_all(fd, frame(0x8, payload.substr(0, 2)));
            return;
        }
        if (opcode == 0x9) {
            if (!send_all(fd, frame(0xA, payload))) return;
            continue;
        }
        if (opcode == 0xA) continue;
        if (opcode == 0x1 || opcode == 0x2) {
            whole = payload;
            kind = opcode;
        } else if (opcode == 0x0 && kind) {
            whole += payload;
        } else {
            return;
        }
        if (!fin) continue;
        if (kind == 0x2) {   // binary: not for us
            whole.clear();
            kind = 0;
            continue;
        }
        kind = 0;
        std::string reply;
        const bool more = message(whole, reply);
        whole.clear();
        if (!reply.empty() && !send_all(fd, websocket_text(reply))) return;
        if (!more) {
            send_all(fd, frame(0x8, std::string("\x03\xe8", 2)));   // 1000: done
            return;
        }
    }
}

}  // namespace lite::host
