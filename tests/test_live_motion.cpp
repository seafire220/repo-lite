// Copying a person live ("Copy me": core/src/lite/core/live_motion.*, phone_apps.*: the main project's
// live_motion.py and phone_apps.py, ported), against Standard's own results (tools/record_standard/record_live.py,
// fixtures/live.json): the phone's address checked and written as Python writes it; VTube Studio's and iFacialMocap's
// packets read, good, odd and broken, and made into the stage's controls; controls mirrored and flipped; uneven frames
// made steady; and whole sessions of copying replayed step by step with a stand-in clock and stage: what the stage is
// sent, whether the settings page is told, what each step answers, and the status after it.
#include <algorithm>
#include <cfloat>
#include <cmath>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/live_motion.hpp"
#include "lite/core/phone_apps.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

const Value& recording() {
    static Value v = [] {
        std::string text;
        host::read_text(check::fixture("live.json"), text);
        Value out;
        json::parse(text, out);
        return out;
    }();
    return v;
}

mocap::Controls controls_of(const Value& v) {
    mocap::Controls out;
    for (const auto& [name, value] : const_cast<Value&>(v).members()) out[name] = value.number();
    return out;
}

bool same_controls(const mocap::Controls& got, const Value& want, double tolerance = 1e-12) {
    if (got.size() != want.size()) return false;
    for (const auto& [name, value] : const_cast<Value&>(want).members()) {
        const auto it = got.find(name);
        if (it == got.end() || std::abs(it->second - value.number()) > tolerance) return false;
    }
    return true;
}

// The same JSON, numbers within `tolerance`; objects compared by member, in any order.
bool alike(const Value& a, const Value& b, double tolerance = 0) {
    if (a.is_number() && b.is_number()) return std::abs(a.number() - b.number()) <= tolerance;
    if (a.kind() != b.kind()) return false;
    if (a.is_string()) return a.string() == b.string();
    if (a.is_bool()) return a.boolean() == b.boolean();
    if (a.is_array()) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (!alike(a[i], b[i], tolerance)) return false;
        return true;
    }
    if (a.is_object()) {
        if (a.size() != b.size()) return false;
        for (const auto& [k, v] : const_cast<Value&>(b).members())
            if (!a.find(k) || !alike(a[k], v, tolerance)) return false;
    }
    return true;
}

// The packet's bytes, kept in the recording as Latin-1 text.
std::string bytes_of(const Value& text) {
    std::string out;
    for (char32_t c : to_u32(text.string())) out += static_cast<char>(static_cast<unsigned char>(c));
    return out;
}

// As Standard writes a frame: VTube Studio's with no face found is only {"face": false}; iFacialMocap's is whole.
Value frame_json(const std::optional<phone_apps::Frame>& f, const std::string& app) {
    if (!f) return Value();
    Value v = Value::make_object();
    v.set("face", Value::make_bool(f->face));
    if (!f->face && app == "vts") return v;
    Value blend = Value::make_object();
    for (const auto& [name, value] : f->blend) blend.set(name, Value::make_number(value));
    v.set("blend", std::move(blend));
    v.set("pitch", Value::make_number(f->pitch));
    v.set("yaw", Value::make_number(f->yaw));
    v.set("roll", Value::make_number(f->roll));
    return v;
}

// Where floating point keeps extra precision (32-bit x86's x87), a recording's keys can be thinned a little
// differently near the tolerance (test_mocap.cpp): there, the same movement within twice it, and the rounding.
constexpr bool kExtraPrecision = FLT_EVAL_METHOD != 0;

double value_at(const Value& keys, double t) {
    if (t <= keys[0][0].number()) return keys[0][1].number();
    for (size_t i = 1; i < keys.size(); ++i)
        if (t <= keys[i][0].number()) {
            const double t0 = keys[i - 1][0].number(), t1 = keys[i][0].number(), v0 = keys[i - 1][1].number(), v1 = keys[i][1].number();
            return t1 > t0 ? v0 + (v1 - v0) * (t - t0) / (t1 - t0) : v1;
        }
    return keys[keys.size() - 1][1].number();
}

