#include "lite/core/web.hpp"

#include "lite/core/persona.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <ctime>
#include <set>
#include <sys/stat.h>
#include <thread>

#include "lite/core/backup.hpp"
#include "lite/core/cloning.hpp"
#include "lite/core/crypto.hpp"
#include "lite/core/files.hpp"
#include "lite/core/motions.hpp"
#include "lite/core/qr.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/stage_link.hpp"
#include "lite/core/temperament.hpp"
#include "lite/json.hpp"

namespace lite::core {

using json::Value;

namespace {

std::string py_lower_ascii(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

constexpr size_t kMaxUpload = 48u << 20;   // a character file at its largest, and room around it
const char* const kOpenPaths[] = {"/api/login", "/api/setup", "/api/hello", "/api/health"};

HttpResponse reply(const Value& v, int status = 200) {
    HttpResponse r;
    r.status = status;
    r.body = json::dump(v);
    return r;
}

HttpResponse text(int status, std::string message) {
    HttpResponse r;
    r.status = status;
    r.type = "text/plain; charset=utf-8";
    r.body = std::move(message);
    return r;
}

Value ok() {
    Value v = Value::make_object();
    v.set("ok", Value::make_bool(true));
    return v;
}

std::vector<std::string> split_path(std::string_view path) {
    std::vector<std::string> parts;
    for (size_t at = 0; at < path.size();) {
        while (at < path.size() && path[at] == '/') ++at;
        const size_t end = path.find('/', at);
        if (at < path.size()) parts.emplace_back(path.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        if (end == std::string_view::npos) break;
        at = end;
    }
    return parts;
}

std::string decode(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            std::string byte;
            if (crypto::unhex(s.substr(i + 1, 2), byte)) {
                out += byte;
                i += 2;
                continue;
            }
        }
        out += s[i] == '+' ? ' ' : s[i];
    }
    return out;
}

std::string query_value(std::string_view query, std::string_view name) {
    for (size_t at = 0; at <= query.size();) {
        size_t end = query.find('&', at);
        if (end == std::string_view::npos) end = query.size();
        const std::string_view pair = query.substr(at, end - at);
        const size_t eq = pair.find('=');
        if (decode(pair.substr(0, eq)) == name) return eq == std::string_view::npos ? "" : decode(pair.substr(eq + 1));
        at = end + 1;
    }
    return "";
}

std::string cookie(const HttpRequest& r, std::string_view name) {
    auto it = r.headers.find("cookie");
    if (it == r.headers.end()) return "";
    const std::string& all = it->second;
    for (size_t at = 0; at < all.size();) {
        while (at < all.size() && (all[at] == ' ' || all[at] == ';')) ++at;
        const size_t end = all.find(';', at);
        const std::string pair = all.substr(at, end == std::string::npos ? std::string::npos : end - at);
        const size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == name) return pair.substr(eq + 1);
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return "";
}

bool body_object(const HttpRequest& r, Value& out) {
    return json::parse(r.body, out) && out.is_object();
}

std::string type_of(std::string_view name) {
    auto ends = [&](std::string_view e) { return name.size() >= e.size() && name.substr(name.size() - e.size()) == e; };
    if (ends(".html")) return "text/html; charset=utf-8";
    if (ends(".js") || ends(".mjs")) return "text/javascript; charset=utf-8";
    if (ends(".wasm")) return "application/wasm";
    if (ends(".css")) return "text/css; charset=utf-8";
    if (ends(".svg")) return "image/svg+xml";
    if (ends(".png")) return "image/png";
    if (ends(".txt") || ends(".md")) return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

bool parse_ipv4(std::string_view s, uint8_t out[4]) {
    int part = 0;
    size_t at = 0;
    for (int k = 0; k < 4; ++k) {
        if (at >= s.size() || !std::isdigit(static_cast<unsigned char>(s[at]))) return false;
        int v = 0, digits = 0;
        while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at])) && digits < 4) {
            v = v * 10 + (s[at++] - '0');
            ++digits;
        }
        if (v > 255) return false;
        out[part++] = static_cast<uint8_t>(v);
        if (k < 3) {
            if (at >= s.size() || s[at] != '.') return false;
            ++at;
        }
    }
    return at == s.size();
}

}  // namespace

bool Web::local_address(std::string_view remote) {
    std::string r(remote);
    if (const size_t pct = r.find('%'); pct != std::string::npos) r.resize(pct);   // a zone ("fe80::1%wlan0")
    std::string low = r;
    for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.rfind("::ffff:", 0) == 0 && low.find('.') != std::string::npos) low = low.substr(7);   // IPv4 in IPv6
    uint8_t ip[4];
    if (parse_ipv4(low, ip)) {
        return ip[0] == 10 || ip[0] == 127 || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) ||
               (ip[0] == 192 && ip[1] == 168) || (ip[0] == 169 && ip[1] == 254);
    }
    if (low.find(':') == std::string::npos) return false;
    if (low == "::1") return true;
    // fe80::/10 link-local, fc00::/7 unique local: the first group's leading bits.
    const std::string first = low.substr(0, low.find(':'));
    if (first.empty() || first.size() > 4) return false;
    const unsigned group = static_cast<unsigned>(std::strtoul(first.c_str(), nullptr, 16));
    return (group & 0xFFC0) == 0xFE80 || (group & 0xFE00) == 0xFC00;
}

Web::Web(Device& device, std::string folder, Page page, std::string version)
    : device_(device),
      password_path_(files::join(folder, "console-password")),
      page_(std::move(page)),
      version_(std::move(version)),
      started_(static_cast<double>(std::time(nullptr))) {
    files::make_dirs(folder);
    live_ = std::make_unique<live::LiveMotion>(
        [this](const std::string& line) {
            if (StageLink* link = device_.stage()) link->send(line);
        },
        [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); },
        [this] { return device_.state() == "speaking"; }, [this] { live_changed(); });
}

double Web::now() const { return clock ? clock() : static_cast<double>(std::time(nullptr)); }

void Web::event(std::string_view kind, const std::string& data) {
    Value d;
    if (!json::parse(data, d) || !d.is_object()) d = Value::make_object();
    Value e = Value::make_object();
    e.set("kind", Value::make_string(std::string(kind)));
    e.set("data", d);
    e.set("t", Value::make_number(now()));
    std::lock_guard lock(mutex_);
    events_.emplace_back(next_event_++, json::dump(e));
    while (events_.size() > 200) events_.pop_front();
}

// ----- the password

bool Web::has_password() { return files::exists(password_path_); }

bool Web::set_password(std::string_view password, std::string& why) {
    if (to_u32(password).size() < 8) return why = "the password must be at least 8 characters", false;
    std::string salt(16, '\0');
    crypto::random_bytes(std::span<uint8_t>(reinterpret_cast<uint8_t*>(salt.data()), salt.size()));
    const std::string hash = crypto::pbkdf2_sha256(password, salt, kIterations, 32);
    const std::string line = "pbkdf2-sha256$" + std::to_string(kIterations) + "$" + crypto::hex(salt) + "$" + crypto::hex(hash);
    if (!files::write(password_path_, line)) return why = "the password could not be saved", false;
    return true;
}

bool Web::check_password(std::string_view password) {
    std::string line;
    if (!files::read(password_path_, line)) return false;
    std::vector<std::string> parts;
    for (size_t at = 0;;) {
        const size_t d = line.find('$', at);
        parts.push_back(line.substr(at, d == std::string::npos ? std::string::npos : d - at));
        if (d == std::string::npos) break;
        at = d + 1;
    }
    if (parts.size() != 4 || parts[0] != "pbkdf2-sha256") return false;
    const long iterations = std::strtol(parts[1].c_str(), nullptr, 10);
    std::string salt, want;
    if (iterations < 1 || iterations > 10000000 || !crypto::unhex(parts[2], salt) || !crypto::unhex(py_strip(parts[3]), want))
        return false;
    return crypto::same(crypto::pbkdf2_sha256(password, salt, static_cast<uint32_t>(iterations), want.size()), want);
}

// ----- sessions

bool Web::session_ok(const HttpRequest& r) {
    const std::string token = cookie(r, kSessionCookie);
    std::lock_guard lock(mutex_);
    auto it = sessions_.find(token);
    if (it == sessions_.end()) return false;
    if (it->second < now()) {
        sessions_.erase(it);
        return false;
    }
    return true;
}

HttpResponse Web::new_session(HttpResponse response) {
    const std::string token = crypto::random_token(32);
    {
        std::lock_guard lock(mutex_);
        sessions_[token] = now() + kSessionHours * 3600;
    }
    response.headers.emplace_back("Set-Cookie", std::string(kSessionCookie) + "=" + token +
                                                    "; HttpOnly; SameSite=Strict; Path=/; Max-Age=" +
                                                    std::to_string(static_cast<int>(kSessionHours * 3600)));
    return response;
}

// ----- requests

std::string Web::spool(const HttpRequest& r) {
    if (r.method != "PUT" || r.path != "/api/update/file" || r.phone_only || !local_address(r.remote)) return "";
    const auto header = r.headers.find("x-companion");
    if (header == r.headers.end() || header->second != "1" || !session_ok(r)) return "";
    return files::join(device_.updates().folder(), "upload.part");
}

HttpResponse Web::handle(const HttpRequest& r) {
    HttpResponse out;
    if (!local_address(r.remote)) {
        out = text(403, "this device only answers on its home network");
    } else {
        bool blocked = false;
        const bool api = r.path.rfind("/api/", 0) == 0;
        device_.used();   // (while the page is in use, the setup hotspot stays open)
        if (r.phone_only && r.path.rfind("/r", 0) != 0 && r.path.rfind("/static/", 0) != 0 && r.path.rfind("/licences", 0) != 0) {
            out = text(404, "not found");   // the device's own HTTPS serves the phone's recorder alone
            blocked = true;
        }
        if (!blocked && (api || r.path.rfind("/r/", 0) == 0)) {
            // (A phone recording a gesture needs no login: its link's one-time code stands for one.)
            const bool reading = r.method == "GET" || r.method == "HEAD";
            auto header = r.headers.find("x-companion");
            if (!reading && (header == r.headers.end() || header->second != "1")) {
                out = text(403, "missing X-Companion header");
                blocked = true;
            } else if (api && std::none_of(std::begin(kOpenPaths), std::end(kOpenPaths), [&](const char* p) { return r.path == p; }) &&
                       !session_ok(r)) {
                out = text(401, "please log in");
                blocked = true;
            }
        }
        if (!blocked) out = route(r, split_path(r.path));
    }
    const std::pair<const char*, const char*> safety[] = {
        {"Cache-Control", "no-store"},
        {"X-Content-Type-Options", "nosniff"},
        {"X-Frame-Options", "DENY"},
        {"Referrer-Policy", "no-referrer"},
        {"Content-Security-Policy",
         "default-src 'self'; img-src 'self' data: blob:; media-src 'self' blob:; style-src 'self' 'unsafe-inline'"}};
    for (const auto& [name, value] : safety)   // unless the answer has its own (the phone's recorder has)
        if (std::none_of(out.headers.begin(), out.headers.end(), [&](const auto& h) { return h.first == name; }))
            out.headers.emplace_back(name, value);
    return out;
}

