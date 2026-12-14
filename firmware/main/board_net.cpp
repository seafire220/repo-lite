#include "board_net.hpp"

#include <vector>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

namespace lite::firmware {

namespace {

const char* TAG = "net";
constexpr int kPatienceMs = 60000;   // a voice or model may pause this long between pieces

esp_http_client_method_t method_of(const std::string& m) {
    if (m == "GET") return HTTP_METHOD_GET;
    if (m == "PUT") return HTTP_METHOD_PUT;
    if (m == "DELETE") return HTTP_METHOD_DELETE;
    if (m == "PATCH") return HTTP_METHOD_PATCH;
    if (m == "HEAD") return HTTP_METHOD_HEAD;
    return HTTP_METHOD_POST;
}

}  // namespace

core::Answer BoardNet::send(const core::Request& r, const Body& on_body, const std::atomic<bool>& stop) {
    esp_http_client_config_t config{};
    config.url = r.url.c_str();
    config.method = method_of(r.method);
    config.timeout_ms = kPatienceMs;
    config.buffer_size = 4096;
    config.buffer_size_tx = 4096;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.keep_alive_enable = false;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return {0, "the request could not be made"};
    struct Close {
        esp_http_client_handle_t c;
        ~Close() {
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
        }
    } close{client};
    for (const auto& [name, value] : r.headers) esp_http_client_set_header(client, name.c_str(), value.c_str());
    // A GET is followed where it is sent on (GitHub sends a release's files from elsewhere), as a browser follows it,
    // at most five times and only to an https address; nothing but Accept and User-Agent goes along (a key is never
    // sent on to another server).
    const bool follow = r.method == "GET";
    int status = 0;
    for (int moves = 0;; ++moves) {
        if (const esp_err_t e = esp_http_client_open(client, static_cast<int>(r.body.size())); e != ESP_OK)
            return {0, std::string("could not connect (") + esp_err_to_name(e) + ")"};
        for (size_t sent = 0; sent < r.body.size();) {
            if (stop.load()) return {0, "stopped"};
            const int n = esp_http_client_write(client, r.body.data() + sent, static_cast<int>(r.body.size() - sent));
            if (n <= 0) return {0, "the request could not be sent"};
            sent += static_cast<size_t>(n);
        }
        if (esp_http_client_fetch_headers(client) < 0) return {0, "no reply"};
        status = esp_http_client_get_status_code(client);
        const bool moved = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
        if (!follow || !moved || moves >= 5 || stop.load()) break;
        if (esp_http_client_set_redirection(client) != ESP_OK) break;   // (nowhere given, or not https: that is the answer)
        char rest[256];
        while (esp_http_client_read(client, rest, sizeof rest) > 0) {
        }
        for (const auto& [name, value] : r.headers)
            if (name != "Accept" && name != "User-Agent") esp_http_client_delete_header(client, name.c_str());
    }
    std::vector<char> buffer(4096);
    for (;;) {
        if (stop.load()) return {0, "stopped"};
        const int n = esp_http_client_read(client, buffer.data(), static_cast<int>(buffer.size()));
        if (n < 0) return {0, "the reply was cut off"};
        if (n == 0) {
            if (esp_http_client_is_complete_data_received(client)) break;
            if (esp_http_client_get_errno(client) == 0 || esp_http_client_is_chunked_response(client)) break;
            return {0, "the reply was cut off"};
        }
        if (!on_body(status, std::string_view(buffer.data(), static_cast<size_t>(n)))) break;
    }
    ESP_LOGD(TAG, "%s: %d", r.describe().c_str(), status);   // (describe() leaves the key out)
    return {status, ""};
}

}  // namespace lite::firmware
