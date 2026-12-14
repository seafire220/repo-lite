// The settings page's server side (the main project's core/companion/web.py, for what Lite has so far): a
// password-protected API on the home network with Standard's routes and answers, so the page and Character Studio's
// "Send to device" work with both. Its rules, as Standard's:
//
//   - only addresses on the home network are answered;
//   - a password is set on first use; after that every API call needs a login (a session cookie), and after five
//     wrong passwords the next waits 30 seconds;
//   - keys can be set or cleared, never read back;
//   - a request that changes anything must carry the header "X-Companion: 1", which a web page on another site cannot
//     add, so it cannot act for the owner.
//
// The HTTP server itself is the board's (ESP-IDF's) or the computer's (lite-host serve): it hands each request to
// Web::handle and sends back what it returns.
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/core/device.hpp"
#include "lite/core/live_motion.hpp"
#include "lite/core/mocap.hpp"
#include "lite/core/phone_apps.hpp"

namespace lite::core {

struct HttpRequest {
    std::string method, path, query;              // the path without its query
    std::map<std::string, std::string> headers;   // names in lower case
    std::string body;
    std::string body_file;                        // where the body was written instead, when Web::spool asked
    std::string remote;                           // the caller's address
    bool phone_only = false;                      // came over the device's own HTTPS: the phone's pages alone
};

struct HttpResponse {
    int status = 200;
    std::string type = "application/json";
    std::string body;
    std::vector<std::pair<std::string, std::string>> headers;
    // A long answer made as it is sent (a backup), instead of `body`: the server calls it once, after the headers,
    // with a writer that sends each piece; the writer says false once the caller has gone, and then it stops.
    using Writer = std::function<bool(std::string_view)>;
    std::function<void(const Writer&)> stream;
    // A WebSocket (the phone's live camera) instead of an answer: the server upgrades the connection and hands each
    // text message from the other side to `message`, sending back what it puts in `reply`; false closes it. `closed`
    // is called once however it ends, the upgrade failing among the ways.
    struct WebSocket {
        std::function<bool(std::string_view message, std::string& reply)> message;
        std::function<void()> closed;
    };
    std::shared_ptr<WebSocket> socket;
};

class Web {
public:
    // `page`: the settings page's own files by name ("index.html", "app.js", "style.css"), and the page a phone opens
    // to record a gesture, Standard's own ("record.html", "record.js", and its stylesheet "record.css"), from the
    // firmware or a folder.
    using Page = std::function<bool(const std::string& name, std::string& body)>;
    Web(Device& device, std::string folder, Page page, std::string version = "lite");

    HttpResponse handle(const HttpRequest& request);
    // Where a request's body is to be written as it arrives instead of being held in memory (an update file, written
    // to the card), from the request's line and headers; "" for every other request, and for one that would be
    // refused anyway (not logged in, from elsewhere). The server then hands it to `handle` with `body_file` set.
    std::string spool(const HttpRequest& head);
    // An event for the page (the device's on_event hands them here).
    void event(std::string_view kind, const std::string& data);
    std::function<double()> clock;

    // The device's own HTTPS, for a phone's live camera (Standard's tls.py): a phone's browser lets a page use its
    // camera live only over a secure connection, so the device makes its own certificate (self-signed) and serves
    // the phone's pages over it while the owner has the live camera on. The server around the core does it (the
    // board's, with mbedTLS and ESP-IDF's HTTPS server; lite-host serve's, with OpenSSL): `start` makes the
    // certificate, or keeps the one it has until a month before it runs out, naming the device's addresses, and
    // serves; it gives the certificate (PEM) and the port, or false with why. Requests that come over it carry
    // `phone_only`. Unset: the device does not offer the live camera.
    struct Https {
        std::function<bool(const std::vector<std::string>& addresses, std::string& certificate, int& port, std::string& why)> start;
        std::function<void()> stop;
    };
    Https https;
    // At start-up: the live camera's HTTPS again, if the owner left it on.
    void start();

    // The page's password (kept as PBKDF2-HMAC-SHA256 with a random salt).
    bool has_password();
    bool set_password(std::string_view password, std::string& why);
    bool check_password(std::string_view password);

    static bool local_address(std::string_view remote);
    static constexpr const char* kSessionCookie = "companion_session";
    static constexpr double kSessionHours = 12;
    static constexpr uint32_t kIterations = 60000;

private:
    Device& device_;
    std::string password_path_;
    Page page_;
    std::string version_;
    std::mutex mutex_;
    std::map<std::string, double> sessions_;
    std::map<std::string, std::pair<int, double>> failures_;
    std::deque<std::pair<long, std::string>> events_;
    long next_event_ = 1;
    double started_;

    // A gesture recorded with a phone (Standard's phone recording): the recording under way, and its links.
    std::mutex record_mutex_;
    mocap::Recorder recorder_;
    std::vector<std::string> record_links_;
    std::string record_short_, record_qr_;
    json::Value record_status(mocap::Recorder::Session* session);
    json::Value recording(mocap::Recorder::Session* session);
    void record_changed();   // the page hears of it (with record_mutex_ held)
    std::string mocap_state(std::string& message);
    std::vector<std::string> phone_links(const HttpRequest& r);
    HttpResponse phone(const HttpRequest& r, const std::vector<std::string>& parts);
    // Whether the character on the screen has the controls an entry needs (true when not known); and an entry played
    // on the screen without being kept (false when no character is on it).
    bool can_make(const json::Value& entry);
    bool try_on_screen(const json::Value& entry);

    // "Copy me": the character moves as a person does, live (Standard's live_motion.py and phone_apps.py): from the
    // phone's live camera (a WebSocket from the recorder page) or a face-tracking app on the phone (over UDP). The
    // app's link is destroyed first (its thread hands frames to the live motion), and never while app_mutex_ is held.
    std::unique_ptr<live::LiveMotion> live_;
    std::mutex app_mutex_;
    std::unique_ptr<phone_apps::AppLink> app_link_;
    std::string app_error_, tls_error_;
    // The live camera's HTTPS while on: its port and certificate (Standard's tls_runner, tls_port, tls_cert).
    std::mutex tls_mutex_;
    bool tls_on_ = false;
    int tls_port_ = 0;
    std::string tls_cert_;
    bool start_tls(std::string& why);
    void stop_tls();
    void live_changed();
    json::Value live_status();
    void stop_app();
    HttpResponse live_socket(const HttpRequest& r, const std::string& code);

    double now() const;
    bool session_ok(const HttpRequest& r);
    HttpResponse new_session(HttpResponse response);
    HttpResponse route(const HttpRequest& r, const std::vector<std::string>& parts);
};

}  // namespace lite::core
