#include "lite/core/phone_apps.hpp"

#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "lite/core/day.hpp"
#include "lite/core/threads.hpp"
#include "lite/json.hpp"

namespace lite::core::phone_apps {

using json::Value;

namespace {

// ----- addresses, as Python's ipaddress reads, writes and sorts them (Python 3.13: an IPv4 address written inside
// an IPv6 one is judged, and written, as the IPv4 address)

struct Ip {
    bool v6 = false;
    std::array<uint8_t, 16> b{};   // IPv4 in the first four
};

std::vector<std::string_view> split(std::string_view s, char by) {
    std::vector<std::string_view> out;
    size_t start = 0;
    for (;;) {
        const size_t at = s.find(by, start);
        out.push_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
        if (at == std::string_view::npos) return out;
        start = at + 1;
    }
}

bool parse_v4(std::string_view s, std::array<uint8_t, 4>& out) {
    const auto octets = split(s, '.');
    if (octets.size() != 4) return false;
    for (size_t i = 0; i < 4; ++i) {
        const std::string_view o = octets[i];
        if (o.empty() || o.size() > 3) return false;
        int v = 0;
        for (char c : o) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + (c - '0');
        }
        if (o.size() > 1 && o[0] == '0') return false;   // "Leading zeros are not permitted"
        if (v > 255) return false;
        out[i] = static_cast<uint8_t>(v);
    }
    return true;
}

bool parse_hextet(std::string_view s, uint16_t& out) {
    if (s.empty() || s.size() > 4) return false;
    unsigned v = 0;
    for (char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v * 16 + static_cast<unsigned>(d);
    }
    out = static_cast<uint16_t>(v);
    return true;
}

bool parse_v6(std::string_view s, std::array<uint8_t, 16>& out) {
    std::vector<std::string> parts;
    for (const auto p : split(s, ':')) parts.emplace_back(p);
    if (parts.size() < 3) return false;
    if (parts.back().find('.') != std::string::npos) {
        std::array<uint8_t, 4> v4{};
        if (!parse_v4(parts.back(), v4)) return false;
        parts.pop_back();
        char hi[8], lo[8];
        std::snprintf(hi, sizeof hi, "%x", (v4[0] << 8) | v4[1]);
        std::snprintf(lo, sizeof lo, "%x", (v4[2] << 8) | v4[3]);
        parts.emplace_back(hi);
        parts.emplace_back(lo);
    }
    if (parts.size() > 9) return false;
    std::optional<size_t> skip;
    for (size_t i = 1; i + 1 < parts.size(); ++i)
        if (parts[i].empty()) {
            if (skip) return false;   // at most one "::"
            skip = i;
        }
    size_t hi = 0, lo = 0, skipped = 0;
    if (skip) {
        hi = *skip;
        lo = parts.size() - *skip - 1;
        if (parts.front().empty() && --hi != 0) return false;   // a leading ':' only as "::"
        if (parts.back().empty() && --lo != 0) return false;    // a trailing ':' only as "::"
        if (hi + lo >= 8) return false;
        skipped = 8 - (hi + lo);
    } else {
        if (parts.size() != 8 || parts.front().empty() || parts.back().empty()) return false;
        hi = 8;
    }
    std::array<uint16_t, 8> h{};
    size_t k = 0;
    for (size_t i = 0; i < hi; ++i)
        if (!parse_hextet(parts[i], h[k++])) return false;
    k += skipped;
    for (size_t i = parts.size() - lo; i < parts.size(); ++i)
        if (!parse_hextet(parts[i], h[k++])) return false;
    for (size_t i = 0; i < 8; ++i) {
        out[2 * i] = static_cast<uint8_t>(h[i] >> 8);
        out[2 * i + 1] = static_cast<uint8_t>(h[i] & 0xff);
    }
    return true;
}

bool parse_ip(std::string_view s, Ip& out) {
    std::array<uint8_t, 4> v4{};
    if (parse_v4(s, v4)) {
        out = Ip{};
        std::copy(v4.begin(), v4.end(), out.b.begin());
        return true;
    }
    out = Ip{};
    out.v6 = true;
    return parse_v6(s, out.b);
}

bool mapped(const Ip& ip) {
    if (!ip.v6) return false;
    for (int i = 0; i < 10; ++i)
        if (ip.b[static_cast<size_t>(i)] != 0) return false;
    return ip.b[10] == 0xff && ip.b[11] == 0xff;
}

Ip unmapped(const Ip& ip) {
    Ip v4;
    std::copy(ip.b.begin() + 12, ip.b.end(), v4.b.begin());
    return v4;
}

// Whether `ip` is in the network written as `net` (an address of its own kind) with a prefix of `bits`.
bool in(const Ip& ip, std::initializer_list<int> net, int bits) {
    std::array<uint8_t, 16> n{};
    size_t i = 0;
    if (!ip.v6) {
        for (int x : net) n[i++] = static_cast<uint8_t>(x);
    } else {
        for (int x : net) {   // hextets
            n[i++] = static_cast<uint8_t>(x >> 8);
            n[i++] = static_cast<uint8_t>(x & 0xff);
        }
    }
    for (int bit = 0; bit < bits; ++bit) {
        const int mask = 0x80 >> (bit % 8);
        if ((ip.b[static_cast<size_t>(bit / 8)] & mask) != (n[static_cast<size_t>(bit / 8)] & mask)) return false;
    }
    return true;
}

bool is_private(const Ip& ip) {
    if (mapped(ip)) return is_private(unmapped(ip));
    if (!ip.v6)
        return (in(ip, {0, 0, 0, 0}, 8) || in(ip, {10, 0, 0, 0}, 8) || in(ip, {127, 0, 0, 0}, 8) || in(ip, {169, 254, 0, 0}, 16) ||
                in(ip, {172, 16, 0, 0}, 12) || in(ip, {192, 0, 0, 0}, 24) || in(ip, {192, 0, 0, 170}, 31) ||
                in(ip, {192, 0, 2, 0}, 24) || in(ip, {192, 168, 0, 0}, 16) || in(ip, {198, 18, 0, 0}, 15) ||
                in(ip, {198, 51, 100, 0}, 24) || in(ip, {203, 0, 113, 0}, 24) || in(ip, {240, 0, 0, 0}, 4) ||
                in(ip, {255, 255, 255, 255}, 32)) &&
               !in(ip, {192, 0, 0, 9}, 32) && !in(ip, {192, 0, 0, 10}, 32);
    return (in(ip, {0, 0, 0, 0, 0, 0, 0, 1}, 128) || in(ip, {0, 0, 0, 0, 0, 0, 0, 0}, 128) ||
            in(ip, {0x64, 0xff9b, 1, 0, 0, 0, 0, 0}, 48) || in(ip, {0x100, 0, 0, 0, 0, 0, 0, 0}, 64) ||
            in(ip, {0x2001, 0, 0, 0, 0, 0, 0, 0}, 23) || in(ip, {0x2001, 0xdb8, 0, 0, 0, 0, 0, 0}, 32) ||
            in(ip, {0x2002, 0, 0, 0, 0, 0, 0, 0}, 16) || in(ip, {0x3fff, 0, 0, 0, 0, 0, 0, 0}, 20) ||
            in(ip, {0xfc00, 0, 0, 0, 0, 0, 0, 0}, 7) || in(ip, {0xfe80, 0, 0, 0, 0, 0, 0, 0}, 10)) &&
           !in(ip, {0x2001, 1, 0, 0, 0, 0, 0, 1}, 128) && !in(ip, {0x2001, 1, 0, 0, 0, 0, 0, 2}, 128) &&
           !in(ip, {0x2001, 3, 0, 0, 0, 0, 0, 0}, 32) && !in(ip, {0x2001, 4, 0x112, 0, 0, 0, 0, 0}, 48) &&
           !in(ip, {0x2001, 0x20, 0, 0, 0, 0, 0, 0}, 28) && !in(ip, {0x2001, 0x30, 0, 0, 0, 0, 0, 0}, 28);
}

bool is_link_local(const Ip& ip) {
    if (mapped(ip)) return is_link_local(unmapped(ip));
    return ip.v6 ? in(ip, {0xfe80, 0, 0, 0, 0, 0, 0, 0}, 10) : in(ip, {169, 254, 0, 0}, 16);
}

bool is_loopback(const Ip& ip) {
    if (mapped(ip)) return is_loopback(unmapped(ip));
    return ip.v6 ? in(ip, {0, 0, 0, 0, 0, 0, 0, 1}, 128) : in(ip, {127, 0, 0, 0}, 8);
}

bool is_multicast(const Ip& ip) {
    if (mapped(ip)) return is_multicast(unmapped(ip));
    return ip.v6 ? in(ip, {0xff00, 0, 0, 0, 0, 0, 0, 0}, 8) : in(ip, {224, 0, 0, 0}, 4);
}

std::string ip_text(const Ip& ip) {
    char text[64];
    if (!ip.v6) {
        std::snprintf(text, sizeof text, "%u.%u.%u.%u", ip.b[0], ip.b[1], ip.b[2], ip.b[3]);
        return text;
    }
    if (mapped(ip)) return "::ffff:" + ip_text(unmapped(ip));
    // Python's _compress_hextets: the longest run of two or more zero hextets (the first, if two are as long) as "::".
    std::array<unsigned, 8> h{};
    for (size_t i = 0; i < 8; ++i) h[i] = (static_cast<unsigned>(ip.b[2 * i]) << 8) | ip.b[2 * i + 1];
    int best_start = -1, best_len = 0, start = -1, len = 0;
    for (int i = 0; i < 8; ++i) {
        if (h[static_cast<size_t>(i)] == 0) {
            if (start < 0) start = i;
            if (++len > best_len) {
                best_len = len;
                best_start = start;
            }
        } else {
            start = -1;
            len = 0;
        }
    }
    std::string out;
    for (int i = 0; i < 8; ++i) {
        if (best_len > 1 && i == best_start) {
            out += i == 0 ? "::" : ":";
            i += best_len - 1;
            continue;
        }
        std::snprintf(text, sizeof text, "%x", h[static_cast<size_t>(i)]);
        out += text;
        if (i < 7) out += ":";
    }
    return out;
}

// ----- numbers as Python's float() reads them

bool py_float_text(std::string_view s, double& out) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    if (s.empty()) return false;
    std::string plain;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '_') {   // only between two digits
            if (i == 0 || i + 1 == s.size() || !std::isdigit(static_cast<unsigned char>(s[i - 1])) ||
                !std::isdigit(static_cast<unsigned char>(s[i + 1])))
                return false;
            continue;
        }
        if (c == 'x' || c == 'X' || c == '(' || c == 'p' || c == 'P') return false;   // no hexadecimal, no nan(...)
        plain += c;
    }
    char* end = nullptr;
    out = std::strtod(plain.c_str(), &end);
    return end && *end == '\0' && end != plain.c_str();
}

