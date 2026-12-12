#include "tls.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "lite/core/files.hpp"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"

namespace lite::firmware {

namespace {

constexpr int kDays = 825, kRenewWithin = 30;
constexpr const char* kCert = "phone-cert.pem";
constexpr const char* kKey = "phone-key.pem";
constexpr const char* kNames[] = {"companion.local", "companion"};
constexpr const char* kSubject = "CN=Character device on your home network";

// "YYYYMMDDhhmmss", as mbedTLS writes a certificate's dates.
std::string stamp(std::time_t t) {
    std::tm utc{};
    gmtime_r(&t, &utc);
    char text[64];   // (room for any int, as the compiler cannot know the fields are small)
    std::snprintf(text, sizeof text, "%04d%02d%02d%02d%02d%02d", utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour,
                  utc.tm_min, utc.tm_sec);
    return text;
}

// Whether the certificate in `pem` runs for more than a month yet.
bool fresh_enough(const std::string& pem) {
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    bool ok = mbedtls_x509_crt_parse(&crt, reinterpret_cast<const unsigned char*>(pem.c_str()), pem.size() + 1) == 0;
    if (ok) {
        const std::string until = stamp(std::time(nullptr) + static_cast<std::time_t>(kRenewWithin) * 86400);
        char ends[64];
        const mbedtls_x509_time& v = crt.valid_to;
        std::snprintf(ends, sizeof ends, "%04d%02d%02d%02d%02d%02d", v.year, v.mon, v.day, v.hour, v.min, v.sec);
        ok = std::string(ends) > until;
    }
    mbedtls_x509_crt_free(&crt);
    return ok;
}

// The subjectAltName extension's value: the device's names, and its addresses (IPv4 or IPv6, as written).
std::string alt_names(const std::vector<std::string>& addresses) {
    std::string names;
    for (const char* n : kNames) {
        names += static_cast<char>(0x82);   // [2] dNSName
        names += static_cast<char>(std::strlen(n));
        names += n;
    }
    for (const auto& a : addresses) {
        unsigned b[4];
        char tail;
        if (std::sscanf(a.c_str(), "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &tail) == 4 && b[0] < 256 && b[1] < 256 &&
            b[2] < 256 && b[3] < 256) {
            names += static_cast<char>(0x87);   // [7] iPAddress
            names += static_cast<char>(4);
            for (unsigned x : b) names += static_cast<char>(x);
        }
    }
    std::string out;
    out += static_cast<char>(0x30);   // SEQUENCE (short: well under 128 bytes for a few names)
    out += static_cast<char>(names.size());
    return out + names;
}

}  // namespace

bool ensure_certificate(const std::string& folder, const std::vector<std::string>& addresses, std::string& cert,
                        std::string& key, std::string& why) {
    const std::string cert_path = core::files::join(folder, kCert), key_path = core::files::join(folder, kKey);
    if (core::files::read(cert_path, cert) && core::files::read(key_path, key) && fresh_enough(cert)) return true;
    const std::time_t now = std::time(nullptr);
    if (now < 1735689600)   // before 2025: the clock has not been set from the internet yet
        return why = "the device's clock is not set yet (it sets itself once it is on the internet): try again in a minute", false;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_pk_context pk;
    mbedtls_x509write_cert crt;
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_pk_init(&pk);
    mbedtls_x509write_crt_init(&crt);
    static constexpr unsigned char kPersonal[] = "lite live camera";
    std::array<unsigned char, 16> serial{};
    static constexpr unsigned char kServerAuth[] = {0x30, 0x0A, 0x06, 0x08, 0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
    const std::string alt = alt_names(addresses);
    std::array<unsigned char, 2048> cert_pem{}, key_pem{};
    int e = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, kPersonal, sizeof kPersonal - 1);
    if (!e) e = mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
    if (!e) e = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), mbedtls_ctr_drbg_random, &drbg);
    if (!e) e = mbedtls_ctr_drbg_random(&drbg, serial.data(), serial.size());
    if (!e) {
        serial[0] &= 0x7f;   // a positive number
        serial[0] |= 0x01;   // and not a short one
        mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&crt, &pk);
        mbedtls_x509write_crt_set_issuer_key(&crt, &pk);
        e = mbedtls_x509write_crt_set_serial_raw(&crt, serial.data(), serial.size());
    }
    if (!e) e = mbedtls_x509write_crt_set_subject_name(&crt, kSubject);
    if (!e) e = mbedtls_x509write_crt_set_issuer_name(&crt, kSubject);
    if (!e) e = mbedtls_x509write_crt_set_validity(&crt, stamp(now).c_str(), stamp(now + static_cast<std::time_t>(kDays) * 86400).c_str());
    if (!e) e = mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1);
    if (!e) e = mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
    if (!e)
        e = mbedtls_x509write_crt_set_extension(&crt, MBEDTLS_OID_EXTENDED_KEY_USAGE, MBEDTLS_OID_SIZE(MBEDTLS_OID_EXTENDED_KEY_USAGE), 0,
                                                kServerAuth, sizeof kServerAuth);
    if (!e)
        e = mbedtls_x509write_crt_set_extension(&crt, MBEDTLS_OID_SUBJECT_ALT_NAME, MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), 0,
                                                reinterpret_cast<const unsigned char*>(alt.data()), alt.size());
    if (!e) e = mbedtls_x509write_crt_pem(&crt, cert_pem.data(), cert_pem.size(), mbedtls_ctr_drbg_random, &drbg);
    if (!e) e = mbedtls_pk_write_key_pem(&pk, key_pem.data(), key_pem.size());
    if (!e) {
        cert = reinterpret_cast<const char*>(cert_pem.data());
        key = reinterpret_cast<const char*>(key_pem.data());
    }
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&pk);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    if (e) {
        char text[96];
        std::snprintf(text, sizeof text, "the certificate could not be made (mbedTLS -0x%04x)", static_cast<unsigned>(-e));
        return why = text, false;
    }
    core::files::make_dirs(folder);
    if (!core::files::write(key_path, key) || !core::files::write(cert_path, cert))
        return why = "the certificate could not be kept on the card", false;
    return true;
}

}  // namespace lite::firmware
