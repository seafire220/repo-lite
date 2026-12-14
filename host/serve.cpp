// lite-host serve: the device's settings page and its whole core on a computer, to try them before a board exists.
//
//   lite-host serve [--data DIR] [--port N] [--home] [--page DIR] [--stand-in] [--tls-port N]
//
// The page is at http://127.0.0.1:8080 (with --home, on every address the computer has, so a phone on the same
// network can open it). The device keeps its files (settings, keys, characters, memories) in DIR (lite-data by
// default). The AI services are the real ones, reached with libcurl, with the keys typed on the page; with
// --stand-in, a stand-in answers instead (a model that repeats what it heard, a voice of beeps, a cloned voice), to try the page
// without accounts. Nothing is drawn and nothing is heard: the character's words appear on the page. The live camera's
// HTTPS (for a phone's camera in the recorder page) is on port 8443 while the owner has it on (--tls-port, 0 for
// none; the board's is 443), when OpenSSL was there to build with.
//
// Computer-only: libcurl is never in the firmware (the board's own HTTP client carries the same requests there).
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#if defined(LITE_HAVE_CURL)
#include <curl/curl.h>
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "image.hpp"
#include "connection.hpp"
#include "websocket.hpp"
#if defined(LITE_HAVE_OPENSSL)
#include "tls.hpp"
#endif
#include "lite/core/device.hpp"
#include "lite/core/settings.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/updates.hpp"
#include "lite/core/web.hpp"
#include "lite/director/commands.hpp"
#include "lite/stage.hpp"
#include "lite/json.hpp"

namespace core = lite::core;
namespace json = lite::json;

namespace {

// ----- the network, over libcurl

#if defined(LITE_HAVE_CURL)
struct CurlNet : core::Net {
    CurlNet() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~CurlNet() override { curl_global_cleanup(); }

    struct Transfer {
        CURL* curl = nullptr;
        const Body* on_body = nullptr;
        const std::atomic<bool>* stop = nullptr;
        bool stopped_by_reader = false;
    };

    static size_t write(char* data, size_t size, size_t count, void* user) {
        auto* t = static_cast<Transfer*>(user);
        long status = 0;
        curl_easy_getinfo(t->curl, CURLINFO_RESPONSE_CODE, &status);
        if (!(*t->on_body)(static_cast<int>(status), std::string_view(data, size * count))) {
            t->stopped_by_reader = true;
            return 0;   // stops the transfer
        }
        return size * count;
    }
    static int progress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<Transfer*>(user)->stop->load() ? 1 : 0;
    }