// float(value) of a JSON value: a number, true or false, or a string of a number; false where Python would raise.
bool py_float(const Value* v, double& out) {
    if (!v) return false;
    if (v->is_number()) return out = v->number(), true;
    if (v->is_bool()) return out = v->boolean() ? 1.0 : 0.0, true;
    if (v->is_string()) return py_float_text(v->string(), out);
    return false;
}

// Python's str() of a JSON value, for a blendshape's name.
std::string py_str(const Value& v) {
    if (v.is_string()) return v.string();
    if (v.is_bool()) return v.boolean() ? "True" : "False";
    if (v.is_null()) return "None";
    if (v.is_number()) {
        const double x = v.number();
        char text[64];
        if (std::isfinite(x) && x == std::floor(x) && std::abs(x) < 1e16) std::snprintf(text, sizeof text, "%.0f", x);
        else std::snprintf(text, sizeof text, "%.17g", x);
        return text;
    }
    return json::dump(v);
}

// Degrees, between -180 and 180 (an app may send 350 for -10): Python's (value + 180.0) % 360.0 - 180.0.
bool angle(double value, double& out) {
    if (!std::isfinite(value)) return false;
    double m = std::fmod(value + 180.0, 360.0);
    if (m != 0 && m < 0) m += 360.0;
    if (m == 0) m = 0.0;   // Python's result takes the divisor's sign
    out = m - 180.0;
    return true;
}

