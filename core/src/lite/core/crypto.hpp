// The little cryptography the settings page needs: SHA-256 (FIPS 180-4), HMAC-SHA256 (RFC 2104), PBKDF2 (RFC 8018)
// for the page's password, and random bytes for its sessions. Standard keeps its password with scrypt, which needs
// 16 MB of memory a try; Lite uses PBKDF2-HMAC-SHA256, small and quick enough for the chip, and as slow to guess for
// each try as it can afford.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace lite::core::crypto {

using Digest = std::array<uint8_t, 32>;

class Sha256 {
public:
    Sha256();
    void update(std::string_view data);
    void update(std::span<const uint8_t> data);
    Digest finish();

private:
    std::array<uint32_t, 8> h_;
    std::array<uint8_t, 64> block_{};
    size_t used_ = 0;
    uint64_t bytes_ = 0;
    void compress(const uint8_t* block);
};

Digest sha256(std::string_view data);
Digest hmac_sha256(std::string_view key, std::string_view data);
std::string pbkdf2_sha256(std::string_view password, std::string_view salt, uint32_t iterations, size_t length);

// Random bytes from the best source there is (the board's hardware generator; the system's on a computer).
void random_bytes(std::span<uint8_t> out);
std::string random_token(size_t bytes = 32);   // hex
// Base64 (RFC 4648), as PEM files hold it: what is not of the alphabet (line ends) is passed over; false if broken.
bool base64_decode(std::string_view text, std::string& out);
// A certificate's SHA-256 fingerprint as phones show it (AB:CD:...), from its PEM; "" if it cannot be read.
std::string certificate_fingerprint(std::string_view pem);

std::string hex(std::string_view bytes);
std::string hex(const Digest& d);
bool unhex(std::string_view text, std::string& out);
// Equal, in a time that does not depend on where they differ.
bool same(std::string_view a, std::string_view b);

}  // namespace lite::core::crypto