    core::Answer send(const core::Request& r, const Body& on_body, const std::atomic<bool>& stop) override {
        Transfer t;
        t.curl = curl_easy_init();
        t.on_body = &on_body;
        t.stop = &stop;
        if (!t.curl) return {0, "no connection"};
        curl_slist* headers = nullptr;
        for (const auto& [name, value] : r.headers) headers = curl_slist_append(headers, (name + ": " + value).c_str());
        curl_easy_setopt(t.curl, CURLOPT_URL, r.url.c_str());
        curl_easy_setopt(t.curl, CURLOPT_HTTPHEADER, headers);
        if (r.method == "POST") {
            curl_easy_setopt(t.curl, CURLOPT_POST, 1L);
            curl_easy_setopt(t.curl, CURLOPT_POSTFIELDS, r.body.data());
            curl_easy_setopt(t.curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(r.body.size()));
        } else if (r.method != "GET") {
            curl_easy_setopt(t.curl, CURLOPT_CUSTOMREQUEST, r.method.c_str());
            if (!r.body.empty()) {
                curl_easy_setopt(t.curl, CURLOPT_POSTFIELDS, r.body.data());
                curl_easy_setopt(t.curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(r.body.size()));
            }
        }
        curl_easy_setopt(t.curl, CURLOPT_WRITEFUNCTION, &CurlNet::write);
        curl_easy_setopt(t.curl, CURLOPT_WRITEDATA, &t);
        curl_easy_setopt(t.curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(t.curl, CURLOPT_XFERINFOFUNCTION, &CurlNet::progress);
        curl_easy_setopt(t.curl, CURLOPT_XFERINFODATA, &t);
        curl_easy_setopt(t.curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(t.curl, CURLOPT_LOW_SPEED_LIMIT, 1L);   // nothing at all for two minutes: given up
        curl_easy_setopt(t.curl, CURLOPT_LOW_SPEED_TIME, 120L);
        curl_easy_setopt(t.curl, CURLOPT_NOSIGNAL, 1L);
        const CURLcode code = curl_easy_perform(t.curl);
        long status = 0;
        curl_easy_getinfo(t.curl, CURLINFO_RESPONSE_CODE, &status);
        curl_slist_free_all(headers);
        curl_easy_cleanup(t.curl);
        if (code == CURLE_OK || (code == CURLE_WRITE_ERROR && t.stopped_by_reader)) return {static_cast<int>(status), ""};
        if (code == CURLE_ABORTED_BY_CALLBACK) return {0, "stopped"};
        if (code == CURLE_OPERATION_TIMEDOUT) return {0, "timed out"};
        // curl's own words never hold the request's headers, so never a key.
        return {0, curl_easy_strerror(code)};
    }
};
#endif

// ----- a stand-in for the AI services, to try the page without accounts

bool wait_or_stop(double seconds, const std::atomic<bool>& stop) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        if (stop) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return !stop;
}

std::string beeps(size_t syllables) {   // 24 kHz, a soft tone a syllable
    std::vector<int16_t> s;
    for (size_t k = 0; k < syllables; ++k) {
        for (int i = 0; i < 3600; ++i)
            s.push_back(static_cast<int16_t>(3000 * std::sin(i * 2 * 3.14159265 * (220 + 40 * (k % 3)) / 24000) *
                                             std::sin(3.14159265 * i / 3600)));
        s.insert(s.end(), 1200, 0);
    }
    return std::string(reinterpret_cast<const char*>(s.data()), s.size() * 2);
}

struct StandIn : core::Net {
    core::Answer send(const core::Request& r, const Body& on_body, const std::atomic<bool>& stop) override {
        auto whole = [&](int status, const std::string& body) -> core::Answer {
            on_body(status, body);
            return {status, ""};
        };
        if (r.url.find("api.openweathermap.org/data/2.5/weather") != std::string::npos ||
            r.url.find("api.openweathermap.org/data/2.5/forecast") != std::string::npos) {
            // A mild day, as OpenWeather answers: now, then every three hours for two days.
            const long now = static_cast<long>(std::time(nullptr));
            if (r.url.find("/weather?") != std::string::npos)
                return whole(200, "{\"dt\":" + std::to_string(now - 300) +
                                      ",\"weather\":[{\"id\":801,\"icon\":\"02d\"}],\"main\":{\"temp\":21.4}}");
            std::string list;
            for (int i = 1; i <= 16; ++i) {
                const long t = now - now % 10800 + 10800L * i;
                list += (i > 1 ? "," : "") + std::string("{\"dt\":") + std::to_string(t) + ",\"main\":{\"temp\":" +
                        std::to_string(16 + (i % 4) * 2) + "},\"weather\":[{\"id\":" + (i % 5 == 0 ? "500" : "800") +
                        ",\"icon\":\"01d\"}]}";
            }
            return whole(200, "{\"list\":[" + list + "]}");
        }
        if (r.url.find("/models") != std::string::npos)
            return whole(200, "{\"data\":[{\"id\":\"stand-in-model\"},{\"id\":\"stand-in-model-mini\"}]}");
        if (r.url.find("/audio/transcriptions") != std::string::npos) return whole(200, "{\"text\":\"\"}");
        if (r.url.find("/chat/completions") != std::string::npos) {
            json::Value body;
            json::parse(r.body, body);
            const auto& messages = body["messages"];
            const std::string system = messages.size() ? messages[0]["content"].string() : "";
            std::string reply;
            if (system.rfind("You keep a character's memory", 0) == 0) {
                reply = "TITLE: A chat with the stand-in\nSUMMARY: They tried the device's settings page.\nMOOD: cheerful";
            } else {
                std::string said = messages.size() ? messages[messages.size() - 1]["content"].string() : "";
                if (said.size() > 120) said.resize(120);
                reply = said.empty() ? "[happy] Hello! I'm the stand-in for the AI service."
                                     : "[happy] You said: " + said + " I'm only the stand-in for the AI service, but I heard you.";
            }
            if (!wait_or_stop(0.5, stop)) return {0, "stopped"};
            const std::u32string text = core::to_u32(reply);
            for (size_t at = 0; at < text.size(); at += 8) {
                const std::string piece = core::to_utf8(std::u32string_view(text).substr(at, 8));
                if (!on_body(200, "data: {\"choices\":[{\"delta\":{\"content\":" + json::quote(piece) + "}}]}\n\n")) break;
                if (!wait_or_stop(0.02, stop)) return {0, "stopped"};
            }
            on_body(200, "data: [DONE]\n\n");
            return {200, ""};
        }
        if (r.url.find("/audio/speech") != std::string::npos) {
            json::Value body;
            json::parse(r.body, body);
            const std::string sound = beeps(std::max<size_t>(1, core::to_u32(body["input"].string()).size() / 4));
            if (!wait_or_stop(0.2, stop)) return {0, "stopped"};
            for (size_t at = 0; at < sound.size(); at += 4800)
                if (!on_body(200, sound.substr(at, 4800))) break;
            return {200, ""};
        }
        if (r.url.find("api.elevenlabs.io/v1/voices/add") != std::string::npos) {
            // A voice cloned, as ElevenLabs answers, once a recording came in its form.
            if (r.body.find("name=\"files\"; filename=\"sample.") == std::string::npos)
                return whole(400, "{\"detail\":{\"message\":\"no recording came\"}}");
            return whole(200, "{\"voice_id\":\"stand-in-cloned-voice\",\"requires_verification\":false}");
        }
        return whole(501, "{\"error\":{\"message\":\"the stand-in only answers as OpenAI and OpenWeather do (and ElevenLabs' cloning): choose those on the page\"}}");
    }
};

// ----- the web server: one thread a connection, each closed after its answer

const char* reason(int status) {
    switch (status) {
        case 200: return "OK";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 429: return "Too Many Requests";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        default: return status < 500 ? "Error" : "Server Error";
    }
}

bool send_all(int fd, std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n <= 0) return false;
        data.remove_prefix(static_cast<size_t>(n));
    }
    return true;
}

