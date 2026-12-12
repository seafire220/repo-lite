#include "tls.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/bn.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace lite::host {

namespace {

constexpr const char* kCert = "phone-cert.pem";
constexpr const char* kKey = "phone-key.pem";
constexpr const char* kNames[] = {"companion.local", "companion"};

std::string openssl_error() {
    const unsigned long e = ERR_get_error();
    char text[256] = "";
    if (e) ERR_error_string_n(e, text, sizeof text);
    return text[0] ? text : "unknown error";
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream all;
    all << in.rdbuf();
    out = all.str();
    return true;
}

// Written whole beside it, then moved in place; the key readable by its owner alone.
bool write_file(const std::string& path, const std::string& data, bool secret) {
    const std::string fresh = path + ".new";
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << data;
        if (!out) return false;
    }
    if (secret) ::chmod(fresh.c_str(), 0600);
    return std::rename(fresh.c_str(), path.c_str()) == 0;
}

// Whether the certificate in `pem` runs for more than a month yet.
bool fresh_enough(const std::string& pem) {
    BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
    X509* x = bio ? PEM_read_bio_X509(bio, nullptr, nullptr, nullptr) : nullptr;
    BIO_free(bio);
    if (!x) return false;
    int days = 0, seconds = 0;
    const bool ok = ASN1_TIME_diff(&days, &seconds, nullptr, X509_get0_notAfter(x)) == 1 && days > kTlsRenewWithin;
    X509_free(x);
    return ok;
}

bool add_extension(X509* x, int nid, const std::string& value) {
    X509V3_CTX ctx;
    X509V3_set_ctx_nodb(&ctx);
    X509V3_set_ctx(&ctx, x, x, nullptr, nullptr, 0);
    X509_EXTENSION* ext = X509V3_EXT_conf_nid(nullptr, &ctx, nid, value.c_str());
    if (!ext) return false;
    const bool ok = X509_add_ext(x, ext, -1) == 1;
    X509_EXTENSION_free(ext);
    return ok;
}

std::string pem_of(const std::function<int(BIO*)>& write) {
    BIO* bio = BIO_new(BIO_s_mem());
    std::string out;
    if (bio && write(bio) == 1) {
        char* data = nullptr;
        const long n = BIO_get_mem_data(bio, &data);
        out.assign(data, static_cast<size_t>(n));
    }
    BIO_free(bio);
    return out;
}

bool make_certificate(const std::vector<std::string>& addresses, std::string& cert, std::string& key, std::string& why) {
    EVP_PKEY* pkey = EVP_EC_gen("P-256");
    X509* x = X509_new();
    BIGNUM* serial = BN_new();
    bool ok = pkey && x && serial && X509_set_version(x, 2) == 1 && BN_rand(serial, 127, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY) == 1 &&
              BN_to_ASN1_INTEGER(serial, X509_get_serialNumber(x)) && X509_gmtime_adj(X509_getm_notBefore(x), 0) &&
              X509_gmtime_adj(X509_getm_notAfter(x), static_cast<long>(kTlsDays) * 86400) && X509_set_pubkey(x, pkey) == 1;
    if (ok) {
        X509_NAME* name = X509_get_subject_name(x);
        ok = X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_UTF8,
                                        reinterpret_cast<const unsigned char*>("Character device on your home network"), -1, -1, 0) == 1 &&
             X509_set_issuer_name(x, name) == 1;
    }
    std::string alt;
    for (const char* n : kNames) alt += std::string(alt.empty() ? "" : ",") + "DNS:" + n;
    std::vector<std::string> seen;
    for (const auto& a : addresses)
        if (!a.empty() && std::find(seen.begin(), seen.end(), a) == seen.end()) {
            seen.push_back(a);
            alt += ",IP:" + a;
        }
    ok = ok && add_extension(x, NID_subject_alt_name, alt) && add_extension(x, NID_ext_key_usage, "serverAuth") &&
         add_extension(x, NID_key_usage, "critical,digitalSignature") && add_extension(x, NID_basic_constraints, "critical,CA:FALSE") &&
         X509_sign(x, pkey, EVP_sha256()) > 0;
    if (ok) {
        cert = pem_of([&](BIO* b) { return PEM_write_bio_X509(b, x); });
        key = pem_of([&](BIO* b) { return PEM_write_bio_PrivateKey(b, pkey, nullptr, nullptr, 0, nullptr, nullptr); });
        ok = !cert.empty() && !key.empty();
    }
    if (!ok) why = "the certificate could not be made: " + openssl_error();
    BN_free(serial);
    X509_free(x);
    EVP_PKEY_free(pkey);
    return ok;
}

bool send_all(int fd, std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n <= 0) return false;
        data.remove_prefix(static_cast<size_t>(n));
    }
    return true;
}

}  // namespace

