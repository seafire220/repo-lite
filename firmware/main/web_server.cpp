#include "web_server.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

#include "esp_http_server.h"
#include "esp_log.h"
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
    auto* web = static_cast<core::Web*>(req->user_ctx);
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

esp_err_t answer(httpd_req_t* req) {
    auto* web = static_cast<core::Web*>(req->user_ctx);
    core::HttpRequest r = request_of(req);
    if (req->content_len > kMaxBody) {
        httpd_resp_set_status(req, status_line(413));
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_sendstr(req, "the character file is too large");
        return ESP_OK;
    }
    r.body.resize(req->content_len);
    for (size_t got = 0; got < req->content_len;) {
        const int n = httpd_req_recv(req, r.body.data() + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;   // slow Wi-Fi: wait for more
        if (n <= 0) return ESP_FAIL;                  // the caller went away
        got += static_cast<size_t>(n);
    }
    const core::HttpResponse out = web->handle(r);   // kept until sent: the server holds pointers into it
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

bool start_web(core::Web& web, std::string& why) {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = match_uri;
    config.stack_size = 24 * 1024;     // the core answers on this task: JSON, memory, a model's test
    config.max_resp_headers = 12;      // the core's safety headers, and a cookie
    config.lru_purge_enable = true;    // a phone that left without closing does not keep a place
    config.recv_wait_timeout = 30;
    config.send_wait_timeout = 30;
    httpd_handle_t server = nullptr;
    if (const esp_err_t e = httpd_start(&server, &config); e != ESP_OK) return why = esp_err_to_name(e), false;
    // The live camera's WebSocket first: handlers are matched in the order they were registered.
    httpd_uri_t live = {};
    live.uri = kLiveUri;
    live.method = HTTP_GET;
    live.handler = live_socket;
    live.user_ctx = &web;
    live.is_websocket = true;
    if (const esp_err_t e = httpd_register_uri_handler(server, &live); e != ESP_OK) return why = esp_err_to_name(e), false;
    for (const httpd_method_t method : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
        httpd_uri_t uri = {};
        uri.uri = "/*";
        uri.method = method;
        uri.handler = answer;
        uri.user_ctx = &web;
        if (const esp_err_t e = httpd_register_uri_handler(server, &uri); e != ESP_OK) return why = esp_err_to_name(e), false;
    }
    ESP_LOGI(TAG, "the settings page answers on port %d", config.server_port);
    return true;
}

}  // namespace lite::firmware