lite::host::Connection plain_connection(int fd) {
    lite::host::Connection c;
    c.read = [fd](char* buffer, size_t size) { return static_cast<long>(::recv(fd, buffer, size, 0)); };
    c.write = [fd](std::string_view data) { return send_all(fd, data); };
    c.patience = [fd](int seconds) {
        timeval wait{seconds, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    };
    return c;
}

std::string address_of(const sockaddr_storage& a) {
    char text[INET6_ADDRSTRLEN] = "";
    if (a.ss_family == AF_INET) inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in&>(a).sin_addr, text, sizeof text);
    else if (a.ss_family == AF_INET6) inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6&>(a).sin6_addr, text, sizeof text);
    return text;
}

void answer(core::Web& web, lite::host::Connection& c, const std::string& remote, bool phone_only = false) {
    const auto send_all = [&](std::string_view data) { return c.write(data); };
    constexpr size_t kMaxHead = 32 * 1024, kMaxBody = 56u << 20;
    std::string data;
    char buffer[16384];
    size_t head_end = std::string::npos;
    while (head_end == std::string::npos) {
        const long n = c.read(buffer, sizeof buffer);
        if (n <= 0) return;
        data.append(buffer, static_cast<size_t>(n));
        head_end = data.find("\r\n\r\n");
        if (head_end == std::string::npos && data.size() > kMaxHead) return;
    }
    core::HttpRequest request;
    request.remote = remote;
    request.phone_only = phone_only;
    const std::string head = data.substr(0, head_end);
    size_t line_end = head.find("\r\n");
    const std::string first = head.substr(0, line_end);
    const size_t sp1 = first.find(' '), sp2 = first.rfind(' ');
    if (sp1 == std::string::npos || sp2 == sp1) return;
    request.method = first.substr(0, sp1);
    const std::string target = first.substr(sp1 + 1, sp2 - sp1 - 1);
    const size_t q = target.find('?');
    request.path = target.substr(0, q);
    request.query = q == std::string::npos ? "" : target.substr(q + 1);
    while (line_end != std::string::npos && line_end < head.size()) {
        const size_t start = line_end + 2;
        line_end = head.find("\r\n", start);
        const std::string line = head.substr(start, line_end == std::string::npos ? std::string::npos : line_end - start);
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string name = line.substr(0, colon);
        for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        request.headers[name] = core::py_strip(line.substr(colon + 1));
    }
    size_t length = 0;
    if (auto it = request.headers.find("content-length"); it != request.headers.end())
        length = static_cast<size_t>(std::strtoull(it->second.c_str(), nullptr, 10));
    if (length > kMaxBody) {
        send_all("HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        return;
    }
    request.body = data.substr(head_end + 4);
    const std::string past_head = request.body;   // (a WebSocket's first bytes, if any came with the request)
    if (const std::string spool = web.spool(request); !spool.empty()) {
        // An update file goes to the card as it arrives, as the board's server does it.
        if (length > core::updates::kMaxUpdate) {
            send_all("HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            return;
        }
        std::FILE* f = std::fopen(spool.c_str(), "wb");
        bool written = f != nullptr;
        size_t got = std::min(request.body.size(), length);
        if (f) written = std::fwrite(request.body.data(), 1, got, f) == got;
        while (got < length) {
            const long n = c.read(buffer, std::min(sizeof buffer, length - got));
            if (n <= 0) {
                if (f) std::fclose(f);
                std::remove(spool.c_str());
                return;
            }
            if (f && written) written = std::fwrite(buffer, 1, static_cast<size_t>(n), f) == static_cast<size_t>(n);
            got += static_cast<size_t>(n);
        }
        if (f && std::fclose(f) != 0) written = false;
        if (!written) {
            std::remove(spool.c_str());
            const std::string why = "there is not enough room on the card for this update";
            send_all("HTTP/1.1 507 Insufficient Storage\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " +
                     std::to_string(why.size()) + "\r\nConnection: close\r\n\r\n" + why);
            return;
        }
        request.body.clear();
        request.body_file = spool;
    } else {
        while (request.body.size() < length) {
            const long n = c.read(buffer, sizeof buffer);
            if (n <= 0) return;
            request.body.append(buffer, static_cast<size_t>(n));
        }
        request.body.resize(length);
    }
    const core::HttpResponse out = web.handle(request);
    if (out.socket) {
        // A WebSocket (the phone's live camera): upgraded here, as the board's server does it there.
        const auto upgrade = request.headers.find("upgrade"), key = request.headers.find("sec-websocket-key");
        std::string kind = upgrade == request.headers.end() ? "" : upgrade->second;
        for (auto& c : kind) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (kind == "websocket" && key != request.headers.end()) {
            if (send_all("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                             "Sec-WebSocket-Accept: " + lite::host::websocket_accept(key->second) + "\r\n\r\n"))
                lite::host::websocket_serve(c, length ? "" : past_head, out.socket->message);
        } else {
            send_all("HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: 30\r\n"
                         "Connection: close\r\n\r\nthis address is for WebSockets");
        }
        if (out.socket->closed) out.socket->closed();
        return;
    }
    std::string reply = "HTTP/1.1 " + std::to_string(out.status) + " " + reason(out.status) + "\r\nContent-Type: " + out.type +
                        "\r\nConnection: close\r\n";
    // A streamed answer (a backup) goes in chunks, so a download cut short shows as one.
    reply += out.stream ? std::string("Transfer-Encoding: chunked\r\n") : "Content-Length: " + std::to_string(out.body.size()) + "\r\n";
    for (const auto& [name, value] : out.headers) reply += name + ": " + value + "\r\n";
    reply += "\r\n";
    if (!send_all(reply) || request.method == "HEAD") return;
    if (!out.stream) {
        send_all(out.body);
        return;
    }
    bool open = true;
    out.stream([&](std::string_view piece) {
        if (piece.empty()) return open;
        char size[24];
        std::snprintf(size, sizeof size, "%zx\r\n", piece.size());
        open = open && send_all(size) && send_all(piece) && send_all("\r\n");
        return open;
    });
    if (open) send_all("0\r\n\r\n");
}

// The stage, drawing nothing: the character on the screen, moved as on the board (the core's commands taken from a
// queue, and its frames), so what the stage tells the core is as on the board: what the character can do, its
// heartbeat for the Animation tab, its gesture library for the editor. It takes the pictures shown over the character
// off the shelf, as the board's stage does. The character is the active one, loaded again when it changes.
class UndrawnStage {
public:
    UndrawnStage(core::Device& device, lite::OverlayShelf& shelf, std::string library)
        : device_(device), shelf_(shelf), library_path_(std::move(library)) {
        thread_ = std::thread([this] { run(); });
    }
    ~UndrawnStage() {
        quit_ = true;
        thread_.join();
    }
    bool put(const std::string& line) { return lines_.put(line); }

private:
    core::Device& device_;
    lite::OverlayShelf& shelf_;
    std::string library_path_;
    core::StageLink::Lines lines_;
    std::atomic<bool> quit_{false};
    std::thread thread_;
    std::unique_ptr<lite::Puppet> puppet_;
    std::unique_ptr<lite::Stage> stage_;
    std::string shown_;   // the character on it, and its puppet's size (a character sent again is loaded again)

    void load() {
        const std::string id = device_.active_id();
        const std::string key = device_.stage_key(id);
        if (key == shown_) return;
        shown_ = key;
        std::string bytes;
        if (!id.empty()) device_.characters.read(id, "visual/lite.lpup", bytes);
        stage_.reset();
        puppet_.reset();
        std::string error, text;
        lite::Library library;
        if (bytes.empty() || !lite::host::read_text(library_path_, text) || !lite::Library::parse(text, library, error)) return;
        puppet_ = lite::Puppet::load(std::vector<uint8_t>(bytes.begin(), bytes.end()), error);
        if (!puppet_) return;
        stage_ = std::make_unique<lite::Stage>(*puppet_, std::move(library));
        stage_->shelf = &shelf_;
        // The owner's movement settings never stop the character showing (as Standard's): if they do not fit it, the
        // character file's own are used.
        if (!stage_->set_mapping(device_.movement_map(id), error)) {
            std::fprintf(stderr, "lite-host: the movement settings were not used: %s\n", error.c_str());
            stage_->set_mapping(device_.movement_map(id, false), error);
        }
        stage_->set_shot(device_.shot(id));   // as much of it as the owner chose to show, from the first frame
        stage_->on_event = [this](const std::string& line) { device_.stage_event(line); };
        stage_->ready(1024, 600);   // the board's screen
    }

    void run() {
        auto last = std::chrono::steady_clock::now(), looked = last - std::chrono::seconds(2);
        while (!quit_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
            const auto now = std::chrono::steady_clock::now();
            if (now - looked >= std::chrono::seconds(1)) {   // the active character, once a second
                looked = now;
                load();
            }
            for (const std::string& line : lines_.take()) {
                std::optional<float> at;
                std::vector<lite::Command> commands;
                std::string error;
                if (!lite::parse_command_line(line, at, commands, error)) {
                    device_.stage_event("{\"event\":\"error\",\"message\":" + lite::json::quote(error) + "}");
                    continue;
                }
                if (!stage_) {
                    // No character to move: the pictures over it are only taken off the shelf.
                    for (const auto& c : commands)
                        if (c.kind == lite::Command::Kind::Overlay && c.image) shelf_.take(*c.image);
                    continue;
                }
                for (const auto& c : commands) stage_->handle(c);
            }
            const float dt = std::chrono::duration<float>(now - last).count();
            last = now;
            if (stage_) stage_->tick(std::min(dt, 0.1f));
        }
    }
};

std::atomic<bool> quitting{false};
void on_signal(int) { quitting = true; }

// This computer's address on its home network (the way out it would use), or "": nothing is sent (Standard's
// lan_address, for a computer standing in for the device).
std::string lan_address() {
    const int probe = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (probe < 0) return "";
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(1);
    to.sin_addr.s_addr = htonl(0x0AFFFFFFu);   // 10.255.255.255: only picks the way out
    std::string out;
    if (::connect(probe, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0) {
        sockaddr_in me{};
        socklen_t size = sizeof me;
        char text[INET_ADDRSTRLEN] = "";
        if (::getsockname(probe, reinterpret_cast<sockaddr*>(&me), &size) == 0 && inet_ntop(AF_INET, &me.sin_addr, text, sizeof text))
            out = text;
    }
    ::close(probe);
    return out == "0.0.0.0" ? "" : out;
}

}  // namespace

int serve(int argc, char** argv) {
    std::string data = "lite-data", page = LITE_PAGE, licences = LITE_LICENCES;
    int port = 8080, tls_port = 8443;
    bool home = false, stand_in = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--data" && i + 1 < argc) data = argv[++i];
        else if (a == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--page" && i + 1 < argc) page = argv[++i];
        else if (a == "--home") home = true;
        else if (a == "--stand-in") stand_in = true;
        else if (a == "--tls-port" && i + 1 < argc) tls_port = std::atoi(argv[++i]);
        else return 2;
    }
    std::filesystem::create_directories(data);

    StandIn stand;
#if defined(LITE_HAVE_CURL)
    CurlNet curl;
    core::Net& net = stand_in ? static_cast<core::Net&>(stand) : static_cast<core::Net&>(curl);
#else
    if (!stand_in) {
        std::fputs("this lite-host was built without libcurl, so it cannot reach the AI services: install libcurl's "
                   "development files (libcurl4-openssl-dev) and build again, or try the page with --stand-in\n", stderr);
        return 1;
    }
    core::Net& net = stand;
#endif
    core::Speaker speaker(nullptr, core::kOutputLatency, true);   // in real time, heard by nobody
    // The stage draws nothing here: its lines wait for the undrawn stage (below), as on the board for its drawing task.
    lite::OverlayShelf shelf;
    std::unique_ptr<UndrawnStage> undrawn;
    std::mutex undrawn_mutex;
    core::StageLink stage([&](const std::string& line) {
        std::lock_guard lock(undrawn_mutex);
        return undrawn ? undrawn->put(line) : true;
    });
    core::FileSecrets secrets(data + "/secrets.json");
    // Standard's towns and the zone tables, as the firmware carries them built in.
    std::string places, zone1970, zones;
    lite::host::read_text(LITE_ROOT "/shared/core/companion/data/places.tsv.gz", places);
    lite::host::read_text(LITE_ROOT "/third_party/tzdata/zone1970.tab", zone1970);
    lite::host::read_text(LITE_ROOT "/third_party/tzdata/zone.tab", zones);
    std::vector<uint8_t> font, font_bold;   // the words over the character, as the firmware carries them
    lite::host::read_file(LITE_ROOT "/third_party/dejavu/DejaVuSans.ttf", font);
    lite::host::read_file(LITE_ROOT "/third_party/dejavu/DejaVuSans-Bold.ttf", font_bold);
    core::Device::Parts parts{data, &secrets, &net, &speaker, &stage, nullptr,
                              {reinterpret_cast<const uint8_t*>(places.data()), places.size()}, {zone1970, zones}, "lite"};
    parts.font = font;
    parts.font_bold = font_bold;
    parts.shelf = &shelf;
    parts.card = LITE_ROOT "/card";   // what goes on the microSD card: the built-in backgrounds
    core::Device device(std::move(parts));
    core::Web web(device, data, [&](const std::string& name, std::string& body) {
        if (name == "licences.txt") return lite::host::read_text(licences, body);
        // The page a phone opens to record a gesture: Standard's own, from Lite's pinned copy.
        const std::string standard = LITE_ROOT "/shared/core/companion/console/";
        if (name == "record.html" || name == "record.js") return lite::host::read_text(standard + name, body);
        if (name == "record.css") return lite::host::read_text(standard + "style.css", body);
        if (name != "index.html" && name != "app.js" && name != "style.css") return false;
        return lite::host::read_text(page + "/" + name, body);
    }, "lite (lite-host serve)");
    device.on_event = [&](std::string_view kind, const std::string& d) { web.event(kind, d); };
#if defined(LITE_HAVE_OPENSSL)
    // The live camera's HTTPS: the phone's pages alone, over a certificate this computer makes (Standard's tls.py).
    std::mutex tls_mutex;
    std::unique_ptr<lite::host::TlsServer> tls;
    if (tls_port > 0) {
        web.https.start = [&](const std::vector<std::string>& addresses, std::string& cert, int& at, std::string& why) {
            std::string key;
            if (!lite::host::ensure_certificate(data + "/settings/tls", addresses, cert, key, why)) return false;
            auto server = lite::host::TlsServer::start(
                tls_port, home, cert, key,
                [&web](lite::host::Connection& c, const std::string& remote) { answer(web, c, remote, true); }, why);
            if (!server) return false;
            at = server->port();
            std::lock_guard lock(tls_mutex);
            tls = std::move(server);
            return true;
        };
        web.https.stop = [&] {
            std::unique_ptr<lite::host::TlsServer> going;
            {
                std::lock_guard lock(tls_mutex);
                going = std::move(tls);
            }
        };
    }
#endif
    // With --home, a phone on the same Wi-Fi records a gesture at this computer's address, as at the board's.
    if (home) device.lan_address = [] { return lan_address(); };
    {
        std::lock_guard lock(undrawn_mutex);
        undrawn = std::make_unique<UndrawnStage>(device, shelf, LITE_ROOT "/shared/stage/motions/library.json");
    }
    device.start();
    web.start();   // the live camera's HTTPS again, if it was left on

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    const int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(static_cast<uint16_t>(port));
    at.sin_addr.s_addr = home ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0 || ::listen(fd, 16) != 0) {
        std::fprintf(stderr, "cannot listen on port %d: %s\n", port, std::strerror(errno));
        return 1;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    std::printf("the settings page is at http://%s:%d/ (the device's files: %s%s)\n", home ? "<this computer's address>" : "127.0.0.1",
                port, data.c_str(), stand_in ? "; the AI services stood in for" : "");
    std::fflush(stdout);
    std::atomic<int> open{0};
    while (!quitting) {
        sockaddr_storage peer{};
        socklen_t size = sizeof peer;
        timeval wait{0, 200000};
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(fd, &ready);
        if (::select(fd + 1, &ready, nullptr, nullptr, &wait) <= 0) continue;
        const int client = ::accept(fd, reinterpret_cast<sockaddr*>(&peer), &size);
        if (client < 0) continue;
        if (open.load() >= 32) {   // more at once than a page ever needs
            ::close(client);
            continue;
        }
        timeval patience{30, 0};
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
        ++open;
        std::thread([&web, &open, client, remote = address_of(peer)] {
            lite::host::Connection c = plain_connection(client);
            answer(web, c, remote);
            ::close(client);
            --open;
        }).detach();
    }
    ::close(fd);
    while (open.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    // Let go of the stage outside the lock: its thread may be sending a line through it while it stops.
    std::unique_ptr<UndrawnStage> going;
    {
        std::lock_guard lock(undrawn_mutex);
        going = std::move(undrawn);
    }
    going.reset();
    return 0;
}