bool score(double value, double scale, double& out) {
    value /= scale;
    if (!std::isfinite(value)) return false;
    out = std::max(0.0, std::min(1.0, value));
    return true;
}

bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xe ? 3 : (c >> 3) == 0x1e ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        uint32_t cp = n == 1 ? c : n == 2 ? (c & 0x1f) : n == 3 ? (c & 0x0f) : (c & 0x07);
        for (size_t k = 1; k < n; ++k) {
            const auto d = static_cast<unsigned char>(s[i + k]);
            if ((d >> 6) != 0x2) return false;
            cp = (cp << 6) | (d & 0x3f);
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10ffff)) ||
            (cp >= 0xd800 && cp <= 0xdfff))
            return false;
        i += n;
    }
    return true;
}

double seconds_now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

std::string app_label(std::string_view app) {
    return app == "vts" ? "VTube Studio or MeowFace" : app == "ifm" ? "iFacialMocap" : "";
}

bool phone_address(std::string_view text, std::string& out, std::string& why) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    Ip ip;
    if (!parse_ip(text.substr(0, text.find('%')), ip))
        return why = "type the phone's address as the app shows it, such as 192.168.1.40", false;
    if (!(is_private(ip) || is_link_local(ip) || is_loopback(ip)) || is_multicast(ip))
        return why = "that is not an address on your home network: the app shows the right one", false;
    out = ip_text(ip);
    return true;
}

