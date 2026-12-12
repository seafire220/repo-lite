#include "lite/core/web.hpp"

#include "lite/core/persona.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <thread>

#include "lite/core/backup.hpp"
#include "lite/core/crypto.hpp"
#include "lite/core/files.hpp"
#include "lite/core/motions.hpp"
#include "lite/core/speech_text.hpp"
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
    if (ends(".js")) return "text/javascript; charset=utf-8";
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

HttpResponse Web::handle(const HttpRequest& r) {
    HttpResponse out;
    if (!local_address(r.remote)) {
        out = text(403, "this device only answers on its home network");
    } else {
        bool blocked = false;
        if (r.path.rfind("/api/", 0) == 0) {
            const bool reading = r.method == "GET" || r.method == "HEAD";
            auto header = r.headers.find("x-companion");
            if (!reading && (header == r.headers.end() || header->second != "1")) {
                out = text(403, "missing X-Companion header");
                blocked = true;
            } else if (std::none_of(std::begin(kOpenPaths), std::end(kOpenPaths), [&](const char* p) { return r.path == p; }) &&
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
    for (const auto& [name, value] : safety) out.headers.emplace_back(name, value);
    return out;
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
        HttpResponse file;
        if (p[1].find("..") != std::string::npos || !page_ || !page_(p[1], file.body)) return text(404, "not found");
        file.type = type_of(p[1]);
        return file;
    }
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
    // ----- the Animation tab: what the character is doing, and the gesture editor (Standard's routes and words)
    if (m == "GET" && is({"api", "animation"})) return reply(device_.animation());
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
                v.set("cloning_providers", Value::make_array());   // Lite clones no voices yet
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