// ----- a gesture recorded with a phone (Standard's phone_record.py and its routes)

namespace {

// The files a phone needs to read movement in its browser (MediaPipe for the web and its face and body models:
// Standard's mocap_assets.py, Apache-2.0), on the microSD card's mocap/ folder (tools/fetch_mocap_assets.py).
constexpr std::array<const char*, 5> kMocapFiles = {"vision_bundle.mjs", "vision_wasm_internal.js",
                                                    "vision_wasm_internal.wasm", "face_landmarker.task",
                                                    "pose_landmarker_lite.task"};
constexpr const char* kMocapMissing =
    "the device's card does not have what a phone needs to read movement yet: put the mocap folder on it "
    "(tools/fetch_mocap_assets.py)";
constexpr size_t kMaxPhoneBody = 4 * 1024 * 1024;
constexpr const char* kRecordPolicy =
    "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; img-src 'self' data: blob:; media-src 'self' blob:; "
    "style-src 'self' 'unsafe-inline'";

bool local_name(std::string_view n) { return n == "localhost" || n.rfind("127.", 0) == 0 || n.rfind("[::1]", 0) == 0; }

}  // namespace

std::string Web::mocap_state(std::string& message) {
    message.clear();
    const std::string folder = device_.card_folder().empty() ? "" : files::join(device_.card_folder(), "mocap");
    for (const char* name : kMocapFiles)
        if (folder.empty() || !files::exists(files::join(folder, name))) {
            message = kMocapMissing;
            return "failed";
        }
    return "ready";
}

Value Web::record_status(mocap::Recorder::Session* session) {
    // A recording as the settings page shows it (no code: the page that asked for it has that).
    Value v = Value::make_object();
    v.set("active", Value::make_bool(session != nullptr));
    if (!session) return v;
    std::string message;
    const std::string assets = mocap_state(message);
    const auto strings = [](const std::vector<std::string>& list) {
        Value out = Value::make_array();
        for (const auto& s : list) out.push(Value::make_string(s));
        return out;
    };
    v.set("state", Value::make_string(session->state));
    v.set("moves", strings(session->moves));
    v.set("whole_body", Value::make_bool(false));   // Standard's 3D avatars: none on Lite
    v.set("seconds", session->tracks ? Value::make_number(session->seconds) : Value());
    v.set("saved", strings(session->saved));
    v.set("expires_in", Value::make_number(std::max(0.0, std::trunc(session->expires - now()))));
    v.set("assets", Value::make_string(assets));
    v.set("assets_message", Value::make_string(message));
    return v;
}

void Web::record_changed() { event("recording", json::dump(record_status(recorder_.current(now())))); }

Value Web::recording(mocap::Recorder::Session* session) {
    Value v = record_status(session);
    if (!session) return v;
    v.set("code", Value::make_string(session->code));
    Value links = Value::make_array();
    for (const auto& l : record_links_) links.push(Value::make_string(l));
    v.set("links", std::move(links));
    v.set("short", Value::make_string(record_short_));
    v.set("qr", record_qr_.empty() ? Value() : Value::make_string(record_qr_));
    return v;
}

std::vector<std::string> Web::phone_links(const HttpRequest& r) {
    // The addresses a phone on the home network can open the device at: its Wi-Fi address first, then the one this
    // page used (Standard's _phone_links); a computer's own (localhost) last.
    const auto h = r.headers.find("host");
    const std::string host = h == r.headers.end() ? "" : h->second;
    std::string name = host, port;
    if (!host.empty() && host[0] == '[') {
        const size_t close = host.find(']');
        name = host.substr(0, close == std::string::npos ? host.size() : close + 1);
        if (close != std::string::npos && close + 1 < host.size() && host[close + 1] == ':') port = host.substr(close + 2);
    } else if (const size_t colon = host.rfind(':'); colon != std::string::npos) {
        name = host.substr(0, colon);
        port = host.substr(colon + 1);
    }
    std::string scheme = "http", suffix = !port.empty() && port != "80" ? ":" + port : "";
    {
        std::lock_guard lock(tls_mutex_);   // over the device's own HTTPS while the live camera is on
        if (tls_on_) {
            scheme = "https";
            suffix = tls_port_ == 443 ? "" : ":" + std::to_string(tls_port_);
        }
    }
    std::vector<std::string> names;
    if (device_.lan_address)
        if (std::string a = device_.lan_address(); !a.empty()) names.push_back(a);
    if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    if (names.empty()) names.push_back("192.168.4.1");   // the board's own network, while it is set up
    std::stable_partition(names.begin(), names.end(), [](const std::string& n) { return !local_name(n); });
    std::vector<std::string> out;
    for (const auto& n : names) out.push_back(scheme + "://" + n + suffix);
    return out;
}

// ----- "Copy me": the character moves as a person does, live (Standard's routes and words)

void Web::live_changed() { event("live", json::dump(live_status())); }

Value Web::live_status() {
    const Value settings = device_.settings.get()["live"];
    Value app = Value::make_object();
    {
        std::lock_guard lock(app_mutex_);
        const phone_apps::AppLink* link = app_link_.get();
        const std::string which = link ? link->app() : settings["app"].is_string() ? settings["app"].string() : "vts";
        app.set("connected", Value::make_bool(link != nullptr));
        app.set("app", Value::make_string(which));
        app.set("address", link ? Value::make_string(link->address()) : settings["app_address"]);
        app.set("frames", Value::make_number(link ? static_cast<double>(link->frames()) : 0.0));
        app.set("error", Value::make_string(app_error_));
        app.set("port", Value::make_number(which == "ifm" ? phone_apps::kIfmPort : phone_apps::kVtsPort));
    }
    // The device's own HTTPS for the phone's live camera (Standard's tls.py).
    Value secure = Value::make_object();
    {
        std::lock_guard lock(tls_mutex_);
        secure.set("on", Value::make_bool(tls_on_));
        secure.set("port", tls_on_ ? Value::make_number(tls_port_) : Value());
        secure.set("error", Value::make_string(tls_error_));
        secure.set("fingerprint", Value::make_string(tls_on_ ? crypto::certificate_fingerprint(tls_cert_) : ""));
        secure.set("available", Value::make_bool(static_cast<bool>(https.start)));
    }
    Value v = Value::make_object();
    v.set("camera", settings["camera"]);
    v.set("https", std::move(secure));
    v.set("app", std::move(app));
    v.set("live", live_->status());
    return v;
}

bool Web::start_tls(std::string& why) {
    // Serve the phone's recorder over the device's own HTTPS (for its live camera), naming its home address.
    std::lock_guard lock(tls_mutex_);
    if (tls_on_) return true;
    if (!https.start) return why = "this device does not offer the live camera", false;
    std::vector<std::string> addresses;
    if (device_.lan_address)
        if (std::string a = device_.lan_address(); !a.empty()) addresses.push_back(a);
    std::string certificate;
    int port = 0;
    if (!https.start(addresses, certificate, port, why)) return false;
    tls_on_ = true;
    tls_port_ = port;
    tls_cert_ = std::move(certificate);
    tls_error_.clear();
    return true;
}

void Web::stop_tls() {
    std::lock_guard lock(tls_mutex_);
    if (!tls_on_) return;
    if (https.stop) https.stop();
    tls_on_ = false;
    tls_port_ = 0;
}

void Web::start() {
    // Standard's on_startup: the live camera's HTTPS again, if the owner left it on.
    if (!day::truthy(device_.settings.get()["live"].find("camera"), false)) return;
    std::string why;
    if (!start_tls(why)) {
        std::lock_guard lock(tls_mutex_);
        tls_error_ = why;
    }
}

void Web::stop_app() {
    std::unique_ptr<phone_apps::AppLink> link;
    {
        std::lock_guard lock(app_mutex_);
        link = std::move(app_link_);
    }
    if (!link) return;
    link.reset();   // its thread ends (outside the lock: it may be asking for the status)
    live_->end("app");
}

HttpResponse Web::live_socket(const HttpRequest& r, const std::string& code) {
    // The phone's live camera, copied as it moves (a WebSocket from the recorder page).
    {
        std::lock_guard lock(record_mutex_);
        std::string why;
        bool locked = false;
        if (!recorder_.find(code, now(), why, locked)) return text(locked ? 429 : 404, why);
    }
    if (const auto origin = r.headers.find("origin"); origin != r.headers.end() && !origin->second.empty()) {
        // The live movement comes from the recorder's own page: an origin of another host is refused.
        const std::string& o = origin->second;
        const size_t scheme = o.find("://");
        std::string netloc = scheme == std::string::npos ? "" : o.substr(scheme + 3);
        netloc = netloc.substr(0, netloc.find('/'));
        const auto host = r.headers.find("host");
        if (host == r.headers.end() || netloc != host->second)
            return text(403, "the live movement comes from the recorder's own page");
    }
    stop_app();   // one person copied at a time: the newest
    const Value settings = device_.settings.get()["live"];
    live_->begin("browser", "the phone's live camera", day::truthy(settings.find("mirror"), true));
    HttpResponse out;
    out.status = 101;
    out.socket = std::make_shared<HttpResponse::WebSocket>();
    auto told = std::make_shared<double>(0.0);
    out.socket->message = [this, code, told](std::string_view message, std::string& reply) {
        {
            std::lock_guard lock(record_mutex_);   // the owner stopped the link, or a new one was made: done
            const mocap::Recorder::Session* session = recorder_.current(now());
            if (!session || session->code != code) return false;
        }
        Value data;
        if (!json::parse(message, data) || !data.is_object()) return true;
        if (const Value* mirror = data.find("mirror")) {
            const bool on = day::truthy(mirror, false);
            live_->set_mirror(on);
            Value change = Value::make_object(), live = Value::make_object(), merged;
            live.set("mirror", Value::make_bool(on));
            change.set("live", std::move(live));
            std::string why;
            device_.settings.update(change, merged, why);
        }
        if (day::truthy(data.find("recentre"), false)) live_->recentre();
        if (const Value* frame = data.find("frame")) {
            double width = 0, height = 0;
            mocap::Controls controls;
            std::string why;
            if (mocap::picture_size(data, width, height, why) && mocap::phone_frame_controls(*frame, width, height, 0, controls, why) &&
                !live_->frame(controls, "browser"))
                return false;   // something else is copied now
        }
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (t - *told > 0.5) {
            *told = t;
            reply = json::dump(live_->status());
        }
        return true;
    };
    out.socket->closed = [this] { live_->end("browser"); };
    return out;
}