std::optional<Frame> parse_vts(std::string_view data) {
    data = data.substr(0, kMaxPacket);
    if (!valid_utf8(data)) return std::nullopt;
    Value message;
    if (!json::parse(data, message) || !message.is_object()) return std::nullopt;
    Frame frame;
    if (!day::truthy(message.find("FaceFound"), false)) return frame;
    // Python's `message.get(...) or {}`: a value that is not there or is "empty" counts as none; one of the wrong
    // kind makes the packet unreadable, as Python's errors do.
    const Value* rotation = message.find("Rotation");
    if (rotation && day::truthy(rotation, false) && !rotation->is_object()) return std::nullopt;
    const Value* shapes = message.find("BlendShapes");
    if (shapes && day::truthy(shapes, false)) {
        if (!shapes->is_array()) return std::nullopt;   // (a string or an object is read as names, which fail)
        for (const Value& item : shapes->items()) {
            if (!item.is_object()) return std::nullopt;
            const Value* k = item.find("k");
            const std::string name = k ? py_str(*k) : "";
            if (name.empty()) continue;
            const Value* v = item.find("v");
            const Value zero = Value::make_number(0);
            double value = 0, s = 0;
            if (!py_float(v ? v : &zero, value) || !score(value, 1.0, s)) return std::nullopt;
            std::string key = name;
            if (key[0] >= 'A' && key[0] <= 'Z') key[0] = static_cast<char>(key[0] - 'A' + 'a');
            frame.blend[key] = s;
        }
    }
    double angles[3] = {0, 0, 0};
    const char* axes[3] = {"x", "y", "z"};
    for (int i = 0; i < 3; ++i) {
        const Value* a = rotation && rotation->is_object() ? rotation->find(axes[i]) : nullptr;
        double raw = 0;
        if (a && !py_float(a, raw)) return std::nullopt;
        if (!angle(raw, angles[i])) return std::nullopt;
    }
    frame.face = true;
    frame.pitch = angles[0];
    frame.yaw = angles[1];
    frame.roll = angles[2];
    return frame;
}

