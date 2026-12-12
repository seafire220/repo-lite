#include "lite/core/crypto.hpp"

#include <cstring>
#include <random>

#if defined(ESP_PLATFORM)
#include "esp_random.h"
#elif defined(__linux__)
#include <sys/random.h>
#endif

namespace lite::core::crypto {

namespace {

constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

constexpr uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

}  // namespace

Sha256::Sha256() : h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19} {}

void Sha256::compress(const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = static_cast<uint32_t>(p[4 * i]) << 24 | static_cast<uint32_t>(p[4 * i + 1]) << 16 |
               static_cast<uint32_t>(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
        const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    h_[0] += a, h_[1] += b, h_[2] += c, h_[3] += d, h_[4] += e, h_[5] += f, h_[6] += g, h_[7] += h;
}

void Sha256::update(std::span<const uint8_t> data) {
    bytes_ += data.size();
    for (uint8_t byte : data) {
        block_[used_++] = byte;
        if (used_ == 64) {
            compress(block_.data());
            used_ = 0;
        }
    }
}

void Sha256::update(std::string_view data) {
    update(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(data.data()), data.size()));
}

Digest Sha256::finish() {
    const uint64_t bits = bytes_ * 8;
    const uint8_t one = 0x80, zero = 0;
    update(std::span<const uint8_t>(&one, 1));
    while (used_ != 56) update(std::span<const uint8_t>(&zero, 1));
    uint8_t length[8];
    for (int i = 0; i < 8; ++i) length[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
    update(std::span<const uint8_t>(length, 8));
    Digest out;
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 4; ++k) out[static_cast<size_t>(4 * i + k)] = static_cast<uint8_t>(h_[static_cast<size_t>(i)] >> (24 - 8 * k));
    return out;
}

Digest sha256(std::string_view data) {
    Sha256 s;
    s.update(data);
    return s.finish();
}

Digest hmac_sha256(std::string_view key_in, std::string_view data) {
    std::string key(key_in);
    if (key.size() > 64) {
        const Digest d = sha256(key);
        key.assign(reinterpret_cast<const char*>(d.data()), d.size());
    }
    key.resize(64, '\0');
    std::string inner(64, '\0'), outer(64, '\0');
    for (size_t i = 0; i < 64; ++i) {
        inner[i] = static_cast<char>(key[i] ^ 0x36);
        outer[i] = static_cast<char>(key[i] ^ 0x5c);
    }
    Sha256 in;
    in.update(inner);
    in.update(data);
    const Digest first = in.finish();
    Sha256 out;
    out.update(outer);
    out.update(std::string_view(reinterpret_cast<const char*>(first.data()), first.size()));
    return out.finish();
}

std::string pbkdf2_sha256(std::string_view password, std::string_view salt, uint32_t iterations, size_t length) {
    std::string out;
    for (uint32_t block = 1; out.size() < length; ++block) {
        std::string s(salt);
        for (int k = 3; k >= 0; --k) s += static_cast<char>((block >> (8 * k)) & 0xFF);
        Digest u = hmac_sha256(password, s), t = u;
        for (uint32_t i = 1; i < iterations; ++i) {
            u = hmac_sha256(password, std::string_view(reinterpret_cast<const char*>(u.data()), u.size()));
            for (size_t j = 0; j < t.size(); ++j) t[j] ^= u[j];
        }
        out.append(reinterpret_cast<const char*>(t.data()), std::min(t.size(), length - out.size()));
    }
    return out;
}

void random_bytes(std::span<uint8_t> out) {
#if defined(ESP_PLATFORM)
    esp_fill_random(out.data(), out.size());
#elif defined(__linux__)
    size_t got = 0;
    while (got < out.size()) {
        const ssize_t n = getrandom(out.data() + got, out.size() - got, 0);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    if (got == out.size()) return;
    std::random_device device;
    for (auto& b : out) b = static_cast<uint8_t>(device());
#else
    std::random_device device;
    for (auto& b : out) b = static_cast<uint8_t>(device());
#endif
}

bool base64_decode(std::string_view text, std::string& out) {
    out.clear();
    uint32_t bits = 0;
    int count = 0, padding = 0;
    for (char c : text) {
        int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') {
            ++padding;
            continue;
        } else {
            continue;   // line ends and spaces
        }
        if (padding) return false;   // nothing after the padding
        bits = (bits << 6) | static_cast<uint32_t>(v);
        if (++count == 4) {
            out += static_cast<char>((bits >> 16) & 0xff);
            out += static_cast<char>((bits >> 8) & 0xff);
            out += static_cast<char>(bits & 0xff);
            bits = 0;
            count = 0;
        }
    }
    if (count == 1) return false;
    if (count == 2) out += static_cast<char>((bits >> 4) & 0xff);
    if (count == 3) {
        out += static_cast<char>((bits >> 10) & 0xff);
        out += static_cast<char>((bits >> 2) & 0xff);
    }
    return true;
}

std::string certificate_fingerprint(std::string_view pem) {
    constexpr std::string_view begin = "-----BEGIN CERTIFICATE-----", end = "-----END CERTIFICATE-----";
    const size_t from = pem.find(begin), to = pem.find(end);
    std::string der;
    if (from == std::string_view::npos || to == std::string_view::npos || to < from ||
        !base64_decode(pem.substr(from + begin.size(), to - from - begin.size()), der) || der.empty())
        return "";
    const Digest digest = sha256(der);
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (size_t i = 0; i < digest.size(); ++i) {
        if (i) out += ':';
        out += digits[digest[i] >> 4];
        out += digits[digest[i] & 15];
    }
    return out;
}

std::string random_token(size_t bytes) {
    std::string raw(bytes, '\0');
    random_bytes(std::span<uint8_t>(reinterpret_cast<uint8_t*>(raw.data()), raw.size()));
    return hex(raw);
}

std::string hex(std::string_view bytes) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string hex(const Digest& d) { return hex(std::string_view(reinterpret_cast<const char*>(d.data()), d.size())); }

bool unhex(std::string_view text, std::string& out) {
    out.clear();
    if (text.size() % 2) return false;
    auto nibble = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < text.size(); i += 2) {
        const int hi = nibble(text[i]), lo = nibble(text[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out += static_cast<char>(hi << 4 | lo);
    }
    return true;
}

bool same(std::string_view a, std::string_view b) {
    unsigned diff = static_cast<unsigned>(a.size() ^ b.size());
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i)
        diff |= static_cast<unsigned>(static_cast<unsigned char>(i < a.size() ? a[i] : 0) ^ static_cast<unsigned char>(i < b.size() ? b[i] : 0));
    return diff == 0;
}

}  // namespace lite::core::crypto