bool same_movement(const Value& got, const Value& want) {
    if (!got.is_object() || got.size() != want.size()) return false;
    for (const auto& [name, keys] : const_cast<Value&>(want).members()) {
        if (!got.find(name)) return false;
        const Value& mine = got[name];
        const double end = std::max(mine[mine.size() - 1][0].number(), keys[keys.size() - 1][0].number());
        for (double t = 0; t <= end + 1e-9; t += 1.0 / 120)
            if (std::abs(value_at(mine, t) - value_at(keys, t)) > 2 * 0.025 + 1e-3) return false;
    }
    return true;
}

}  // namespace

TEST(live_the_phones_address_checked_as_standards_is) {
    const Value& r = recording();
    CHECK(r["rate"].number() == live::kRate && r["calibrate"].number() == live::kCalibrate &&
          r["record_fps"].number() == live::kRecordFps && r["lost"].number() == live::kLost);
    CHECK(r["vts_port"].number() == phone_apps::kVtsPort && r["ifm_port"].number() == phone_apps::kIfmPort &&
          r["ifm_hello"].string() == phone_apps::kIfmHello);
    CHECK(r["apps"]["vts"].string() == phone_apps::app_label("vts") && r["apps"]["ifm"].string() == phone_apps::app_label("ifm") &&
          phone_apps::app_label("zoom").empty());
    int alike_count = 0;
    for (const Value& a : r["addresses"].items()) {
        std::string out, why;
        const bool ok = phone_apps::phone_address(a["text"].string(), out, why);
        const bool good = a.find("address") ? ok && out == a["address"].string() : !ok && why == a["why"].string();
        alike_count += good;
        if (!good) std::printf("  \"%s\": %s / Standard: %s\n", a["text"].string().c_str(), ok ? out.c_str() : why.c_str(),
                               json::dump(a).c_str());
    }
    CHECK(static_cast<size_t>(alike_count) == r["addresses"].size());
    std::printf("  %d addresses checked as Standard's\n", alike_count);
}

TEST(live_app_packets_read_as_standards_are) {
    const Value& r = recording();
    int alike_count = 0;
    for (const Value& p : r["packets"].items()) {
        const std::string data = bytes_of(p["data"]);
        const auto frame = p["app"].string() == "vts" ? phone_apps::parse_vts(data) : phone_apps::parse_ifm(data);
        const bool good = alike(frame_json(frame, p["app"].string()), p["frame"], 1e-12) &&
                          same_controls(phone_apps::app_controls(frame), p["controls"]);
        alike_count += good;
        if (!good)
            std::printf("  %s %s: %s / Standard: %s\n", p["app"].string().c_str(), json::dump(p["data"]).substr(0, 70).c_str(),
                        json::dump(frame_json(frame, p["app"].string())).c_str(), json::dump(p["frame"]).c_str());
    }
    CHECK(static_cast<size_t>(alike_count) == r["packets"].size());
    // Mirrored, flipped, and uneven frames made steady.
    const mocap::Controls sample = {{"head_yaw", 0.5}, {"head_roll", -0.25}, {"head_pitch", 0.125}, {"gaze_x", 0.3},
                                    {"gaze_y", -0.2},  {"arm_left", 0.4},    {"arm_left_b", 0.1},   {"arm_right", 0.7},
                                    {"body_yaw", 0.2}, {"body_roll", -0.1},  {"smile", 0.6},        {"mouth_open", 0.3}};
    CHECK(same_controls(live::mirrored(sample), r["mirrored"]) && same_controls(live::flipped(sample), r["flipped"]));
    std::vector<std::pair<double, mocap::Controls>> uneven;
    for (const Value& f : r["resampled"]["frames"].items()) uneven.emplace_back(f[0].number(), controls_of(f[1]));
    const auto steady = live::resample(uneven, r["resampled"]["fps"].number());
    REQUIRE(steady.size() == r["resampled"]["steady"].size());
    for (size_t i = 0; i < steady.size(); ++i) CHECK(same_controls(steady[i], r["resampled"]["steady"][i]));
    std::printf("  %d packets read as Standard's\n", alike_count);
}