std::optional<Frame> parse_ifm(std::string_view data) {
    data = data.substr(0, kMaxPacket);
    for (char c : data)
        if (static_cast<unsigned char>(c) >= 0x80) return std::nullopt;   // not ASCII
    Frame frame;
    std::optional<std::vector<double>> head;
    for (std::string_view item : split(data, '|')) {
        // Python's str.strip(): ASCII's spaces and its separators (\x1c to \x1f) too.
        const auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) || (c >= 0x1c && c <= 0x1f); };
        while (!item.empty() && space(item.front())) item.remove_prefix(1);
        while (!item.empty() && space(item.back())) item.remove_suffix(1);
        if (item.empty()) continue;
        if (const size_t hash = item.find('#'); hash != std::string_view::npos) {
            std::string_view name = item.substr(0, hash);
            while (!name.empty() && name.front() == '=') name.remove_prefix(1);
            if (name == "head") {
                std::vector<double> numbers;
                const auto fields = split(item.substr(hash + 1), ',');
                for (size_t i = 0; i < fields.size() && i < 3; ++i) {
                    double x = 0;
                    if (!py_float_text(fields[i], x)) return std::nullopt;
                    numbers.push_back(x);
                }
                head = std::move(numbers);
            }
            continue;
        }
        const size_t cut = item.rfind(item.find('&') != std::string_view::npos ? '&' : '-');
        const std::string_view raw_name = cut == std::string_view::npos ? std::string_view{} : item.substr(0, cut);
        const std::string_view value = cut == std::string_view::npos ? item : item.substr(cut + 1);
        std::string name;
        for (char c : raw_name)
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') name += c;
        if (name.empty()) continue;
        if (name.size() >= 2 && name[name.size() - 2] == '_' && (name.back() == 'L' || name.back() == 'R')) {
            const bool left = name.back() == 'L';
            name.resize(name.size() - 2);
            name += left ? "Left" : "Right";
        }
        double v = 0, s = 0;
        if (!py_float_text(value, v) || !score(v, 100.0, s)) continue;
        frame.blend[name] = s;
    }
    if (!head || head->size() < 3) return std::nullopt;
    if (!angle((*head)[0], frame.pitch) || !angle((*head)[1], frame.yaw) || !angle((*head)[2], frame.roll)) return std::nullopt;
    frame.face = !frame.blend.empty();
    return frame;
}

mocap::Controls app_controls(const std::optional<Frame>& frame) {
    if (!frame || !frame->face) return {};
    mocap::Controls controls = frame->blend.empty() ? mocap::Controls{} : mocap::face_controls(frame->blend);
    // ARKit: a positive yaw turns the face to the person's own left, a positive pitch looks down, a positive roll
    // tilts it to their right shoulder. The controls are as a video shows it (mocap.*).
    controls["head_yaw"] = std::max(-1.2, std::min(1.2, frame->yaw / 30.0));
    controls["head_pitch"] = std::max(-1.2, std::min(1.2, -frame->pitch / 30.0));
    controls["head_roll"] = std::max(-1.2, std::min(1.2, -frame->roll / 20.0));
    return controls;
}

// ----- the link