bool Web::can_make(const Value& entry) {
    StageLink* link = device_.stage();
    const auto have = link ? link->controls() : std::set<std::string>{};
    if (have.empty()) return true;
    for (const Value& need : entry["needs"].items()) {
        bool any = false;
        const std::string& n = need.string();
        for (size_t at = 0; at <= n.size();) {
            size_t bar = n.find('|', at);
            if (bar == std::string::npos) bar = n.size();
            any = any || have.count(n.substr(at, bar - at));
            at = bar + 1;
        }
        if (!any) return false;
    }
    return true;
}

bool Web::try_on_screen(const Value& entry) {
    StageLink* link = device_.stage();
    Value checked;
    std::string problem;
    if (device_.active_id().empty() || !link || !motions::clean(motions::kTry, entry, checked, problem)) return false;
    if (!link->define(std::string(motions::kTry), checked)) return false;
    link->send("{\"gesture\":" + json::quote(motions::kTry) + "}");
    return true;
}

HttpResponse Web::phone(const HttpRequest& r, const std::vector<std::string>& p) {
    const std::string& m = r.method;
    std::string why;
    // The recorder's page itself, Standard's, with its own policy (MediaPipe runs as WebAssembly in the phone's
    // browser; the live camera's WebSocket goes to this same host).
    if (m == "GET" && (p.size() == 1 || (p.size() == 2 && p[1] != "assets"))) {
        HttpResponse page;
        if (!page_ || !page_("record.html", page.body)) return text(404, "the recorder is missing from this build");
        page.type = type_of("record.html");
        const auto h = r.headers.find("host");
        std::string host = h == r.headers.end() ? "" : h->second;
        const bool plain = !host.empty() && std::all_of(host.begin(), host.end(), [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == ':' || c == '[' || c == ']' || c == '%';
        });
        page.headers.emplace_back("Content-Security-Policy",
                                  std::string(kRecordPolicy) + (plain ? "; connect-src 'self' wss://" + host + " ws://" + host : ""));
        return page;
    }
    if (m == "GET" && p.size() == 3 && p[1] == "assets") {
        if (std::find_if(kMocapFiles.begin(), kMocapFiles.end(), [&](const char* f) { return p[2] == f; }) == kMocapFiles.end())
            return text(404, "no such file");
        const std::string path = device_.card_folder().empty() ? "" : files::join(files::join(device_.card_folder(), "mocap"), p[2]);
        struct stat st{};
        if (path.empty() || ::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return text(503, kMocapMissing);
        // The files never change for a name (each is checked against its SHA-256): the phone may keep them, asking
        // again only whether they changed (Standard's). Sent a piece at a time: the WebAssembly is 14 MB.
        HttpResponse file;
        const std::string tag = "\"" + std::to_string(static_cast<long long>(st.st_size)) + "-" +
                                std::to_string(static_cast<long long>(st.st_mtime)) + "\"";
        file.headers.emplace_back("Cache-Control", "no-cache");
        file.headers.emplace_back("ETag", tag);
        if (const auto asked = r.headers.find("if-none-match"); asked != r.headers.end() && asked->second == tag) {
            file.status = 304;
            file.type = type_of(p[2]);
            return file;
        }
        file.type = type_of(p[2]);
        file.stream = [path](const HttpResponse::Writer& write) {
            std::FILE* f = std::fopen(path.c_str(), "rb");
            if (!f) return;
            std::vector<char> piece(32 * 1024);
            for (size_t n; (n = std::fread(piece.data(), 1, piece.size(), f)) > 0;)
                if (!write(std::string_view(piece.data(), n))) break;
            std::fclose(f);
        };
        return file;
    }
    if (p.size() != 3) return text(404, "not found");
    if (m == "GET" && p[2] == "live") return live_socket(r, p[1]);
    std::lock_guard lock(record_mutex_);
    bool locked = false;
    mocap::Recorder::Session* session = recorder_.find(p[1], now(), why, locked);
    if (!session) return text(locked ? 429 : 404, why);
    const std::string cid = device_.active_id();
    if (m == "GET" && p[2] == "info") {
        if (session->state == "waiting") {
            session->state = "opened";
            record_changed();
        }
        const Value status = record_status(session);
        Value character;
        device_.characters.manifest(cid, character);
        Value v = Value::make_object();
        v.set("assets", status["assets"]);
        v.set("assets_message", status["assets_message"]);
        v.set("expires_in", status["expires_in"]);
        v.set("max_seconds", Value::make_number(mocap::kMaxSeconds));
        v.set("character", Value::make_string(!cid.empty() && character["name"].is_string() ? character["name"].string() : ""));
        v.set("layout", mocap::layout());
        v.set("body", Value::make_bool(false));
        v.set("pose_model", Value::make_string("pose_landmarker_lite.task"));
        return reply(v);
    }
    if (m != "POST" || (p[2] != "motion" && p[2] != "play" && p[2] != "save")) return text(404, "not found");
    if (r.body.size() > kMaxPhoneBody) return text(413, "the recording is too large to send");
    Value body;
    if (!json::parse(r.body, body)) return text(400, "send JSON");
    if (!body.is_object()) return text(400, "send an object");
    const bool mirror = day::truthy(body.find("mirror"), false);
    StageLink* link = device_.stage();
    Value v = ok();
    if (p[2] == "motion") {
        // The landmarks of a filmed gesture: made into a clip, played on the screen at once.
        mocap::Tracks tracks;
        std::vector<std::string> moves;
        if (!mocap::make_clip(body, tracks, moves, why)) return text(400, why);
        double seconds = 0;
        for (const auto& [name, keys] : tracks) seconds = std::max(seconds, keys.back().first);
        session->tracks = tracks;
        session->moves = moves;
        session->seconds = seconds;
        session->state = "ready";
        const Value entry = mocap::entry(tracks, mirror);
        const bool played = try_on_screen(entry);
        record_changed();
        Value said = Value::make_array();
        for (const auto& w : moves) said.push(Value::make_string(w));
        v.set("moves", std::move(said));
        v.set("seconds", Value::make_number(seconds));
        v.set("played", Value::make_bool(played));
        v.set("can", Value::make_bool(can_make(entry)));
        v.set("note", Value::make_string(""));
        return reply(v);
    }
    if (!session->tracks) return text(409, "send a gesture first");
    if (p[2] == "play") {
        // The gesture again (swapped left for right, if asked).
        const Value entry = mocap::entry(*session->tracks, mirror);
        v.set("played", Value::make_bool(try_on_screen(entry)));
        v.set("can", Value::make_bool(can_make(entry)));
        return reply(v);
    }
    // Kept with the other gestures, under the name the phone gave it.
    const Value* given = body.find("name");
    const std::string label = given && given->is_string() ? given->string() : given && given->is_bool() && given->boolean() ? "True" : "";
    const std::string name = mocap::gesture_name(label);
    const Value* kind_given = body.find("kind");
    const std::string kind = day::truthy(kind_given, false) && kind_given->is_string() ? kind_given->string()
                           : day::truthy(kind_given, false) ? "?" : "gesture";
    if (kind != "gesture" && kind != "idle") return text(400, "keep it as a gesture or as an idle action");
    std::string words_given = body["words"].is_string() ? body["words"].string() : "";
    std::replace(words_given.begin(), words_given.end(), '[', ' ');
    std::replace(words_given.begin(), words_given.end(), ']', ' ');
    std::u32string words = to_u32(py_words(words_given));
    if (words.size() > 80) words.resize(80);
    // Whether a gesture of that name exists: "added" on this device, "built in", or none.
    std::string origin;
    if (device_.motions().all().find(name)) {
        origin = "added";
    } else if (link) {
        const Value library = link->library();
        const auto gestures = link->gestures(), actions = link->actions();
        if ((library["clips"].is_object() && library["clips"].find(name)) ||
            std::find(gestures.begin(), gestures.end(), name) != gestures.end() ||
            std::find(actions.begin(), actions.end(), name) != actions.end())
            origin = "built in";
    }
    if (!origin.empty() && !day::truthy(body.find("replace"), false)) {
        Value exists = Value::make_object();
        exists.set("exists", Value::make_string(origin));
        exists.set("name", Value::make_string(name));
        HttpResponse out = reply(exists);
        out.status = 409;
        return out;
    }
    Value kept;
    if (!device_.motions().set(name, mocap::entry(*session->tracks, mirror, kind, to_utf8(words)), kept, why)) return text(400, why);
    set_custom_gestures(device_.motions().words());
    if (link) link->define(name, kept);
    session->state = "saved";
    session->saved.push_back(name);
    record_changed();
    v.set("name", Value::make_string(name));
    v.set("kind", Value::make_string(kind));
    v.set("replaced", origin.empty() ? Value() : Value::make_string(origin));
    return reply(v);
}

HttpResponse Web::route(const HttpRequest& r, const std::vector<std::string>& p) {
    const std::string& m = r.method;
    auto is = [&](std::initializer_list<const char*> want) {
        if (want.size() != p.size()) return false;
        size_t i = 0;
        for (const char* w : want) {
            if (std::string_view(w) != "*" && p[i] != w) return false;
            ++i;
        }
        return true;
    };
    Value body;
    std::string why;

    // ----- the page
    if (m == "GET" && p.empty()) {
        HttpResponse page;
        if (!page_ || !page_("index.html", page.body)) return text(404, "the settings page is missing from this build");
        page.type = type_of("index.html");
        return page;
    }
    if (m == "GET" && p.size() == 2 && p[0] == "static") {
        // The settings page's own stylesheet is lite.css: style.css is Standard's, for the phone's recorder.
        const std::string name = p[1] == "lite.css" ? "style.css" : p[1] == "style.css" ? "record.css" : p[1];
        HttpResponse file;
        if (p[1].find("..") != std::string::npos || !page_ || !page_(name, file.body)) return text(404, "not found");
        file.type = type_of(name);
        return file;
    }
    if (!p.empty() && p[0] == "r") return phone(r, p);
    if (m == "GET" && is({"licences"})) {
        HttpResponse file;
        if (!page_ || !page_("licences.txt", file.body)) return text(404, "not found");
        file.type = type_of("licences.txt");
        return file;
    }

    // ----- logging in
    if (m == "GET" && is({"api", "hello"})) {
        Value v = Value::make_object();
        v.set("needs_setup", Value::make_bool(!has_password()));
        v.set("logged_in", Value::make_bool(session_ok(r)));
        return reply(v);
    }
    if (m == "GET" && is({"api", "health"})) {
        Value v = ok();
        v.set("version", Value::make_string(version_));
        return reply(v);
    }
    if (m == "POST" && is({"api", "setup"})) {
        if (has_password()) return text(409, "a password is already set");
        body_object(r, body);
        if (!set_password(body["password"].is_string() ? body["password"].string() : "", why)) return text(400, why);
        return new_session(reply(ok()));
    }
    if (m == "POST" && is({"api", "login"})) {
        {
            std::lock_guard lock(mutex_);
            auto f = failures_.find(r.remote);
            if (f != failures_.end() && f->second.second > now())
                return text(429, "too many attempts; wait " + std::to_string(static_cast<int>(f->second.second - now())) + " seconds");
        }
        body_object(r, body);
        if (!check_password(body["password"].is_string() ? body["password"].string() : "")) {
            {
                std::lock_guard lock(mutex_);
                auto& f = failures_[r.remote];
                ++f.first;
                f.second = f.first >= 5 ? now() + 30 : 0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            return text(401, "wrong password");
        }
        {
            std::lock_guard lock(mutex_);
            failures_.erase(r.remote);
        }
        return new_session(reply(ok()));
    }
    if (m == "POST" && is({"api", "logout"})) {
        {
            std::lock_guard lock(mutex_);
            sessions_.erase(cookie(r, kSessionCookie));
        }
        HttpResponse out = reply(ok());
        out.headers.emplace_back("Set-Cookie", std::string(kSessionCookie) + "=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0");
        return out;
    }
    if (m == "POST" && is({"api", "password"})) {
        body_object(r, body);
        if (!check_password(body["old"].is_string() ? body["old"].string() : "")) return text(401, "the current password is wrong");
        if (!set_password(body["new"].is_string() ? body["new"].string() : "", why)) return text(400, why);
        {
            std::lock_guard lock(mutex_);
            sessions_.clear();
        }
        return new_session(reply(ok()));
    }

    // ----- how the device is, and what happens
    if (m == "GET" && is({"api", "status"})) {
        const Value s = device_.settings.get();
        Value v = Value::make_object();
        v.set("state", Value::make_string(device_.state()));
        v.set("listening", Value::make_bool(device_.state() == "listening"));
        v.set("character", Value::make_string(device_.active_id()));
        v.set("characters", Value::make_number(static_cast<double>(device_.characters.ids().size())));
        Value providers = Value::make_object();
        for (const char* k : {"llm", "stt", "tts"}) providers.set(k, s[k]["provider"].is_string() ? s[k]["provider"] : Value::make_string(""));
        v.set("providers", providers);
        v.set("keys", secret_status(device_.secrets()));
        v.set("uptime", Value::make_number(std::max(0.0, now() - started_)));
        v.set("muted", Value::make_bool(s["microphone"]["muted"].boolean(false)));
        v.set("version", Value::make_string(version_));
        v.set("tier", Value::make_string("lite"));
        Value timers = Value::make_array(), ringing = Value::make_array();
        for (const auto& t : device_.timers()) {
            Value one = Value::make_object();
            one.set("label", Value::make_string(t.label));
            one.set("due", Value::make_number(std::nearbyint(t.due)));
            one.set("kind", Value::make_string(t.kind));
            timers.push(one);
        }
        for (const auto& label : device_.ringing()) ringing.push(Value::make_string(label));
        v.set("timers", timers);
        v.set("ringing", ringing);
        v.set("timezone", Value::make_string(device_.timezone()));
        v.set("can_set_timezone", Value::make_bool(true));
        v.set("backlight", Value::make_bool(static_cast<bool>(device_.backlight)));   // a brightness to set (the board's)
        v.set("screen", Value::make_string(device_.screen_mode()));
        v.set("wake_word", device_.wake_status());
        return reply(v);
    }
    // ----- a gesture recorded with a phone: the owner's side (Standard's routes)
    if (is({"api", "record"}) && (m == "GET" || m == "POST" || m == "DELETE")) {
        std::lock_guard lock(record_mutex_);
        if (m == "DELETE") {
            recorder_.end();
            record_changed();
            return reply(ok());
        }
        if (m == "GET") return reply(recording(recorder_.current(now())));
        // A new link for a phone (any earlier one stops working), with its QR code.
        auto& session = recorder_.start(now());
        const auto links = phone_links(r);
        record_links_.clear();
        for (const auto& base : links) record_links_.push_back(base + "/r/" + session.code);
        record_short_ = links.front() + "/r";
        const std::string svg = qr_svg(record_links_.front());
        record_qr_.clear();
        if (!svg.empty()) {
            // As a data URL, the few characters that must be written as %XX so.
            record_qr_ = "data:image/svg+xml;charset=utf-8,";
            for (unsigned char c : svg) {
                if (std::isalnum(c) || std::string_view(" -_.!~*'()/,:;=").find(static_cast<char>(c)) != std::string_view::npos) {
                    record_qr_ += static_cast<char>(c);
                } else {
                    char hex[4];
                    std::snprintf(hex, sizeof hex, "%%%02X", c);
                    record_qr_ += hex;
                }
            }
        }
        record_changed();
        return reply(recording(&session));
    }

    // ----- "Copy me": the character moves as a person does, live (Standard's routes and words)
    if (is({"api", "live"}) && m == "GET") return reply(live_status());
    if (is({"api", "live"}) && m == "PUT") {
        // The live camera on or off, and how the character copies (like a mirror; an app's nods flipped).
        Value sent;
        if (!json::parse(r.body, sent) || !sent.is_object()) return text(400, "send camera, mirror or flip");
        Value changes = Value::make_object(), change = Value::make_object(), merged;
        for (const char* k : {"camera", "mirror", "flip"})
            if (const Value* v = sent.find(k)) changes.set(k, *v);
        change.set("live", changes);
        std::string problem;
        if (!device_.settings.update(change, merged, problem)) return text(400, problem);
        if (const Value* mirror = changes.find("mirror")) live_->set_mirror(day::truthy(mirror, false));
        if (const Value* flip = changes.find("flip")) live_->set_flip(day::truthy(flip, false));
        if (const Value* camera = changes.find("camera"); camera && camera->is_bool() && camera->boolean()) {
            // The live camera: the device's own HTTPS started (its certificate made the first time).
            std::string failed;
            if (!start_tls(failed)) {
                {
                    std::lock_guard lock(tls_mutex_);
                    tls_error_ = failed;
                }
                Value off = Value::make_object(), group = Value::make_object();
                group.set("camera", Value::make_bool(false));
                off.set("live", std::move(group));
                device_.settings.update(off, merged, problem);
                return text(503, "the live camera could not start: " + failed);
            }
        } else if (camera && camera->is_bool()) {
            stop_tls();
        }
        live_changed();
        return reply(live_status());
    }
    if (is({"api", "live", "app"}) && m == "POST") {
        // Connect to a face-tracking app on the owner's phone, and copy its face.
        Value sent;
        if (!json::parse(r.body, sent) || !sent.is_object()) return text(400, "send the app and the phone's address");
        const Value* given = sent.find("app");
        const std::string app = !given ? "vts" : given->is_string() ? given->string() : json::dump(*given);
        const Value* typed = sent.find("address");
        const std::string text_given = !typed || !day::truthy(typed, false) ? "" : typed->is_string() ? typed->string() : json::dump(*typed);
        std::string address, problem;
        if (!phone_apps::phone_address(text_given, address, problem)) return text(400, problem);
        if (phone_apps::app_label(app).empty()) return text(400, "the app is VTube Studio (or MeowFace) or iFacialMocap");
        stop_app();
        Value change = Value::make_object(), group = Value::make_object(), merged;
        group.set("app", Value::make_string(app));
        group.set("app_address", Value::make_string(address));
        change.set("live", std::move(group));
        if (!device_.settings.update(change, merged, problem)) return text(400, problem);
        auto link = phone_apps::AppLink::start(app, address, [this](const mocap::Controls& c) { live_->frame(c, "app"); }, problem,
                                               device_.app_port, device_.phone_port);
        if (!link) {
            {
                std::lock_guard lock(app_mutex_);
                app_error_ = problem;
            }
            return text(503, problem);
        }
        {
            std::lock_guard lock(app_mutex_);
            app_link_ = std::move(link);
            app_error_.clear();
        }
        const Value settings = merged["live"];
        live_->begin("app", phone_apps::app_label(app), day::truthy(settings.find("mirror"), true),
                     day::truthy(settings.find("flip"), false));
        return reply(live_status());
    }
    if (is({"api", "live", "app"}) && m == "DELETE") {
        stop_app();
        return reply(live_status());
    }
    if (is({"api", "live", "recentre"}) && m == "POST") {
        live_->recentre();
        return reply(live_status());
    }
    if (is({"api", "live", "record"}) && m == "POST") {
        // Record what the character copies, up to 20 seconds, as a gesture for the editor.
        Value sent;
        json::parse(r.body, sent);
        const Value* action = sent.is_object() ? sent.find("action") : nullptr;
        const std::string what = action && action->is_string() ? action->string() : "";
        std::string problem;
        if (what == "start") {
            if (!live_->start_recording(problem)) return text(400, problem);
            return reply(live_status());
        }
        if (what != "stop") return text(400, "start or stop");
        mocap::Tracks tracks;
        if (!live_->stop_recording(tracks, problem)) return text(400, problem);
        const Value entry = mocap::entry(tracks);
        try_on_screen(entry);
        Value moves = Value::make_array();
        for (const auto& w : mocap::describe(tracks)) moves.push(Value::make_string(w));
        double seconds = 0;
        for (const auto& [name, keys] : tracks) seconds = std::max(seconds, keys.back().first);
        Value v = Value::make_object();
        v.set("entry", entry);
        v.set("moves", std::move(moves));
        v.set("seconds", Value::make_number(seconds));
        v.set("can", Value::make_bool(can_make(entry)));
        return reply(v);
    }

    // ----- the Animation tab: what the character is doing, and the gesture editor (Standard's routes and words)
    if (m == "GET" && is({"api", "animation"})) return reply(device_.animation());
    if (m == "POST" && is({"api", "stage", "preview"})) {
        // Move the character on the screen while its movement is being set up: hold some parameters for a moment
        // ({"set": {name: value or null}}), play a gesture, or hand everything back.
        StageLink* link = device_.stage();
        Value sent;
        if (!json::parse(r.body, sent) || !sent.is_object()) return text(400, "send set, gesture or clear");
        const auto number = [](const Value& v, double& out) {   // a number as Python's int or float (a bool is one)
            if (v.is_number()) return out = v.number(), true;
            if (v.is_bool()) return out = v.boolean() ? 1.0 : 0.0, true;
            return false;
        };
        if (const Value* values = sent.find("set")) {
            const Value info = link ? link->param_info() : Value::make_array();
            if (!values->is_object() || values->size() == 0 || values->size() > 8) return text(400, "set names up to 8 parameters");
            std::map<std::string, std::string> out;   // each name once (the last, as Python reads the object)
            for (const auto& [name, value] : values->members()) {
                const Value* param = nullptr;
                for (const auto& i : info.items())
                    if (i["name"].is_string() && i["name"].string() == name) {
                        param = &i;
                        break;
                    }
                if (!param) return text(400, "the character has no parameter called " + name);
                if (value.is_null()) {
                    out[name] = "null";
                    continue;
                }
                double x = 0;
                if (!number(value, x)) return text(400, name + " needs a number");
                const double a = (*param)["min"][0].number(0), b = (*param)["max"][0].number(1);
                out[name] = json::number_text(std::min(std::max(x, std::min(a, b)), std::max(a, b)));
            }
            double ease = 0.3;
            if (const Value* e = sent.find("ease"); e && number(*e, ease)) ease = std::min(std::max(ease, 0.0), 2.0);
            std::string line = "{\"set\":{";
            for (const auto& [name, value] : out) line += (line.back() == '{' ? "" : ",") + json::quote(name) + ":" + value;
            link->send(line + "},\"ease\":" + json::number_text(ease) + "}");
        } else if (const Value* g = sent.find("gesture")) {
            const std::vector<std::string> can = link ? link->gestures() : std::vector<std::string>{};
            if (!g->is_string() || std::find(can.begin(), can.end(), g->string()) == can.end())
                return text(400, "this character cannot make that gesture");
            link->send("{\"gesture\":" + json::quote(g->string()) + "}");
        } else if (day::truthy(sent.find("clear"), false)) {
            if (link) link->send("{\"clear\":true,\"ease\":0.3}");
        } else {
            return text(400, "send set, gesture or clear");
        }
        return reply(ok());
    }
    if (m == "GET" && is({"api", "motions"})) {
        // Every gesture and idle action as the stage has it now, for the editor.
        StageLink* link = device_.stage();
        const Value library = link ? link->describe(3.0) : Value();
        Value v = Value::make_object();
        if (!library.is_object() || !library["clips"].is_object()) {
            v.set("ready", Value::make_bool(false));
            return reply(v);
        }
        Value clips = library["clips"];
        const Value own = device_.motions().all();
        for (const auto& [name, entry] : own.members())
            if (Value* clip = clips.find(name); clip && day::truthy(entry.find("words"), false)) clip->set("words", entry["words"]);
        Value controls = library["controls"];
        if (!controls.is_array() || controls.size() == 0) {
            controls = Value::make_array();
            for (const char* k : motions::kControls) controls.push(Value::make_string(k));
        }
        Value channels = Value::make_array();
        for (const char* c : motions::kChannels) channels.push(Value::make_string(c));
        v.set("ready", Value::make_bool(true));
        v.set("clips", std::move(clips));
        v.set("controls", std::move(controls));
        v.set("channels", std::move(channels));
        return reply(v);
    }
    if ((m == "PUT" || m == "POST") && (is({"api", "motions", "*"}))) {
        // What plays instead must be in the library as the stage last described it.
        const auto instead_known = [&](const Value& entry) -> std::string {
            const Value library = device_.stage() ? device_.stage()->library() : Value();
            const Value* other = entry.find("instead");
            if (other && day::truthy(other, false) && library["clips"].is_object() && !library["clips"].find(other->string()))
                return "there is no gesture called " + other->string() + " to play instead";
            return "";
        };
        Value sent;
        if (!json::parse(r.body, sent)) sent = Value();
        Value entry;
        if (m == "POST" && p[2] == "try") {
            // Play a gesture as it is in the editor, on the device's screen, without keeping it.
            if (!motions::clean(motions::kTry, sent, entry, why)) return text(400, why);
            if (const std::string no = instead_known(entry); !no.empty()) return text(400, no);
            StageLink* link = device_.stage();
            if (!link || !link->define(std::string(motions::kTry), entry)) return text(503, "the character's screen is not running");
            link->send("{\"gesture\":" + json::quote(motions::kTry) + "}");
            Value v = Value::make_object();
            v.set("ok", Value::make_bool(true));
            return reply(v);
        }
        if (m == "PUT") {
            // Save a changed or added gesture on the device, and give it to the stage.
            const std::string name = p[2];
            if (name == motions::kTry) return text(400, "choose another name");
            if (!motions::clean(name, sent, entry, why)) return text(400, why);
            if (const std::string no = instead_known(entry); !no.empty()) return text(400, no);
            Value kept;
            if (!device_.motions().set(name, entry, kept, why)) return text(400, why);
            set_custom_gestures(device_.motions().words());
            if (device_.stage()) device_.stage()->define(name, kept);
            Value v = Value::make_object();
            v.set("ok", Value::make_bool(true));
            v.set("saved", kept);
            return reply(v);
        }
    }
    if (m == "DELETE" && is({"api", "motions", "*"})) {
        // Put a changed gesture back as built, or take an added one away.
        const std::string name = p[2];
        if (!motions::good_name(name)) return text(400, "no such gesture");
        device_.motions().remove(name);
        set_custom_gestures(device_.motions().words());
        if (device_.stage()) device_.stage()->undefine(name);
        Value v = Value::make_object();
        v.set("ok", Value::make_bool(true));
        return reply(v);
    }
    if (m == "GET" && is({"api", "events"})) {
        long since = std::strtol(query_value(r.query, "since").c_str(), nullptr, 10);
        std::string list = "[";
        long next = since;
        {
            std::lock_guard lock(mutex_);
            if (since >= next_event_) since = next = 0;   // numbered by a device since restarted: all it has
            for (const auto& [n, e] : events_) {
                if (n <= since) continue;
                list += (list.size() > 1 ? "," : "") + e;
                next = n;
            }
        }
        HttpResponse out;
        out.body = "{\"events\":" + list + "],\"next\":" + std::to_string(next) + "}";
        return out;
    }

    // ----- settings and keys
    if (m == "GET" && is({"api", "settings"})) return reply(device_.settings.get());
    if (m == "PUT" && is({"api", "settings"})) {
        if (!body_object(r, body)) return text(400, "settings must be an object");
        if (device_.settings.get()["family_safe"]["on"].boolean(false) && body["family_safe"].find("on") &&
            !body["family_safe"]["on"].boolean(true))
            return text(403, "turning family-safe mode off needs the password again");
        Value merged;
        if (!device_.settings.update(body, merged, why)) return text(400, why);
        device_.changed();
        return reply(merged);
    }
    if (m == "POST" && is({"api", "microphone"})) {
        if (!body_object(r, body) || !body["muted"].is_bool()) return text(400, "muted must be true or false");
        Value change = Value::make_object(), group = Value::make_object(), merged;
        group.set("muted", body["muted"]);
        change.set("microphone", group);
        if (!device_.settings.update(change, merged, why)) return text(400, why);
        device_.changed();
        Value v = Value::make_object();
        v.set("muted", body["muted"]);
        return reply(v);
    }
    if (m == "POST" && is({"api", "family-safe"})) {
        if (!body_object(r, body) || !body["on"].is_bool()) return text(400, "on must be true or false");
        const bool on = body["on"].boolean();
        if (!on && !check_password(body["password"].is_string() ? body["password"].string() : "")) return text(401, "the password is wrong");
        Value change = Value::make_object(), group = Value::make_object(), merged;
        group.set("on", Value::make_bool(on));
        change.set("family_safe", group);
        if (!device_.settings.update(change, merged, why)) return text(400, why);
        device_.changed();
        event("device", on ? "{\"family_safe\":true}" : "{\"family_safe\":false}");
        Value v = Value::make_object();
        v.set("on", Value::make_bool(on));
        return reply(v);
    }
    if (m == "GET" && is({"api", "keys"})) return reply(secret_status(device_.secrets()));
    if (m == "PUT" && is({"api", "keys", "*"})) {
        body_object(r, body);
        if (!set_secret(device_.secrets(), p[2], body["value"].is_string() ? body["value"].string() : "", why)) return text(400, why);
        device_.changed();
        return reply(secret_status(device_.secrets()));
    }

    // ----- the owner's day: the weather, special days, wake-ups, timers (Standard's day routes)
    if (m == "GET" && is({"api", "day"})) return reply(device_.day_status());
    if (m == "GET" && is({"api", "places"})) {
        // Towns whose name starts with what was typed, from the list kept on the device: nothing is sent anywhere.
        Value v = Value::make_object();
        v.set("places", Value::make_array(device_.places().search(query_value(r.query, "q"), device_.timezone(), device_.zones())));
        return reply(v);
    }
    if (m == "POST" && is({"api", "weather", "check"})) {
        const Value s = device_.settings.get();
        const std::string zone = device_.timezone();
        if (weather::Weather::provider(s).empty()) return text(409, "choose a weather service first");
        if (!device_.weather().on(s)) return text(409, "add the weather service's key first");
        if (!device_.weather().place(s, zone).is_object()) return text(409, "choose your town first");
        device_.weather_now();
        Value status = device_.day_status();
        if (status["weather"].is_null() && status["problem"].string().empty())
            status.set("problem", Value::make_string("no weather yet; it tries again in ten minutes"));
        return reply(status);
    }
    if (m == "POST" && is({"api", "alarms", "stop"})) {
        const bool stopped = device_.stop_ringing();
        Value status = device_.day_status();
        status.set("stopped", Value::make_bool(stopped));
        return reply(status);
    }
    if (m == "POST" && is({"api", "alarms", "try"})) {
        if (!device_.try_wake_up()) return text(409, "an alarm is ringing; stop it first");
        return reply(device_.day_status());
    }
    if (m == "DELETE" && p.size() == 3 && p[0] == "api" && p[1] == "timers") {
        if (!device_.cancel_timer(p[2])) return text(404, "there is no such timer or alarm");
        return reply(device_.day_status());
    }
    // ----- Wi-Fi (Standard's routes and words)
    if (m == "GET" && is({"api", "wifi"})) return reply(device_.wifi_status());
    if (m == "POST" && is({"api", "wifi"})) {
        if (!device_.has_wifi()) return text(404, "this device has no Wi-Fi control");
        body_object(r, body);
        const auto field = [&](const char* k) { return body[k].is_string() ? body[k].string() : std::string(); };
        if (!device_.join_wifi(field("ssid"), field("password"), why)) return text(400, why);
        Value v = Value::make_object();
        v.set("ok", Value::make_bool(true));
        return reply(v);
    }
    if (m == "POST" && is({"api", "timezone"})) {
        body_object(r, body);
        if (!device_.set_timezone(body["zone"].is_string() ? body["zone"].string() : "", why)) return text(400, why);
        Value v = Value::make_object();
        v.set("timezone", Value::make_string(device_.timezone()));
        return reply(v);
    }

    // ----- backgrounds: a picture behind the character (Standard's routes, its words)
    auto backgrounds_status = [&] {
        Value v = Value::make_object();
        v.set("default", device_.settings.get()["background"]);
        v.set("pictures", device_.backgrounds().pictures());
        const std::string active = device_.active_id();
        v.set("active", active.empty() ? Value() : Value::make_string(active));
        return v;
    };
    if (m == "GET" && is({"api", "backgrounds"})) return reply(backgrounds_status());
    if (m == "GET" && is({"api", "backgrounds", "*", "thumb"})) {
        // The picture itself (Standard makes a small one with Pillow; the page shows this one small).
        const std::string file = device_.backgrounds().path(p[2]);
        HttpResponse out;
        if (file.empty() || !files::read(file, out.body)) return text(404, "no such background");
        out.type = "image/jpeg";
        out.headers.emplace_back("Cache-Control", "no-cache");
        return out;
    }
    if (m == "POST" && is({"api", "backgrounds"})) {
        std::string id;
        if (!device_.backgrounds().add(r.body, query_value(r.query, "title"), now(), id, why)) return text(400, why);
        Value v = backgrounds_status();
        v.set("added", Value::make_string(id));
        return reply(v);
    }
    if (m == "DELETE" && is({"api", "backgrounds", "*"})) {
        if (!device_.backgrounds().remove(p[2])) return text(404, "no such background of yours");
        device_.show_background();
        return reply(backgrounds_status());
    }
    if (m == "PUT" && is({"api", "backgrounds", "default"})) {
        if (!body_object(r, body)) return text(400, "send choice, dim and parallax");
        Value changes = Value::make_object();
        for (const char* k : {"choice", "dim", "parallax", "every"})
            if (const Value* v = body.find(k)) changes.set(k, *v);
        if (const Value* c = changes.find("choice"); c && !(c->is_string() && device_.backgrounds().known(c->string())))
            return text(400, "there is no background called " + (c->is_string() ? c->string() : json::dump(*c)));
        Value change = Value::make_object(), merged;
        change.set("background", changes);
        if (!device_.settings.update(change, merged, why)) return text(400, why);
        device_.changed();
        device_.show_background();
        return reply(backgrounds_status());
    }
    if (is({"api", "characters", "*", "background"}) && (m == "GET" || m == "PUT")) {
        const std::string cid = p[2];
        const auto ids = device_.characters.ids();
        if (std::find(ids.begin(), ids.end(), cid) == ids.end()) return text(404, "no such character");
        if (m == "GET") {
            const Value own = device_.characters.device_settings(cid)["background"];
            Value v = Value::make_object();
            v.set("choice", Value::make_string(own["choice"].is_string() && !own["choice"].string().empty() ? own["choice"].string() : "default"));
            v.set("dim", own["dim"].is_number() ? own["dim"] : Value());
            return reply(v);
        }
        if (!body_object(r, body)) return text(400, "send choice and dim");
        const Value choice = body.find("choice") ? body["choice"] : Value::make_string("default");
        if (!(choice.is_string() && (choice.string() == "default" || device_.backgrounds().known(choice.string()))))
            return text(400, "there is no background called " + (choice.is_string() ? choice.string() : json::dump(choice)));
        const Value dim = body.find("dim") ? body["dim"] : Value();
        if (!dim.is_null() && !(dim.is_number() && dim.number() >= 0 && dim.number() <= 0.8))
            return text(400, "dim is a number from 0 to 0.8");
        Value bg = Value::make_object(), own = Value::make_object();
        bg.set("choice", choice);
        bg.set("dim", dim);
        own.set("background", bg);
        device_.characters.set_device_settings(cid, own);
        if (cid == device_.active_id()) device_.show_background();
        return reply(bg);
    }

    // ----- software updates (Standard's routes and words, docs/32-updates.md)
    auto update_status = [&] {
        Value v = device_.updates().status();
        v.set("settings", device_.settings.get()["updates"]);
        v.set("busy", Value::make_bool(!device_.updating().empty()));
        v.set("doing", Value::make_string(device_.updating()));
        return v;
    };
    if (m == "GET" && is({"api", "update"})) return reply(update_status());
    if (m == "POST" && is({"api", "update", "check"})) {
        Value found;
        const std::atomic<bool> going_on{false};
        if (!device_.updates().check(now(), found, why, going_on)) return text(502, why);
        return reply(update_status());
    }
    if (m == "POST" && is({"api", "update", "install"})) {
        // Installed on the updates' own thread: the page follows along.
        const Value s = device_.updates().status();
        if (s["ready"].is_null() && s["found"].is_null()) return text(400, "there is no update to install");
        if (!device_.updates().can_update()) return text(400, "this copy of the software cannot be updated from here");
        device_.request_install();
        return reply(ok());
    }
    if (m == "PUT" && is({"api", "update", "file"})) {
        // An update file the owner chooses (for a device without internet, or from support). The board's server
        // writes it to the card as it arrives (spool); otherwise it is written there now.
        std::string path = r.body_file;
        if (!device_.updating().empty()) {
            if (!path.empty()) files::remove(path);
            return text(409, "an update is under way; try again once it has finished");
        }
        if (path.empty()) {
            if (r.body.size() > updates::kMaxUpdate) return text(413, "the update file is too large");
            path = files::join(device_.updates().folder(), "upload.part");
            if (!files::write(path, r.body)) return text(507, "there is not enough room on the card for this update");
        }
        updates::Checked checked;
        if (!device_.updates().accept(path, checked, why)) return text(400, why);
        Value v = ok();
        v.set("version", Value::make_string(checked.version));
        v.set("notes", Value::make_string(checked.notes));
        v.set("kind", Value::make_string("software"));
        return reply(v);
    }
    if (m == "POST" && is({"api", "update", "rollback"})) {
        if (!device_.go_back(why)) return text(400, why);
        return reply(ok());
    }
    if (m == "PUT" && is({"api", "update", "settings"})) {
        body_object(r, body);
        const Value* check = body.is_object() ? body.find("check") : nullptr;
        const Value* install = body.is_object() ? body.find("auto_install") : nullptr;
        if (!body.is_object() || (check && !check->is_bool()) || (install && !install->is_bool()))
            return text(400, "send check and auto_install as true or false");
        const Value current = device_.settings.get()["updates"];
        Value u = Value::make_object();
        u.set("check", check ? *check : Value::make_bool(current["check"].boolean(true)));
        u.set("auto_install", install ? *install : Value::make_bool(current["auto_install"].boolean(true)));
        Value change = Value::make_object(), merged;
        change.set("updates", u);
        if (!device_.settings.update(change, merged, why)) return text(400, why);
        return reply(update_status());
    }

    // ----- backups: everything the owner made, in one file (keys, the password and Wi-Fi are never in it)
    if (m == "GET" && is({"api", "backup"})) {
        HttpResponse out;
        out.type = "application/zip";
        out.stream = [this](const HttpResponse::Writer& write) {
            Value info;
            backup::make(device_, info, write);
        };
        char day[16];
        const std::time_t t = static_cast<std::time_t>(now());
        std::tm tm{};
        localtime_r(&t, &tm);
        std::strftime(day, sizeof day, "%Y%m%d", &tm);
        out.headers.emplace_back("Content-Disposition", std::string("attachment; filename=\"companion-backup-") + day + ".zip\"");
        return out;
    }
    if (m == "PUT" && is({"api", "backup"})) {
        Value done;
        device_.interrupt();
        if (!backup::restore(device_, r.body, done, why)) return text(400, why);
        device_.changed();   // the conversation starts again, with the restored character and settings
        std::string list = "[";
        for (const auto& c : done["characters"].items()) list += (list.size() > 1 ? "," : "") + json::quote(c["id"].string());
        event("backup", "{\"did\":\"restored\",\"characters\":" + list + "]}");
        return reply(done);
    }

    // ----- testing the services, and choosing from their lists
    if (m == "POST" && p.size() == 3 && p[0] == "api" && p[1] == "test") {
        if (p[2] != "llm" && p[2] != "stt" && p[2] != "tts") return text(404, "not found");
        std::string message;
        const Outcome o = device_.test(p[2], message);
        Value v = Value::make_object();
        v.set("ok", Value::make_bool(o.ok));
        v.set("message", Value::make_string(o.ok ? message : o.message.empty() ? "timed out" : o.message));
        return reply(v);
    }
    if (m == "GET" && is({"api", "models"})) {
        std::vector<std::string> names;
        const Outcome o = device_.models(names);
        Value v = Value::make_object(), list = Value::make_array();
        for (const auto& n : names) list.push(Value::make_string(n));
        v.set("ok", Value::make_bool(o.ok));
        if (!o.ok) v.set("message", Value::make_string(o.message));
        v.set("models", list);
        return reply(v);
    }
    if (m == "GET" && is({"api", "voices"})) {
        const std::string provider = py_lower_ascii(py_strip(query_value(r.query, "provider")));
        Value v = Value::make_object(), list = Value::make_array();
        std::vector<VoiceChoice> found;
        Outcome o;
        const auto& known = voice_services();
        if (!provider.empty() && provider != "local" && std::find(known.begin(), known.end(), provider) == known.end())
            o = {false, "unknown voice service: " + provider, false};
        else
            o = device_.voices(provider, found);
        for (const auto& c : found) {
            Value one = Value::make_object();
            one.set("id", Value::make_string(c.id));
            one.set("name", Value::make_string(c.name));
            list.push(one);
        }
        v.set("ok", Value::make_bool(o.ok));
        if (!o.ok) v.set("message", Value::make_string(o.message));
        v.set("voices", list);
        return reply(v);
    }

    // ----- characters
    if (m == "GET" && is({"api", "characters"})) {
        Value v = Value::make_object();
        v.set("active", Value::make_string(device_.active_id()));
        v.set("characters", Value::make_array(device_.characters.list()));
        return reply(v);
    }
    if (m == "POST" && is({"api", "characters"})) {
        if (r.body.size() > kMaxUpload) return text(413, "the character file is too large");
        std::string id;
        char today[16];
        const std::time_t t = static_cast<std::time_t>(now());
        std::tm tm{};
        localtime_r(&t, &tm);
        std::strftime(today, sizeof today, "%Y-%m-%d", &tm);
        if (!device_.characters.install(r.body, query_value(r.query, "replace") == "1", id, why, today)) return text(400, why);
        event("character", "{\"id\":" + json::quote(id) + ",\"did\":\"installed\"}");
        if (device_.characters.ids().size() == 1) device_.activate(id, why);
        else device_.changed();
        Value v = Value::make_object();
        v.set("id", Value::make_string(id));
        return reply(v);
    }
    if (p.size() >= 3 && p[0] == "api" && p[1] == "characters") {
        const std::string& cid = p[2];
        const auto ids = device_.characters.ids();
        if (std::find(ids.begin(), ids.end(), cid) == ids.end()) return text(404, "no such character");
        if (m == "POST" && p.size() == 4 && p[3] == "activate") {
            if (!device_.activate(cid, why)) return text(400, why);
            return reply(ok());
        }
        if (m == "DELETE" && p.size() == 3) {
            if (cid == device_.active_id() && ids.size() > 1) device_.activate(*std::find_if(ids.begin(), ids.end(), [&](const std::string& c) { return c != cid; }), why);
            device_.changed();
            device_.characters.remove(cid);
            return reply(ok());
        }
        if (m == "GET" && p.size() == 4 && p[3] == "preview") {
            HttpResponse out;
            if (!device_.characters.read(cid, "preview.png", out.body)) return text(404, "no preview");
            out.type = "image/png";
            return out;
        }
        if (p.size() == 4 && p[3] == "persona") {
            if (m == "GET") {
                const Value mine = device_.characters.device_settings(cid);
                std::string sample;
                Value v = Value::make_object();
                v.set("persona", Value::make_string(device_.characters.persona(cid)));
                v.set("device", mine.is_object() ? mine : Value::make_object());
                v.set("form", mine["persona_form"].is_object() ? mine["persona_form"] : Value::make_object());
                v.set("questions", persona::names());
                v.set("has_voice_sample", Value::make_bool(device_.characters.read(cid, "voice/sample.wav", sample)));
                // The services that clone a voice (Standard's list): whether a key is kept for each, what each takes.
                Value cloning = Value::make_array();
                for (const auto& service : cloning::services()) {
                    Value c = Value::make_object();
                    c.set("id", Value::make_string(service.id));
                    c.set("label", Value::make_string(service.label));
                    c.set("has_key", Value::make_bool(!device_.secrets().get(service.secret).empty()));
                    Value formats = Value::make_array();
                    for (const auto& f : service.formats) formats.push(Value::make_string(f));
                    c.set("formats", std::move(formats));
                    c.set("max_mb", Value::make_number(static_cast<double>(service.max_bytes >> 20)));
                    c.set("languages", Value::make_bool(service.languages));
                    cloning.push(std::move(c));
                }
                v.set("cloning_providers", std::move(cloning));
                return reply(v);
            }
            if (m == "PUT") {
                if (!body_object(r, body)) return text(400, "send the persona as text");
                std::string written;
                if (body.find("form")) {
                    // The guided form: the answers are kept, so the form can be opened again.
                    Value form;
                    if (!persona::clean(body["form"], form, why) || !persona::build(form, written, why)) return text(400, why);
                    if (!device_.characters.set_persona(cid, written, why)) return text(400, why);
                    Value change = Value::make_object();
                    change.set("persona_form", form);
                    device_.characters.set_device_settings(cid, change);
                } else if (body.find("persona")) {
                    if (!device_.characters.set_persona(cid, body["persona"].is_string() ? body["persona"].string() : "", why))
                        return text(400, why);
                }
                if ((body.find("form") || body.find("persona")) &&
                    !device_.characters.device_settings(cid)["temperament"].size()) {
                    // A first temperament from the personality (a shy character moves less); the sliders change it.
                    Value first = Value::make_object();
                    first.set("temperament", temperament::to_json(temperament::suggest(device_.characters.persona(cid))));
                    device_.characters.set_device_settings(cid, first);
                    if (cid == device_.active_id()) device_.use_character_motion(cid);
                }
                Value change = Value::make_object();
                if (body.find("voice")) {
                    std::u32string voice = to_u32(body["voice"].is_string() ? body["voice"].string() : "");
                    if (voice.size() > 200) voice.resize(200);
                    change.set("voice", Value::make_string(to_utf8(voice)));
                }
                if (body.find("voice_provider")) {
                    const std::string vp = py_lower_ascii(py_strip(body["voice_provider"].is_string() ? body["voice_provider"].string() : ""));
                    static const char* kVoices[] = {"local", "elevenlabs", "cartesia", "fishaudio", "inworld", "minimax", "deepgram",
                                                    "google", "openai", "groq", "openrouter", "gemini", "custom"};
                    if (!vp.empty() && std::none_of(std::begin(kVoices), std::end(kVoices), [&](const char* k) { return vp == k; }))
                        return text(400, "unknown voice service: " + vp);
                    change.set("voice_provider", Value::make_string(vp));
                }
                if (change.size()) device_.characters.set_device_settings(cid, change);
                device_.changed();
                Value v = ok();
                if (!written.empty()) v.set("persona", Value::make_string(written));
                return reply(v);
            }
        }
        // ----- how the character moves (Standard's movement settings, temperament and gestures switched off)
        const auto temper = [&](Value v) {
            const Value mine = device_.characters.device_settings(cid);
            const Value& saved = mine["temperament"];
            v.set("temperament", saved.size() ? temperament::to_json(temperament::clean(saved)) : Value());
            v.set("suggested", temperament::to_json(temperament::suggest(device_.characters.persona(cid))));
            Value off = Value::make_array();
            for (const auto& g : mine["gestures_off"].items()) off.push(g);
            v.set("gestures_off", off);
            return v;
        };
        if (m == "GET" && p.size() == 4 && p[3] == "movement") {
            const bool active = cid == device_.active_id();
            StageLink* link = device_.stage();
            const Value info = link ? link->param_info() : Value::make_array();
            const bool ready = active && info.size() > 0;
            Value v = Value::make_object();
            v.set("active", Value::make_bool(active));
            v.set("ready", Value::make_bool(ready));
            Value movements = Value::make_array();
            for (const auto& [control, label] : kMovements) {
                Value c = Value::make_object();
                c.set("control", Value::make_string(control));
                c.set("label", Value::make_string(label));
                movements.push(std::move(c));
            }
            v.set("controls", std::move(movements));
            v.set("current", ready ? link->controls_now() : Value::make_array());
            v.set("params", ready ? info : Value::make_array());
            Value gestures = Value::make_array(), actions = Value::make_array();
            if (ready) {
                for (const auto& g : link->gestures()) gestures.push(Value::make_string(g));
                for (const auto& a : link->actions()) actions.push(Value::make_string(a));
            }
            v.set("gestures", gestures);
            v.set("actions", actions);
            const Value saved = device_.characters.device_settings(cid)["controls"];
            v.set("saved", saved.is_object() ? saved : Value::make_object());
            v.set("own_motions", Value());   // (a Live2D-format model's own idle motions: none on Lite)
            return reply(temper(v));
        }
        if (m == "PUT" && p.size() == 4 && p[3] == "movement") {
            // Save the movement settings ({control: {"param", "invert"} or null to switch it off}) and show the
            // character with them. Controls left out keep the stage's own choice.
            const Value* controls = body_object(r, body) ? body.find("controls") : nullptr;
            if (!controls || !controls->is_object()) return text(400, "send the controls to set");
            const bool active = cid == device_.active_id();
            std::set<std::string> known;
            const Value params = active && device_.stage() ? device_.stage()->param_info() : Value::make_array();
            for (const auto& info : params.items())
                if (info["name"].is_string()) known.insert(info["name"].string());
            Value clean = Value::make_object();
            for (const auto& [key, spec] : controls->members()) {
                const std::string label = movement_label(key);
                if (label.empty()) return text(400, "unknown movement: " + key);
                if (spec.is_null()) {
                    clean.set(key, Value());
                    continue;
                }
                const Value* param = spec.is_object() ? spec.find("param") : nullptr;
                if (!param || !param->is_string() || py_strip(param->string()).empty())
                    return text(400, label + " needs one of the character's parameters");
                if (!known.empty() && !known.count(param->string()))
                    return text(400, "this character has no parameter called " + param->string());
                std::u32string name = to_u32(param->string());
                if (name.size() > 100) name.resize(100);
                Value entry = Value::make_object();
                entry.set("param", Value::make_string(to_utf8(name)));
                if (day::truthy(spec.find("invert"), false)) entry.set("invert", Value::make_bool(true));
                clean.set(key, std::move(entry));
            }
            Value change = Value::make_object();
            change.set("controls", clean);
            device_.characters.set_device_settings(cid, change);
            if (active) device_.show_again();   // the screen loads the character again, with them
            Value v = ok();
            v.set("saved", std::move(clean));
            return reply(v);
        }
        if (m == "POST" && p.size() == 4 && p[3] == "voice") {
            // Clone a voice for the character from a recording (or the character file's own sample), on the service
            // asked for, and speak with it (Standard's clone_voice, in its words).
            const Value tts = device_.settings.get()["tts"];
            const std::string asked = query_value(r.query, "provider"), usual = tts["provider"].is_string() ? tts["provider"].string() : "";
            const std::string provider = py_lower_ascii(py_strip(!asked.empty() ? asked : cloning::find(usual) ? usual : "elevenlabs"));
            const cloning::Service* service = cloning::find(provider);
            if (!service) return text(400, "unknown voice cloning service: " + provider);
            if (device_.secrets().get(service->secret).empty())
                return text(400, "set a " + service->label + " key first (under AI services)");
            const std::string said = query_value(r.query, "language");
            std::u32string language = to_u32(py_strip(said.empty() ? std::string("en") : said));
            if (language.size() > 20) language.resize(20);
            std::string own;
            std::string_view sample = r.body;
            if (query_value(r.query, "use_package_sample") == "1") {
                if (!device_.characters.read(cid, "voice/sample.wav", own)) return text(400, "this character has no voice sample of its own");
                sample = own;
            }
            std::string ext, type;
            if (!cloning::sniff_audio(sample, ext, type, why)) return text(400, why);
            const auto upper = [](std::string s) {
                for (char& c : s) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
                return s;
            };
            if (std::find(service->formats.begin(), service->formats.end(), ext) == service->formats.end()) {
                std::string kinds;
                for (const auto& f : service->formats) kinds += (kinds.empty() ? "" : ", ") + upper(f);
                return text(400, service->label + " accepts " + kinds + " recordings for voice cloning (got " + upper(ext) + ")");
            }
            if (sample.size() > service->max_bytes)
                return text(400, service->label + " accepts recordings up to " + std::to_string(service->max_bytes >> 20) + " MB");
            if (sample.size() > cloning::kMaxSample)
                return text(400, "the device sends recordings of up to " + std::to_string(cloning::kMaxSample >> 20) +
                                     " MB for cloning: a shorter one, or an MP3, is enough");
            Value manifest;
            std::string name = cid;
            if (device_.characters.manifest(cid, manifest) && manifest.find("name") && manifest["name"].is_string()) name = manifest["name"].string();
            std::string voice;
            if (const Outcome o = device_.clone_voice(*service, name, sample, to_utf8(language), voice); !o.ok) return text(502, o.message);
            Value change = Value::make_object();
            change.set("voice", Value::make_string(voice));
            change.set("voice_provider", Value::make_string(provider));
            device_.characters.set_device_settings(cid, change);
            device_.changed();
            Value v = Value::make_object();
            v.set("voice", Value::make_string(voice));
            v.set("provider", Value::make_string(provider));
            return reply(v);
        }
        if (m == "PUT" && p.size() == 4 && p[3] == "shot") {
            // How much of the character the screen shows (Standard's shot, which Standard offers for its 3D avatars;
            // L-020): kept for the character, and the camera eases there at once if it is on the screen.
            if (!body_object(r, body)) return text(400, "send the shot");
            const Value* shot = body.find("shot");
            if (!shot || !shot->is_string() || std::find(kShots.begin(), kShots.end(), shot->string()) == kShots.end())
                return text(400, "shot is one of: upper, bust, full");
            Value change = Value::make_object();
            change.set("shot", *shot);
            device_.characters.set_device_settings(cid, change);
            if (cid == device_.active_id() && device_.stage()) device_.stage()->send("{\"shot\":" + json::quote(shot->string()) + "}");
            Value v = ok();
            v.set("shot", *shot);
            return reply(v);
        }
        if (m == "DELETE" && p.size() == 4 && p[3] == "movement") {
            Value change = Value::make_object();
            change.set("controls", Value::make_object());
            device_.characters.set_device_settings(cid, change);
            if (cid == device_.active_id()) device_.show_again();
            return reply(ok());
        }
        if (m == "PUT" && p.size() == 4 && p[3] == "temperament") {
            if (!body_object(r, body)) return text(400, "send liveliness, expressiveness and gestures_off");
            Value change = Value::make_object();
            if (body.find("liveliness") || body.find("expressiveness"))
                change.set("temperament", temperament::to_json(temperament::clean(body)));
            if (const Value* off = body.find("gestures_off")) {
                std::set<std::string> names;
                bool fine = off->is_array();
                for (const auto& g : fine ? off->items() : std::vector<Value>{}) {
                    const bool named = g.is_string() && !g.string().empty() && g.string().size() <= 40 &&
                                       std::all_of(g.string().begin(), g.string().end(), [](char c) { return (c >= 'a' && c <= 'z') || c == '_'; });
                    if (!named) {
                        fine = false;
                        break;
                    }
                    names.insert(g.string());
                }
                if (!fine) return text(400, "gestures_off is a list of gesture names");
                Value list = Value::make_array();
                for (const auto& n : names) {
                    if (list.size() >= 100) break;
                    list.push(Value::make_string(n));
                }
                change.set("gestures_off", list);
            }
            device_.characters.set_device_settings(cid, change);
            if (cid == device_.active_id()) device_.use_character_motion(cid);
            return reply(temper(ok()));
        }
        return text(404, "not found");
    }

    // ----- memory
    if (p.size() >= 3 && p[0] == "api" && p[1] == "memory") {
        const std::string& cid = p[2];
        const auto ids = device_.characters.ids();
        if (std::find(ids.begin(), ids.end(), cid) == ids.end()) return text(404, "no such character");
        CharacterMemory& memory = device_.memory(cid);
        const double t = now();
        auto number = [&](const std::string& s, int64_t& out) {
            char* end = nullptr;
            out = std::strtoll(s.c_str(), &end, 10);
            return !s.empty() && end && *end == '\0';
        };
        if (p.size() == 3) {
            if (m == "GET") {
                memory.close_stale(t);   // one gone quiet is shown as ended, waiting to be summed up
                auto mems = memory.memories();
                std::stable_sort(mems.begin(), mems.end(), [](const Value& a, const Value& b) {
                    auto key = [](const Value& x) {
                        return std::make_tuple(-static_cast<int>(x["pinned"].boolean(false)), -x["importance"].number(3), -x["updated"].number(0));
                    };
                    return key(a) < key(b);
                });
                std::vector<Value> retired;
                for (auto& x : memory.memories(true))
                    if (x["status"].is_string() && x["status"].string() != "active") retired.push_back(x);
                if (retired.size() > 100) retired.erase(retired.begin(), retired.end() - 100);
                std::reverse(retired.begin(), retired.end());
                std::vector<Value> sessions = memory.sessions();
                const size_t count = sessions.size();
                if (sessions.size() > 300) sessions.erase(sessions.begin(), sessions.end() - 300);
                std::reverse(sessions.begin(), sessions.end());
                for (auto& s : sessions) s.set("when", Value::make_string(memory::when(s["start"].number(0), t)));
                Value cats = Value::make_array();
                for (const auto& c : memory::kCategories) cats.push(Value::make_string(c));
                Value v = Value::make_object();
                v.set("notes", Value::make_string(memory.notes()));
                v.set("memories", Value::make_array(mems));
                v.set("retired", Value::make_array(retired));
                v.set("categories", cats);
                v.set("sessions", Value::make_array(sessions));
                v.set("session_count", Value::make_number(static_cast<double>(count)));
                if (auto open = memory.open_session()) {
                    Value o = *open;
                    o.set("when", Value::make_string(memory::when((*open)["start"].number(0), t)));
                    o.set("turns_now", Value::make_array(memory.session_turns(static_cast<int64_t>((*open)["id"].number()))));
                    v.set("open", o);
                } else {
                    v.set("open", Value());
                }
                auto diary = memory.diary();
                if (diary.size() > 200) diary.erase(diary.begin(), diary.end() - 200);
                std::reverse(diary.begin(), diary.end());
                v.set("diary", Value::make_array(diary));
                return reply(v);
            }
            if (m == "PUT") {
                if (!body_object(r, body) || (body.find("notes") && !body["notes"].is_string())) return text(400, "send the notes as text");
                memory.set_notes(body["notes"].is_string() ? body["notes"].string() : "");
                return reply(ok());
            }
            if (m == "DELETE") {
                memory.clear();
                return reply(ok());
            }
        }
        if (m == "POST" && p.size() == 4 && p[3] == "new") {
            const auto closed = memory.new_conversation();
            device_.keep_memory();
            Value v = ok();
            v.set("ended", closed ? (*closed)["id"] : Value());
            return reply(v);
        }
        int64_t id = 0;
        if (p.size() == 5 && p[3] == "sessions") {
            if (!number(p[4], id)) return text(404, "not found");
            if (m == "GET") {
                Value v = Value::make_object();
                v.set("turns", Value::make_array(memory.transcript(id)));
                return reply(v);
            }
            if (m == "PUT") {
                body_object(r, body);
                const bool words = (body["summary"].is_string() && !py_strip(body["summary"].string()).empty()) ||
                                   (body["title"].is_string() && !py_strip(body["title"].string()).empty());
                if (!words) return text(400, "a summary needs some words");
                std::optional<std::string> title, summary;
                if (body["title"].is_string()) title = body["title"].string();
                if (body["summary"].is_string()) summary = body["summary"].string();
                if (!memory.edit_session(id, title, summary)) return text(404, "no such conversation");
                return reply(ok());
            }
            if (m == "DELETE") {
                if (!memory.forget_session(id)) return text(404, "no such conversation");
                return reply(ok());
            }
        }
        // A memory's fields from the page, checked as Standard's are.
        auto fields = [&](CharacterMemory::Changes& c, std::string& error) {
            if (!body_object(r, body)) return error = "send the memory's text and category", false;
            if (body.find("text")) c.text = body["text"].is_string() ? body["text"].string() : "";
            if (body.find("category") && !body["category"].is_null()) {
                const std::string cat = body["category"].is_string() ? body["category"].string() : "";
                if (std::find(memory::kCategories.begin(), memory::kCategories.end(), cat) == memory::kCategories.end()) {
                    std::string list;
                    for (size_t i = 0; i < memory::kCategories.size(); ++i) list += (i ? ", " : "") + memory::kCategories[i];
                    return error = "the category is one of: " + list, false;
                }
                c.category = cat;
            }
            if (body.find("importance") && !body["importance"].is_null()) {
                if (!body["importance"].is_number()) return error = "importance is 1 to 5", false;
                c.importance = std::max(1, std::min(5, static_cast<int>(body["importance"].number())));
            }
            if (body.find("when")) {
                const std::string day = body["when"].is_string() ? body["when"].string() : "";
                if (!day.empty() && !Date::parse(day) && !(day.size() == 10 && day[4] == '-' && day[7] == '-'))
                    return error = "a date is written 2026-11-21", false;
                c.when = day;
            }
            for (const char* flag : {"pinned", "follow_up"}) {
                if (!body.find(flag)) continue;
                const bool v = body[flag].boolean(false) || (body[flag].is_number() && body[flag].number() != 0);
                (std::string_view(flag) == "pinned" ? c.pinned : c.follow_up) = v;
            }
            if (body.find("status") && !body["status"].is_null()) {
                const std::string st = body["status"].is_string() ? body["status"].string() : "";
                if (st != "active" && st != "retired") return error = "a memory is active or retired", false;
                c.status = st;
            }
            return true;
        };
        if (m == "POST" && p.size() == 4 && p[3] == "items") {
            CharacterMemory::Changes c;
            if (!fields(c, why)) return text(400, why);
            auto entry = memory.add_memory(c.text.value_or(""), c.category.value_or("other"), c.importance.value_or(3),
                                           c.when.value_or(""), c.follow_up.value_or(false), Value::make_string("owner"),
                                           c.pinned.value_or(false), t);
            if (!entry) return text(400, "a memory needs some words");
            return reply(*entry);
        }
        if (p.size() == 5 && p[3] == "items") {
            if (!number(p[4], id)) return text(404, "not found");
            if (m == "PUT") {
                CharacterMemory::Changes c;
                if (!fields(c, why)) return text(400, why);
                if (!memory.edit_memory(id, t, c)) return text(404, "no such memory");
                return reply(ok());
            }
            if (m == "DELETE") {
                if (!memory.forget_memory(id)) return text(404, "no such memory");
                return reply(ok());
            }
        }
        if (p.size() == 5 && p[3] == "diary") {
            if (m == "PUT") {
                body_object(r, body);
                if (!body["text"].is_string() || py_strip(body["text"].string()).empty())
                    return text(400, "a diary entry needs some words (or remove it)");
                if (!memory.set_diary(p[4], body["text"].string())) return text(404, "no diary entry for that day");
                return reply(ok());
            }
            if (m == "DELETE") {
                if (!memory.set_diary(p[4], "")) return text(404, "no diary entry for that day");
                return reply(ok());
            }
        }
        return text(404, "not found");
    }

    // ----- talking from the page
    if (m == "POST" && is({"api", "say"})) {
        body_object(r, body);
        device_.say(body["text"].is_string() ? body["text"].string() : "", why);
        return reply(ok());
    }
    if (m == "POST" && is({"api", "button"})) {
        device_.button();
        Value v = ok();
        v.set("state", Value::make_string(device_.state()));
        v.set("listening", Value::make_bool(device_.state() == "listening"));
        return reply(v);
    }
    if (m == "POST" && is({"api", "interrupt"})) {
        device_.interrupt();
        return reply(ok());
    }
    return text(404, "not found");
}

}  // namespace lite::core
