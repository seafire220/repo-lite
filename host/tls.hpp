// The live camera's HTTPS on a computer (lite-host serve), with OpenSSL: Standard's tls.py, which the board does with
// mbedTLS (firmware/main/tls.*). A phone's browser lets a page use its camera live only over a secure connection, and
// a device on a home network has no certificate a phone already trusts, so it makes its own (self-signed) the first
// time the owner turns the live camera on: phones warn about it once. Made to the rules phones apply to every server
// certificate (Apple's: at most 825 days, the names in subjectAltName, for server authentication, SHA-256, P-256),
// and made again a month before it runs out. The key stays in the device's settings folder; backups leave it out.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "connection.hpp"

namespace lite::host {

constexpr int kTlsDays = 825, kTlsRenewWithin = 30;

// The certificate and key (PEM) in `folder`, made again if missing or within a month of running out; the device's
// names and `addresses` in it. False, with why.
bool ensure_certificate(const std::string& folder, const std::vector<std::string>& addresses, std::string& cert,
                        std::string& key, std::string& why);

// HTTPS on `port` (every address with `home`, else this computer's own), each connection handed to `serve` once
// its handshake is done.
class TlsServer {
public:
    using Serve = std::function<void(Connection& c, const std::string& remote)>;
    static std::unique_ptr<TlsServer> start(int port, bool home, const std::string& cert, const std::string& key, Serve serve,
                                            std::string& why);
    ~TlsServer();   // stops taking connections (those open finish by themselves)
    TlsServer(const TlsServer&) = delete;
    TlsServer& operator=(const TlsServer&) = delete;
    int port() const { return port_; }

private:
    TlsServer() = default;
    void run();
    struct Context;
    std::shared_ptr<Context> context_;
    int fd_ = -1, port_ = 0;
    Serve serve_;
    std::atomic<bool> quit_{false};
    std::thread thread_;
};

}  // namespace lite::host
