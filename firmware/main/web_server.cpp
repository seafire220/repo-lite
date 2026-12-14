#include "web_server.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

#include "esp_heap_caps.h"
#include "lite/core/updates.hpp"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "tls.hpp"
#include "lwip/sockets.h"
#include "sdkconfig.h"

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");
extern const char app_js_start[] asm("_binary_app_js_start");
extern const char app_js_end[] asm("_binary_app_js_end");
extern const char style_css_start[] asm("_binary_style_css_start");
extern const char style_css_end[] asm("_binary_style_css_end");
extern const char licences_start[] asm("_binary_05_licences_md_start");
extern const char licences_end[] asm("_binary_05_licences_md_end");
extern const char record_html_start[] asm("_binary_record_html_start");
extern const char record_html_end[] asm("_binary_record_html_end");
extern const char record_js_start[] asm("_binary_record_js_start");
extern const char record_js_end[] asm("_binary_record_js_end");
extern const char record_css_start[] asm("_binary_record_css_start");
extern const char record_css_end[] asm("_binary_record_css_end");

namespace lite::firmware {

namespace {

const char* TAG = "web";

// Which server a request came to: the settings page's (plain, port 80), or the live camera's HTTPS (port 443),
// which answers the phone's pages alone.
struct Site {
    core::Web* web = nullptr;
    bool phone_only = false;
};
Site plain_site, secure_site;
constexpr size_t kMaxBody = 48u << 20;   // a character file at its largest (the core says so too)

std::string_view text(const char* start, const char* end) {
    std::string_view t(start, static_cast<size_t>(end - start));
    while (!t.empty() && t.back() == '\0') t.remove_suffix(1);   // EMBED_TXTFILES ends each with a NUL
    return t;
}

const char* method_name(int method) {
    switch (method) {
        case HTTP_GET: return "GET";
        case HTTP_POST: return "POST";
        case HTTP_PUT: return "PUT";
        case HTTP_DELETE: return "DELETE";
        case HTTP_HEAD: return "HEAD";
        default: return "OTHER";
    }
}

const char* status_line(int status) {
    switch (status) {
        case 200: return "200 OK";
        case 304: return "304 Not Modified";
        case 400: return "400 Bad Request";
        case 401: return "401 Unauthorized";
        case 403: return "403 Forbidden";
        case 404: return "404 Not Found";
        case 409: return "409 Conflict";
        case 413: return "413 Payload Too Large";
        case 429: return "429 Too Many Requests";
        case 501: return "501 Not Implemented";
        case 503: return "503 Service Unavailable";
        default: return status < 500 ? "400 Bad Request" : "500 Internal Server Error";
    }
}

// Who asked: the address the request came from, as the core checks it (home network only). An IPv4 caller reaching
// the server's IPv6 socket is written as its IPv4 address; an IPv6 one in lower case.
std::string remote_of(httpd_req_t* req) {
    const int fd = httpd_req_to_sockfd(req);
    sockaddr_storage addr{};
    socklen_t size = sizeof addr;
    if (getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &size) != 0) return "";
    char out[64] = "";
    if (addr.ss_family == AF_INET) {
        inet_ntoa_r(reinterpret_cast<sockaddr_in&>(addr).sin_addr, out, sizeof out - 1);
    }
#if CONFIG_LWIP_IPV6
    else if (addr.ss_family == AF_INET6) {
        const auto& a6 = reinterpret_cast<sockaddr_in6&>(addr).sin6_addr;
        const auto* b = reinterpret_cast<const uint8_t*>(&a6);
        bool mapped = b[10] == 0xff && b[11] == 0xff;
        for (int i = 0; i < 10; ++i) mapped = mapped && b[i] == 0;
        if (mapped) std::snprintf(out, sizeof out, "%u.%u.%u.%u", b[12], b[13], b[14], b[15]);
        else inet6_ntoa_r(a6, out, sizeof out - 1);
    }
#endif
    std::string text(out);
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// The request as the core takes it, but for its body.
core::HttpRequest request_of(httpd_req_t* req) {
    core::HttpRequest r;
    r.phone_only = static_cast<Site*>(req->user_ctx)->phone_only;
    r.method = method_name(req->method);
    const std::string_view uri(req->uri);
    const size_t q = uri.find('?');
    r.path = std::string(uri.substr(0, q));
    r.query = q == std::string_view::npos ? "" : std::string(uri.substr(q + 1));
    r.remote = remote_of(req);
    // The server keeps the headers unread: the few the core looks at, by name (Host for the links a phone opens and
    // the recorder page's policy; If-None-Match for the recorder's files a phone already has; Origin for the live
    // camera's WebSocket, which only the recorder's own page may open).
    for (const char* name : {"Cookie", "X-Companion", "Content-Type", "Host", "If-None-Match", "Origin"}) {
        const size_t length = httpd_req_get_hdr_value_len(req, name);
        if (!length) continue;
        std::string value(length + 1, '\0');
        if (httpd_req_get_hdr_value_str(req, name, value.data(), value.size()) != ESP_OK) continue;
        value.resize(length);
        std::string key(name);
        for (auto& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        r.headers[key] = value;
    }
    return r;
}

// ----- the phone's live camera (Copy me): a WebSocket at /r/CODE/live. The server answers the handshake itself, then
// calls live_socket with the opening request (the core says whether it may stay open) and again for each frame.

constexpr const char* kLiveUri = "/r/*/live";

struct LiveSession {
    std::shared_ptr<core::HttpResponse::WebSocket> socket;
};

void end_live(void* context) {   // the connection closed, however it ended
    auto* session = static_cast<LiveSession*>(context);
    if (session->socket && session->socket->closed) session->socket->closed();
    delete session;
}

esp_err_t live_socket(httpd_req_t* req) {
    core::Web* web = static_cast<Site*>(req->user_ctx)->web;
    if (req->method == HTTP_GET) {
        const core::HttpResponse out = web->handle(request_of(req));
        if (!out.socket) return ESP_FAIL;   // a link that has ended, another site's page: closed again
        req->sess_ctx = new LiveSession{out.socket};
        req->free_ctx = end_live;
        return ESP_OK;
    }
    auto* session = static_cast<LiveSession*>(req->sess_ctx);
    httpd_ws_frame_t frame = {};
    if (httpd_ws_recv_frame(req, &frame, 0) != ESP_OK || frame.len > 64 * 1024) return ESP_FAIL;
    std::string message(frame.len, '\0');
    frame.payload = reinterpret_cast<uint8_t*>(message.data());
    if (frame.len && httpd_ws_recv_frame(req, &frame, frame.len) != ESP_OK) return ESP_FAIL;
    if (frame.type != HTTPD_WS_TYPE_TEXT || !session || !session->socket || !session->socket->message) return ESP_OK;
    std::string reply;
    const bool more = session->socket->message(message, reply);
    if (!reply.empty()) {
        httpd_ws_frame_t answer_frame = {};
        answer_frame.type = HTTPD_WS_TYPE_TEXT;
        answer_frame.final = true;
        answer_frame.payload = reinterpret_cast<uint8_t*>(reply.data());
        answer_frame.len = reply.size();
        if (httpd_ws_send_frame(req, &answer_frame) != ESP_OK) return ESP_FAIL;
    }
    return more ? ESP_OK : ESP_FAIL;   // done: the server closes the connection
}

// httpd's wildcards, and /r/*/live for the live camera (a '*' in the middle, which httpd's own matcher cannot do).
bool match_uri(const char* reference, const char* uri, size_t match_upto) {
    if (std::strcmp(reference, kLiveUri) == 0) {
        const std::string_view u(uri, match_upto);
        return u.size() > 8 && u.substr(0, 3) == "/r/" && u.substr(u.size() - 5) == "/live" && u.find('/', 3) == u.size() - 5;
    }
    return httpd_uri_match_wildcard(reference, uri, match_upto);
}

esp_err_t send_answer(httpd_req_t* req, const core::HttpResponse& out);

// A body written to the card as it arrives (an update file): 0 when all of it is there, 1 when the caller went away,
// 2 when the card would not take it.
int receive_to_file(httpd_req_t* req, const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return 2;
    std::unique_ptr<char[]> buffer(new char[16 * 1024]);
    int outcome = 0;
    for (size_t got = 0; got < req->content_len && outcome == 0;) {
        const int n = httpd_req_recv(req, buffer.get(), std::min<size_t>(16 * 1024, req->content_len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;   // slow Wi-Fi: wait for more
        if (n <= 0) outcome = 1;
        else if (std::fwrite(buffer.get(), 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) outcome = 2;
        else got += static_cast<size_t>(n);
    }
    if (std::fclose(f) != 0 && outcome == 0) outcome = 2;
    if (outcome != 0) std::remove(path.c_str());
    return outcome;
}

esp_err_t refuse(httpd_req_t* req, int status, const char* why) {
    httpd_resp_set_status(req, status_line(status));
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, why);
    return ESP_OK;
}

esp_err_t answer(httpd_req_t* req) {
    core::Web* web = static_cast<Site*>(req->user_ctx)->web;
    core::HttpRequest r = request_of(req);
    // An update file goes to the card as it arrives (it is larger than the memory there may be room for).
    if (const std::string spool = web->spool(r); !spool.empty()) {
        if (req->content_len > core::updates::kMaxUpdate) return refuse(req, 413, "the update file is too large");
        const int got = receive_to_file(req, spool);
        if (got == 1) return ESP_FAIL;   // the caller went away
        if (got == 2) return refuse(req, 507, "there is not enough room on the card for this update");
        r.body_file = spool;
        return send_answer(req, web->handle(r));
    }
    if (req->content_len > kMaxBody) {
        httpd_resp_set_status(req, status_line(413));
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_sendstr(req, "the character file is too large");
        return ESP_OK;
    }
    // Read into memory (PSRAM). Refused, rather than the board stopping (it has no exceptions to catch), when there is
    // no room for it and the work the core does with it: a character file is unpacked beside itself.
    const size_t room = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (req->content_len * 2 + (1u << 20) > room) {
        httpd_resp_set_status(req, status_line(503));
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        const std::string why = "the device has no room for a file this large just now (" + std::to_string(room >> 20) +
                                " MB free; a file of up to half that can be sent)";
        httpd_resp_sendstr(req, why.c_str());
        return ESP_OK;
    }
    r.body.resize(req->content_len);
    for (size_t got = 0; got < req->content_len;) {
        const int n = httpd_req_recv(req, r.body.data() + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;   // slow Wi-Fi: wait for more
        if (n <= 0) return ESP_FAIL;                  // the caller went away
        got += static_cast<size_t>(n);
    }
    return send_answer(req, web->handle(r));
}

esp_err_t send_answer(httpd_req_t* req, const core::HttpResponse& out) {   // (kept until sent: the server holds pointers into it)
    httpd_resp_set_status(req, status_line(out.status));
    httpd_resp_set_type(req, out.type.c_str());
    for (const auto& [name, value] : out.headers) httpd_resp_set_hdr(req, name.c_str(), value.c_str());
    if (!out.stream) return httpd_resp_send(req, out.body.data(), static_cast<ssize_t>(out.body.size()));
    // A streamed answer (a backup): in chunks as it is made, so it never has to fit in memory whole.
    bool open = true;
    out.stream([&](std::string_view piece) {
        if (!piece.empty() && open) open = httpd_resp_send_chunk(req, piece.data(), static_cast<ssize_t>(piece.size())) == ESP_OK;
        return open;
    });
    if (!open) return ESP_FAIL;
    return httpd_resp_send_chunk(req, nullptr, 0);
}

}  // namespace

core::Web::Page page_files() {
    return [](const std::string& name, std::string& body) {
        std::string_view t;
        if (name == "index.html") t = text(index_html_start, index_html_end);
        else if (name == "app.js") t = text(app_js_start, app_js_end);
        else if (name == "style.css") t = text(style_css_start, style_css_end);
        else if (name == "licences.txt") t = text(licences_start, licences_end);
        else if (name == "record.html") t = text(record_html_start, record_html_end);
        else if (name == "record.js") t = text(record_js_start, record_js_end);
        else if (name == "record.css") t = text(record_css_start, record_css_end);
        else return false;
        body.assign(t);
        return true;
    };
}

namespace {

// The live camera's WebSocket and every page, on `server`, for `site`.
bool register_handlers(httpd_handle_t server, Site& site, std::string& why) {
    httpd_uri_t live = {};   // the live camera's WebSocket first: handlers are matched in the order registered
    live.uri = kLiveUri;
    live.method = HTTP_GET;
    live.handler = live_socket;
    live.user_ctx = &site;
    live.is_websocket = true;
    if (const esp_err_t e = httpd_register_uri_handler(server, &live); e != ESP_OK) return why = esp_err_to_name(e), false;
    for (const httpd_method_t method : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
        httpd_uri_t uri = {};
        uri.uri = "/*";
        uri.method = method;
        uri.handler = answer;
        uri.user_ctx = &site;
        if (const esp_err_t e = httpd_register_uri_handler(server, &uri); e != ESP_OK) return why = esp_err_to_name(e), false;
    }
    return true;
}

// The live camera's HTTPS while on: its server, and the certificate and key it was started with.
httpd_handle_t secure_server = nullptr;
std::string secure_cert, secure_key;

}  // namespace

void offer_https(core::Web& web, std::string folder) {
    secure_site = Site{&web, true};
    web.https.start = [folder](const std::vector<std::string>& addresses, std::string& cert, int& port, std::string& why) {
        if (secure_server) return why = "it is on already", false;
        if (!ensure_certificate(folder, addresses, secure_cert, secure_key, why)) return false;
        httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
        config.servercert = reinterpret_cast<const uint8_t*>(secure_cert.c_str());
        config.servercert_len = secure_cert.size() + 1;
        config.prvtkey_pem = reinterpret_cast<const uint8_t*>(secure_key.c_str());
        config.prvtkey_len = secure_key.size() + 1;
        config.port_secure = 443;
        config.httpd.uri_match_fn = match_uri;
        config.httpd.stack_size = 24 * 1024;
        config.httpd.ctrl_port = ESP_HTTPD_DEF_CTRL_PORT + 1;   // the settings page's server has the usual one
        config.httpd.max_open_sockets = 3;                       // each TLS connection takes tens of kilobytes
        config.httpd.lru_purge_enable = true;
        config.httpd.max_resp_headers = 12;
        httpd_handle_t server = nullptr;
        if (const esp_err_t e = httpd_ssl_start(&server, &config); e != ESP_OK) return why = esp_err_to_name(e), false;
        if (!register_handlers(server, secure_site, why)) {
            httpd_ssl_stop(server);
            return false;
        }
        secure_server = server;
        cert = secure_cert;
        port = 443;
        ESP_LOGI(TAG, "the live camera's HTTPS answers on port 443");
        return true;
    };
    web.https.stop = [] {
        if (!secure_server) return;
        httpd_ssl_stop(secure_server);
        secure_server = nullptr;
    };
}

bool start_web(core::Web& web, std::string& why) {
    plain_site = Site{&web, false};
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = match_uri;
    config.stack_size = 24 * 1024;     // the core answers on this task: JSON, memory, a model's test
    config.max_resp_headers = 12;      // the core's safety headers, and a cookie
    config.lru_purge_enable = true;    // a phone that left without closing does not keep a place
    config.recv_wait_timeout = 30;
    config.send_wait_timeout = 30;
    httpd_handle_t server = nullptr;
    if (const esp_err_t e = httpd_start(&server, &config); e != ESP_OK) return why = esp_err_to_name(e), false;
    if (!register_handlers(server, plain_site, why)) return false;
    ESP_LOGI(TAG, "the settings page answers on port %d", config.server_port);
    return true;
}

}  // namespace lite::firmware