bool ensure_certificate(const std::string& folder, const std::vector<std::string>& addresses, std::string& cert,
                        std::string& key, std::string& why) {
    const std::string cert_path = folder + "/" + kCert, key_path = folder + "/" + kKey;
    if (read_file(cert_path, cert) && read_file(key_path, key) && fresh_enough(cert)) return true;
    std::error_code e;
    std::filesystem::create_directories(folder, e);
    ::chmod(folder.c_str(), 0700);
    if (!make_certificate(addresses, cert, key, why)) return false;
    if (!write_file(key_path, key, true) || !write_file(cert_path, cert, false))
        return why = "the certificate could not be kept: " + std::string(std::strerror(errno)), false;
    return true;
}

struct TlsServer::Context {
    SSL_CTX* ctx = nullptr;
    std::atomic<int> open{0};
    ~Context() {
        if (ctx) SSL_CTX_free(ctx);
    }
};

std::unique_ptr<TlsServer> TlsServer::start(int port, bool home, const std::string& cert, const std::string& key, Serve serve,
                                            std::string& why) {
    std::unique_ptr<TlsServer> server(new TlsServer());
    server->context_ = std::make_shared<Context>();
    SSL_CTX* ctx = server->context_->ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) return why = "TLS could not start: " + openssl_error(), nullptr;
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    BIO* cert_bio = BIO_new_mem_buf(cert.data(), static_cast<int>(cert.size()));
    BIO* key_bio = BIO_new_mem_buf(key.data(), static_cast<int>(key.size()));
    X509* x = cert_bio ? PEM_read_bio_X509(cert_bio, nullptr, nullptr, nullptr) : nullptr;
    EVP_PKEY* pkey = key_bio ? PEM_read_bio_PrivateKey(key_bio, nullptr, nullptr, nullptr) : nullptr;
    const bool loaded = x && pkey && SSL_CTX_use_certificate(ctx, x) == 1 && SSL_CTX_use_PrivateKey(ctx, pkey) == 1 &&
                        SSL_CTX_check_private_key(ctx) == 1;
    X509_free(x);
    EVP_PKEY_free(pkey);
    BIO_free(cert_bio);
    BIO_free(key_bio);
    if (!loaded) return why = "the certificate could not be used: " + openssl_error(), nullptr;
    server->fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    const int yes = 1;
    setsockopt(server->fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(static_cast<uint16_t>(port));
    at.sin_addr.s_addr = home ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
    if (::bind(server->fd_, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0 || ::listen(server->fd_, 16) != 0) {
        why = "cannot listen on port " + std::to_string(port) + ": " + std::strerror(errno);
        ::close(server->fd_);
        return nullptr;
    }
    socklen_t size = sizeof at;
    ::getsockname(server->fd_, reinterpret_cast<sockaddr*>(&at), &size);
    server->port_ = ntohs(at.sin_port);
    server->serve_ = std::move(serve);
    TlsServer* self = server.get();
    server->thread_ = std::thread([self] { self->run(); });
    return server;
}

TlsServer::~TlsServer() {
    quit_ = true;
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
}

void TlsServer::run() {
    while (!quit_) {
        timeval wait{0, 200000};
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(fd_, &ready);
        if (::select(fd_ + 1, &ready, nullptr, nullptr, &wait) <= 0) continue;
        sockaddr_storage peer{};
        socklen_t size = sizeof peer;
        const int client = ::accept(fd_, reinterpret_cast<sockaddr*>(&peer), &size);
        if (client < 0) continue;
        if (context_->open.load() >= 32) {
            ::close(client);
            continue;
        }
        char text[INET6_ADDRSTRLEN] = "";
        if (peer.ss_family == AF_INET) inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in&>(peer).sin_addr, text, sizeof text);
        timeval patience{30, 0};
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
        ++context_->open;
        // Each connection keeps the context (and so the certificate) for as long as it lasts.
        std::thread([context = context_, serve = serve_, client, remote = std::string(text)] {
            SSL* ssl = SSL_new(context->ctx);
            if (ssl && SSL_set_fd(ssl, client) == 1 && SSL_accept(ssl) == 1) {
                Connection c;
                c.read = [ssl](char* buffer, size_t n) { return static_cast<long>(SSL_read(ssl, buffer, static_cast<int>(n))); };
                c.write = [ssl](std::string_view data) {
                    while (!data.empty()) {
                        const int n = SSL_write(ssl, data.data(), static_cast<int>(data.size()));
                        if (n <= 0) return false;
                        data.remove_prefix(static_cast<size_t>(n));
                    }
                    return true;
                };
                c.patience = [client](int seconds) {
                    timeval wait{seconds, 0};
                    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
                };
                serve(c, remote);
                SSL_shutdown(ssl);
            }
            if (ssl) SSL_free(ssl);
            ::close(client);
            --context->open;
        }).detach();
    }
}

}  // namespace lite::host