std::unique_ptr<AppLink> AppLink::start(const std::string& app, std::string_view address,
                                        std::function<void(const mocap::Controls&)> on_frame, std::string& why,
                                        int local_port, int phone_port) {
    if (app_label(app).empty()) return why = "the app is VTube Studio (or MeowFace) or iFacialMocap", nullptr;
    std::unique_ptr<AppLink> link(new AppLink());
    if (!phone_address(address, link->address_, why)) return nullptr;
    link->app_ = app;
    link->on_frame_ = std::move(on_frame);
    link->phone_port_ = phone_port >= 0 ? phone_port : app == "ifm" ? kIfmPort : kVtsPort;
    link->v6_ = link->address_.find(':') != std::string::npos;
    const int port = local_port >= 0 ? local_port : app == "ifm" ? kIfmPort : 0;
    link->fd_ = ::socket(link->v6_ ? AF_INET6 : AF_INET, SOCK_DGRAM, 0);
    const auto failed = [&](const char* what) {
        why = std::string("the device could not listen for the app (") + what + ")";
        if (link->fd_ >= 0) ::close(link->fd_);
        link->fd_ = -1;
        return nullptr;
    };
    if (link->fd_ < 0) return failed(std::strerror(errno));
    int yes = 1;
    ::setsockopt(link->fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    timeval wait{0, 100 * 1000};   // a tenth of a second, so asking again and stopping are never late
    ::setsockopt(link->fd_, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    if (link->v6_) {
        sockaddr_in6 at{};   // (all zeros: any address)
        at.sin6_family = AF_INET6;
        at.sin6_port = htons(static_cast<uint16_t>(port));
        if (::bind(link->fd_, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) return failed(std::strerror(errno));
        socklen_t size = sizeof at;
        ::getsockname(link->fd_, reinterpret_cast<sockaddr*>(&at), &size);
        link->port_ = ntohs(at.sin6_port);
    } else {
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(static_cast<uint16_t>(port));
        at.sin_addr.s_addr = htonl(INADDR_ANY);
        if (::bind(link->fd_, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0) return failed(std::strerror(errno));
        socklen_t size = sizeof at;
        ::getsockname(link->fd_, reinterpret_cast<sockaddr*>(&at), &size);
        link->port_ = ntohs(at.sin_port);
    }
    AppLink* self = link.get();
    link->thread_ = start_thread("phone app", kSmallStack + 8 * 1024, [self] { self->run(); });
    return link;
}

AppLink::~AppLink() {
    quit_ = true;
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
}

std::string AppLink::error() {
    std::lock_guard lock(error_mutex_);
    return error_;
}

void AppLink::send_to_phone(std::string_view data) {
    ssize_t sent = -1;
    Ip ip;
    if (parse_ip(address_, ip) && ip.v6) {
        sockaddr_in6 to{};
        to.sin6_family = AF_INET6;
        to.sin6_port = htons(static_cast<uint16_t>(phone_port_));
        std::memcpy(&to.sin6_addr, ip.b.data(), 16);
        sent = ::sendto(fd_, data.data(), data.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
    } else if (!ip.v6) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(static_cast<uint16_t>(phone_port_));
        std::memcpy(&to.sin_addr, ip.b.data(), 4);   // already in the network's order
        sent = ::sendto(fd_, data.data(), data.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
    }
    if (sent < 0) {
        std::lock_guard lock(error_mutex_);
        error_ = std::strerror(errno);
    }
}

void AppLink::run() {
    // Keep asking the phone for its tracking (the apps stop sending when nobody asks), and take what it sends.
    double next_ask = 0;
    std::vector<char> packet(kMaxPacket + 1);
    while (!quit_) {
        const double now = seconds_now();
        if (now >= next_ask) {
            if (app_ == "vts") {
                send_to_phone(std::string("{\"messageType\": \"iOSTrackingDataRequest\", \"time\": 2.0, \"sentBy\": \"") + kAppName +
                              "\", \"ports\": [" + std::to_string(port_) + "]}");
                next_ask = now + kAskEvery;
            } else {
                send_to_phone(kIfmHello);
                next_ask = now + kHelloEvery;
            }
        }
        sockaddr_storage from{};
        socklen_t size = sizeof from;
        const ssize_t n = ::recvfrom(fd_, packet.data(), packet.size(), 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (n <= 0) continue;   // a tenth of a second with nothing, or an error: ask again when it is time
        // Only the phone the owner named (its address written as the owner's is).
        Ip sender;
        if (from.ss_family == AF_INET) {
            std::memcpy(sender.b.data(), &reinterpret_cast<sockaddr_in*>(&from)->sin_addr, 4);
        } else if (from.ss_family == AF_INET6) {
            sender.v6 = true;
            std::memcpy(sender.b.data(), &reinterpret_cast<sockaddr_in6*>(&from)->sin6_addr, 16);
        } else {
            continue;
        }
        if (ip_text(sender) != address_) continue;
        const std::string_view data(packet.data(), static_cast<size_t>(n));
        const std::optional<Frame> frame = app_ == "vts" ? parse_vts(data) : parse_ifm(data);
        if (!frame) continue;
        ++frames_;
        if (on_frame_) on_frame_(app_controls(frame));
    }
}

}  // namespace lite::core::phone_apps
