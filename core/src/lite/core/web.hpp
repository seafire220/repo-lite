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
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/core/device.hpp"
#include "lite/core/mocap.hpp"

namespace lite::core {

struct HttpRequest {
    std::string method, path, query;              // the path without its query
    std::map<std::string, std::string> headers;   // names in lower case
    std::string body;
    std::string remote;                           // the caller's address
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
};

class Web {
public:
    // `page`: the settings page's own files by name ("index.html", "app.js", "style.css"), and the page a phone opens
    // to record a gesture, Standard's own ("record.html", "record.js", and its stylesheet "record.css"), from the
    // firmware or a folder.
    using Page = std::function<bool(const std::string& name, std::string& body)>;
    Web(Device& device, std::string folder, Page page, std::string version = "lite");

    HttpResponse handle(const HttpRequest& request);
    // An event for the page (the device's on_event hands them here).
    void event(std::string_view kind, const std::string& data);
    std::function<double()> clock;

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

    double now() const;
    bool session_ok(const HttpRequest& r);
    HttpResponse new_session(HttpResponse response);
    HttpResponse route(const HttpRequest& r, const std::vector<std::string>& parts);
};

}  // namespace lite::core
