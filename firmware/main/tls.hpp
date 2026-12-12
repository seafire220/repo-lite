// The live camera's HTTPS on the board: its certificate, made on the device with mbedTLS (ESP-IDF's, Apache-2.0), as
// Standard's tls.py makes one with openssl and lite-host serve with OpenSSL (host/tls.*): self-signed, P-256, SHA-256,
// 825 days, the device's names and address in subjectAltName, for server authentication; made again a month before
// it runs out. The key stays in the device's settings folder on the card; backups leave it out.
#pragma once

#include <string>
#include <vector>

namespace lite::firmware {

// The certificate and key (PEM) in `folder`, made again if missing or within a month of running out. False, with
// why (among the reasons: the clock not set yet, so no dates could be written).
bool ensure_certificate(const std::string& folder, const std::vector<std::string>& addresses, std::string& cert,
                        std::string& key, std::string& why);

}  // namespace lite::firmware