TEST(live_sessions_copied_as_standards_are) {
    const Value& r = recording();
    double now = 100.0;
    bool speaking = false;
    int changed = 0;
    std::vector<std::string> sent;
    live::LiveMotion motion([&](const std::string& line) { sent.push_back(line); }, [&] { return now; }, [&] { return speaking; },
                            [&] { ++changed; });
    int steps = 0, alike_steps = 0;
    for (const Value& s : r["session"].items()) {
        const std::string op = s["op"].string();
        const Value& args = s["args"];
        if (args.find("t")) now = args["t"].number();
        sent.clear();
        changed = 0;
        Value result;
        if (op == "begin") {
            std::optional<bool> mirror;
            if (args.find("mirror") && args["mirror"].is_bool()) mirror = args["mirror"].boolean();
            motion.begin(args["kind"].string(), args.find("label") ? args["label"].string() : "", mirror,
                         args.find("flip") && args["flip"].boolean(false));
        } else if (op == "end") {
            motion.end(args.find("kind") ? args["kind"].string() : "");
        } else if (op == "frame") {
            result = Value::make_bool(motion.frame(controls_of(args["controls"]), args["kind"].string()));
        } else if (op == "recentre") {
            motion.recentre();
        } else if (op == "mirror") {
            motion.set_mirror(args["on"].boolean());
        } else if (op == "flip") {
            motion.set_flip(args["on"].boolean());
        } else if (op == "speaking") {
            speaking = args["on"].boolean();
        } else if (op == "start_recording") {
            std::string why;
            if (motion.start_recording(why)) result = Value::make_bool(true);
            else (result = Value::make_object()).set("error", Value::make_string(why));
        } else if (op == "stop_recording") {
            mocap::Tracks tracks;
            std::string why;
            if (motion.stop_recording(tracks, why)) result = mocap::tracks_json(tracks);
            else (result = Value::make_object()).set("error", Value::make_string(why));
        }
        // What the stage was sent (values a thousandth apart at most: each is rounded to thousandths).
        bool lines = sent.size() == s["sent"].size();
        for (size_t i = 0; lines && i < sent.size(); ++i) {
            Value line;
            lines = json::parse(sent[i], line) && alike(line, s["sent"][i], 1.01e-3);
        }
        bool answer = alike(result, s["result"], 1.01e-3);
        if (!answer && kExtraPrecision && op == "stop_recording" && result.is_object() && !result.find("error"))
            answer = same_movement(result, s["result"]);
        // The settings page told when Standard tells it (Standard may tell it twice in one step: once here).
        const bool told = (changed > 0) == (s["changed"].number() > 0);
        const bool status = alike(motion.status(), s["status"]);
        const bool good = lines && answer && told && status;
        ++steps;
        alike_steps += good;
        if (!good)
            std::printf("  step %d %s: lines %d answer %d told %d status %d\n    %s\n    Standard: %s\n", steps, op.c_str(), lines,
                        answer, told, status, json::dump(motion.status()).c_str(), json::dump(s["status"]).c_str());
    }
    CHECK(alike_steps == steps && steps > 500);
    std::printf("  %d of %d steps of copying as Standard's\n", alike_steps, steps);
}

// ----- the computer's WebSocket (host/websocket.*: lite-host serve's, for the live camera; the board's web server
// does its own), against RFC 6455's example and the encodings it uses.

#include "websocket.hpp"

TEST(live_the_computers_websocket_answers_as_rfc_6455_says) {
    CHECK(host::websocket_accept("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");   // RFC 6455, 1.3
    CHECK(host::base64("") == "" && host::base64("f") == "Zg==" && host::base64("fo") == "Zm8=" && host::base64("foo") == "Zm9v" &&
          host::base64("foobar") == "Zm9vYmFy");   // RFC 4648, 10
    const auto digest = host::sha1("abc");        // FIPS 180's example
    char hex[41];
    for (size_t i = 0; i < 20; ++i) std::snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    CHECK(std::string(hex) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(host::websocket_text("hi") == std::string("\x81\x02hi", 4));
    const std::string longer(300, 'x');
    CHECK(host::websocket_text(longer).substr(0, 4) == std::string("\x81\x7e\x01\x2c", 4) && host::websocket_text(longer).size() == 304);
}
