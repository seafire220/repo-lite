// Gestures changed or added on the device (the stage's side: stage/src/lite/director/motion.*, stage.*; the core's:
// core/src/lite/core/motions.*). Standard's own test of its motion.rs, ported: a gesture added, played and taken away,
// one changed and put back, mistakes refused as the library refuses them, and the library as written (its tracks,
// needs and flags, whether the character can make each clip and with which stand-in, written as read). The stage
// says what changed and, asked, the whole library, as Standard's stage does; and once a second, what the character
// is doing (its heartbeat).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "check.hpp"
#include "image.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/motion.hpp"
#include "lite/json.hpp"
#include "lite/stage.hpp"

using namespace lite;

namespace {

Library builtin() {
    std::string text, error;
    host::read_text(check::shared("stage/motions/library.json"), text);
    Library lib;
    Library::parse(text, lib, error);
    return lib;
}

json::Value js(const char* text) {
    json::Value v;
    json::parse(text, v);
    return v;
}

// Poses over `seconds` of 60 frames a second.
std::vector<Controls> run(Motion& m, float seconds, State state) {
    std::vector<Controls> out;
    for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
        Controls c;
        m.apply(1.0f / 60.0f, c, state, false);
        out.push_back(c);
    }
    return out;
}

bool has(const std::vector<std::string>& list, const std::string& name) {
    return std::find(list.begin(), list.end(), name) != list.end();
}

}  // namespace

TEST(gestures_can_be_changed_added_and_put_back_on_the_device) {
    Motion m(builtin(), [](const char* k) { return std::string_view(k).starts_with("head"); }, 1);
    m.set_random(false);
    std::string name, error;
    Start start;
    // A new gesture.
    REQUIRE(m.define(js(R"({"name": "wiggle", "needs": ["head_roll"],
                            "tracks": {"head_roll": [[0, 0], [0.2, 0.4], [0.4, -0.4], [0.6, 0]]}})"), name, error));
    CHECK(name == "wiggle" && has(m.gestures(), "wiggle"));
    REQUIRE(m.play("wiggle", 1.0f, start, error));
    CHECK(start.now());
    auto poses = run(m, 0.7f, State::Speaking);
    CHECK(std::any_of(poses.begin(), poses.end(), [](const Controls& p) { return p.head_roll > 0.3f; }) &&
          std::any_of(poses.begin(), poses.end(), [](const Controls& p) { return p.head_roll < -0.3f; }));
    // A changed nod, then back as built.
    REQUIRE(m.define(js(R"({"name": "nod", "needs": ["head_pitch"], "tracks": {"head_pitch": [[0, 0], [0.3, -0.9], [0.6, 0]]}})"),
                     name, error));
    CHECK(m.describe()["nod"]["origin"].string() == "changed");
    REQUIRE(m.play("nod", 1.0f, start, error));
    float deepest = 0;
    for (const Controls& p : run(m, 0.7f, State::Speaking)) deepest = std::min(deepest, p.head_pitch);
    CHECK(deepest < -0.8f);
    REQUIRE(m.undefine("nod", error));
    CHECK(m.describe()["nod"]["origin"].string() == "built in");
    // The added one goes.
    REQUIRE(m.undefine("wiggle", error));
    CHECK(!has(m.gestures(), "wiggle") && !m.play("wiggle", 1.0f, start, error));
    CHECK(!m.describe().find("wiggle"));
    // Mistakes are refused, as in the library.
    for (const char* bad : {R"({"name": "Bad Name", "needs": [], "tracks": {"head_roll": [[0, 0], [1, 0]]}})",
                            R"({"name": "jump", "needs": [], "tracks": {"head_roll": [[0, 0], [1, 0.5]]}})",
                            R"({"name": "jump", "needs": ["tail"], "tracks": {"head_roll": [[0, 0], [1, 0]]}})",
                            R"({"name": "jump", "needs": [], "instead": "fly", "tracks": {"head_roll": [[0, 0], [1, 0]]}})"})
        CHECK(!m.define(js(bad), name, error));
    // The library as written: tracks, needs and flags, and whether the character can make each clip.
    const json::Value all = m.describe();
    CHECK(all["wave"]["kind"].string() == "gesture");
    CHECK(all["wave"]["can"].boolean(false));   // with its stand-in
    CHECK(all["wave"]["as"].string() == "greet");
    CHECK(all["yawn"]["kind"].string() == "idle");
    CHECK(all["glance"]["holds"].size() == 2 && all["glance"]["holds"][0].string() == "head" &&
          all["glance"]["holds"][1].string() == "eyes");   // in the channels' order
    Clip reparsed;
    REQUIRE(parse_clip("nod", all["nod"], Kind::Gesture, reparsed, error));
    CHECK(json::dump(clip_json(reparsed)["tracks"]) == json::dump(all["nod"]["tracks"]));   // written as read
    // In name order, as Standard's JSON keeps them; no clip of the stage's own (a name starting with _).
    std::vector<std::string> names;
    for (const auto& [n, v] : all.members()) names.push_back(n);
    CHECK(std::is_sorted(names.begin(), names.end()) && std::none_of(names.begin(), names.end(), [](const std::string& n) {
              return n.starts_with('_');
          }));
}

TEST(gestures_the_stage_says_what_changed_and_what_the_character_is_doing) {
    std::vector<uint8_t> bytes;
    std::string error;
    REQUIRE(host::read_file(check::fixture("fixture.lpup"), bytes));
    auto puppet = Puppet::load(bytes, error);
    REQUIRE(puppet);
    Stage stage(*puppet, builtin());
    std::vector<json::Value> events;
    stage.on_event = [&](const std::string& line) {
        json::Value v;
        json::parse(line, v);
        events.push_back(v);
    };
    const auto send = [&](const char* line) {
        std::optional<float> at;
        std::vector<Command> out;
        std::string why;
        REQUIRE(parse_command_line(line, at, out, why));
        for (const auto& c : out) stage.handle(c);
    };
    // A gesture defined: what the character can do now, without the whole library.
    send(R"({"define": {"name": "little_dance", "kind": "gesture", "needs": ["head_roll"],
                        "tracks": {"head_roll": [[0, 0], [0.5, 0.6], [1, 0]]}}})");
    REQUIRE(!events.empty());
    json::Value e = events.back();
    CHECK(e["event"].string() == "library" && has([&] {
              std::vector<std::string> g;
              for (const auto& x : e["gestures"].items()) g.push_back(x.string());
              return g;
          }(), "little_dance"));
    CHECK(!e.find("clips"));
    // Asked: the whole library, with the controls.
    send(R"({"describe": true})");
    e = events.back();
    CHECK(e["event"].string() == "library" && e["clips"]["little_dance"]["origin"].string() == "added");
    CHECK(e["clips"]["nod"]["origin"].string() == "built in" && e["controls"].size() == 21);
    // Taken away again.
    send(R"({"undefine": "little_dance"})");
    CHECK(events.back()["event"].string() == "library");
    send(R"({"describe": true})");
    CHECK(!events.back()["clips"].find("little_dance"));
    // Once a second of frames, its heartbeat: state, mood, drives, budget, frames a second.
    events.clear();
    for (int i = 0; i < 90; ++i) stage.tick(1.0f / 30.0f);
    int beats = 0;
    for (const auto& x : events) {
        if (x["event"].string() != "heartbeat") continue;
        ++beats;
        CHECK(std::abs(x["fps"].number() - 30.0) < 0.2 && x["state"].string() == "idle" && !x["mood"].string().empty());
        CHECK(x["drives"]["hour"].is_number() && x["drives"]["dozing"].is_bool() && x["budget"]["own"].is_number());
        CHECK(x["channels"].is_object() && x["playing"].is_array() && x["screen"].string() == "on");
        CHECK(x["update_ms"].number() >= 0 && x["draw_ms"].number() == 0);
    }
    CHECK(beats == 3);   // 3 seconds of frames: one at the end of each
}

// ----- the core's side: Standard's checks and store, against its recording

#include "lite/core/motions.hpp"

namespace {

const json::Value& motions_recording() {
    static json::Value v = [] {
        std::string text;
        host::read_text(check::fixture("motions.json"), text);
        json::Value out;
        json::parse(text, out);
        return out;
    }();
    return v;
}

// The same JSON: numbers equal, objects with the same members in the same order (Standard keeps them in order).
bool same(const json::Value& a, const json::Value& b) {
    if (a.is_number() && b.is_number()) return a.number() == b.number();
    if (a.kind() != b.kind()) return false;
    if (a.is_string()) return a.string() == b.string();
    if (a.is_bool()) return a.boolean() == b.boolean();
    if (a.is_array() || a.is_object()) {
        if (a.size() != b.size()) return false;
        if (a.is_array()) {
            for (size_t i = 0; i < a.size(); ++i)
                if (!same(a[i], b[i])) return false;
            return true;
        }
        auto ma = const_cast<json::Value&>(a).members();
        auto mb = const_cast<json::Value&>(b).members();
        for (size_t i = 0; i < ma.size(); ++i)
            if (ma[i].first != mb[i].first || !same(ma[i].second, mb[i].second)) return false;
    }
    return true;
}

}  // namespace

TEST(gestures_checked_and_kept_as_standards_are) {
    const json::Value& r = motions_recording();
    REQUIRE(r.is_object());
    // The stage's controls and channels, in Standard's order.
    for (size_t i = 0; i < core::motions::kControls.size(); ++i) CHECK(r["controls"][i].string() == core::motions::kControls[i]);
    for (size_t i = 0; i < core::motions::kChannels.size(); ++i) CHECK(r["channels"][i].string() == core::motions::kChannels[i]);
    for (int k = 0; k < kKeys; ++k) CHECK(std::string(kKeyNames[k]) == core::motions::kControls[static_cast<size_t>(k)]);
    CHECK(r["try"].string() == core::motions::kTry && r["max_seconds"].number() == core::motions::kMaxSeconds);
    // Every entry kept as Standard keeps it, or refused in its words.
    int alike = 0;
    for (const json::Value& c : r["cases"].items()) {
        json::Value kept;
        std::string why;
        const bool ok = core::motions::clean(c["name"], c["entry"], kept, why);
        bool good;
        if (c.find("kept")) good = ok && same(kept, c["kept"]);
        else good = !ok && why == c["refused"].string();
        alike += good;
        if (!good)
            std::printf("  %s %s: %s / Standard: %s\n", json::dump(c["name"]).c_str(), json::dump(c["entry"]).substr(0, 80).c_str(),
                        ok ? json::dump(kept).c_str() : why.c_str(),
                        c.find("kept") ? json::dump(c["kept"]).c_str() : c["refused"].string().c_str());
    }
    CHECK(static_cast<size_t>(alike) == r["cases"].size());
    // The store: kept, replaced, taken away; the words the language model is told.
    const std::string folder = check::scratch("lite-motions");
    std::filesystem::remove_all(folder);
    core::motions::CustomMotions store(folder + "/config/custom-motions.json");
    int steps = 0;
    for (const json::Value& s : r["store"].items()) {
        const std::string name = s["name"].string();
        bool good;
        if (s["op"].string() == "set") {
            json::Value kept;
            std::string why;
            good = store.set(name, s["entry"], kept, why) && same(kept, s["result"]);
        } else {
            good = store.remove(name) == s["result"].boolean();
        }
        good = good && same(store.all(), s["all"]);
        json::Value words = json::Value::make_object();
        for (const auto& [n, w] : store.words()) words.set(n, json::Value::make_string(w));
        // Standard's are in the order kept; Lite's in name order: compare by name.
        bool words_alike = words.size() == s["words"].size();
        for (const auto& [n, w] : const_cast<json::Value&>(s["words"]).members()) words_alike = words_alike && words[n].string() == w.string();
        steps += good && words_alike;
    }
    CHECK(static_cast<size_t>(steps) == r["store"].size());
    std::filesystem::remove_all(folder);
    std::printf("  %d entries kept or refused as Standard's, %d steps of the store alike\n", alike, steps);
}

// ----- on the device: the editor's routes with the stage running on its own thread, as on the board

#include <atomic>
#include <thread>

#include "fakes.hpp"
#include "lite/core/device.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/web.hpp"

namespace {

// A device with its page, and a stage drawing nothing, run from the core's lines on its own thread (as the board's
// drawing task does): what it says goes back to the device.
struct GestureBench {
    std::string folder;
    fakes::FakeNet net;
    core::Speaker speaker{nullptr, core::kOutputLatency, false};
    core::StageLink::Lines lines;
    std::atomic<int> live_lines{0}, live_ends{0};   // the stage told to copy someone, and to stop
    core::StageLink link{[this](const std::string& l) {
        if (l.rfind("{\"live\": {", 0) == 0) ++live_lines;
        if (l == "{\"live\": null}") ++live_ends;
        return lines.put(l);
    }};
    std::unique_ptr<core::FileSecrets> secrets;
    std::unique_ptr<core::Device> device;
    std::unique_ptr<core::Web> web;
    std::unique_ptr<Puppet> puppet;
    std::unique_ptr<Stage> stage;
    std::mutex events_mutex;
    std::vector<json::Value> events;
    std::atomic<bool> quit{false};
    std::thread pump;
    std::string cookie;

    // `phone`: with a character, a card and Standard's recorder page, for a gesture recorded with a phone.
    explicit GestureBench(const std::string& name, bool phone = false) : folder(check::scratch(name)) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        secrets = std::make_unique<core::FileSecrets>(folder + "/secrets.json");
        core::Device::Parts parts{folder + "/data", secrets.get(), &net, &speaker, &link, nullptr};
        if (phone) {
            parts.card = folder + "/card";
            std::filesystem::create_directories(parts.card);
        }
        device = std::make_unique<core::Device>(std::move(parts));
        core::Web::Page page;
        if (phone) {
            page = [](const std::string& n, std::string& body) {
                if (n == "licences.txt") return host::read_text(check::fixture("../docs/05-licences.md"), body);
                const std::string from = n == "record.html" ? "record.html" : n == "record.js" ? "record.js"
                                       : n == "record.css" ? "style.css" : "";
                return !from.empty() && host::read_text(check::shared("core/companion/console/" + from), body);
            };
            std::string data, id, why;
            host::read_text(check::fixture("characters/good.char"), data);
            REQUIRE(device->characters.install(data, false, id, why, "2026-12-12"));
            device->lan_address = [] { return std::string("192.168.1.30"); };
        }
        web = std::make_unique<core::Web>(*device, folder + "/data", page);
        std::vector<uint8_t> bytes;
        std::string error;
        host::read_file(check::fixture("fixture.lpup"), bytes);
        puppet = Puppet::load(bytes, error);
        stage = std::make_unique<Stage>(*puppet, builtin());
        stage->on_event = [this](const std::string& line) {
            json::Value v;
            json::parse(line, v);
            {
                std::lock_guard lock(events_mutex);
                events.push_back(v);
            }
            device->stage_event(line);
        };
        pump = std::thread([this] {
            stage->ready(1024, 600);
            while (!quit) {
                for (const std::string& line : lines.take()) {
                    std::optional<float> at;
                    std::vector<Command> out;
                    std::string why;
                    if (parse_command_line(line, at, out, why))
                        for (const auto& c : out) stage->handle(c);
                }
                stage->tick(1.0f / 30.0f);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
        REQUIRE(call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    }
    ~GestureBench() {
        quit = true;
        pump.join();
        web.reset();
        device.reset();
        std::filesystem::remove_all(folder);
    }
    core::HttpResponse call(const std::string& method, const std::string& path, const std::string& body = "",
                            const std::string& host = "") {
        core::HttpRequest r;
        r.method = method;
        r.path = path.substr(0, path.find('?'));   // as the servers split it
        if (path.find('?') != std::string::npos) r.query = path.substr(path.find('?') + 1);
        r.body = body;
        r.remote = "192.168.1.20";
        r.headers["x-companion"] = "1";
        if (!host.empty()) r.headers["host"] = host;
        if (!cookie.empty()) r.headers["cookie"] = std::string(core::Web::kSessionCookie) + "=" + cookie;
        core::HttpResponse out = web->handle(r);
        if (out.stream) out.stream([&](std::string_view piece) {   // as the servers send it, gathered
            out.body += piece;
            return true;
        });
        for (const auto& [n, v] : out.headers)
            if (n == "Set-Cookie") cookie = v.substr(v.find('=') + 1, v.find(';') - v.find('=') - 1);
        return out;
    }
    json::Value json_of(const core::HttpResponse& r) {
        json::Value v;
        json::parse(r.body, v);
        return v;
    }
    bool saw(const std::function<bool(const json::Value&)>& wanted) {
        for (int i = 0; i < 200; ++i) {
            {
                std::lock_guard lock(events_mutex);
                for (const auto& e : events)
                    if (wanted(e)) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }
};

}  // namespace

TEST(gestures_on_the_device_kept_tried_and_put_back_as_standards_are) {
    GestureBench b("lite-gestures-web");
    // The stage that started is told whether it gestures by itself, and the time of day (Standard's "ready").
    CHECK(b.saw([](const json::Value&) { return true; }));
    // Every gesture as the stage has it, with its controls and channels.
    json::Value lib = b.json_of(b.call("GET", "/api/motions"));
    REQUIRE(lib["ready"].boolean(false));
    CHECK(lib["clips"]["nod"]["origin"].string() == "built in" && lib["controls"].size() == 21 && lib["channels"].size() == 9);
    // A new one: kept, given to the stage, its words told to the language model.
    const char* dance = R"({"kind": "gesture", "needs": ["head_roll"], "words": "do a little dance",
                            "tracks": {"head_roll": [[0, 0], [0.3, 0.4], [0.6, -0.4], [0.9, 0]]}})";
    auto saved = b.call("PUT", "/api/motions/little_dance", dance);
    REQUIRE(saved.status == 200);
    CHECK(b.json_of(saved)["saved"]["words"].string() == "do a little dance");
    lib = b.json_of(b.call("GET", "/api/motions"));
    CHECK(lib["clips"]["little_dance"]["origin"].string() == "added" && lib["clips"]["little_dance"]["words"].string() == "do a little dance");
    CHECK(core::parse_tag("little_dance").has_value());   // the model may ask for it by name
    // Refused, in Standard's words.
    CHECK(b.call("PUT", "/api/motions/_try", dance).body == "choose another name");
    CHECK(b.call("PUT", "/api/motions/jump", R"({"tracks": {"head_roll": [[0, 0], [1, 0.5]]}})").body ==
          "jump: head_roll must start and end at 0");
    CHECK(b.call("PUT", "/api/motions/jump", R"({"instead": "fly", "tracks": {"head_roll": [[0, 0], [1, 0]]}})").body ==
          "there is no gesture called fly to play instead");
    CHECK(b.call("PUT", "/api/motions/jump", "not json").body == "send the gesture as the library writes it");
    // Tried on the screen without being kept.
    REQUIRE(b.call("POST", "/api/motions/try", R"({"tracks": {"head_pitch": [[0, 0], [0.3, -0.5], [0.6, 0]]}})").status == 200);
    CHECK(b.saw([](const json::Value& e) { return e["event"].string() == "gesture" && e["name"].string() == "_try"; }));
    CHECK(!b.json_of(b.call("GET", "/api/motions"))["clips"].find("_try"));
    // The stage starting again is given the gestures kept here.
    b.lines.put(R"({"undefine": "little_dance"})");
    b.device->stage_event(R"({"event": "ready"})");
    CHECK(b.json_of(b.call("GET", "/api/motions"))["clips"]["little_dance"]["origin"].string() == "added");
    // What the character is doing: its heartbeat and its latest gestures.
    for (int i = 0; i < 100 && !b.json_of(b.call("GET", "/api/animation"))["status"]["state"].is_string(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const json::Value a = b.json_of(b.call("GET", "/api/animation"));
    CHECK(a["status"]["state"].is_string() && a["status"]["fps"].is_number() && a["status"]["drives"]["hour"].is_number());
    bool tried = false;
    for (const auto& g : a["log"].items()) tried = tried || (g["name"].string() == "_try" && g["cause"].string() == "command");
    CHECK(tried);
    // In a backup (Standard's custom-motions.json).
    const auto backup = b.call("GET", "/api/backup");
    CHECK(backup.status == 200 && backup.body.find("custom-motions.json") != std::string::npos);
    // Taken away again; a name that cannot be one, refused.
    CHECK(b.call("DELETE", "/api/motions/little_dance").status == 200);
    CHECK(!b.json_of(b.call("GET", "/api/motions"))["clips"].find("little_dance") && !core::parse_tag("little_dance"));
    CHECK(b.call("DELETE", "/api/motions/Bad%20Name").body == "no such gesture");
}

// ----- a gesture recorded with a phone (Standard's phone_record.py and its routes): the owner asks for a link, the
// phone opens Standard's recorder page with its one-time code, sends what MediaPipe read, and the device makes it a
// gesture, plays it on the screen and keeps it under the name the phone gives.

#include "lite/core/mocap.hpp"

namespace {

const json::Value& mocap_recording() {
    static json::Value v = [] {
        std::string text;
        host::read_text(check::fixture("mocap.json"), text);
        json::Value out;
        json::parse(text, out);
        return out;
    }();
    return v;
}

const json::Value& recorded(const char* list, const char* key, const char* name) {
    for (const json::Value& c : mocap_recording()[list].items())
        if (c[key].string() == name) return c;
    static const json::Value none;
    return none;
}

std::string header(const core::HttpResponse& r, const std::string& name) {
    for (const auto& [n, v] : r.headers)
        if (n == name) return v;
    return "";
}

}  // namespace

TEST(gestures_recorded_with_a_phone_as_standards_are) {
    GestureBench b("lite-gestures-phone", true);
    const std::string missing = "the device's card does not have what a phone needs to read movement yet: put the mocap "
                                "folder on it (tools/fetch_mocap_assets.py)";
    // None under way; then a link, with its QR code: the device's Wi-Fi address first, then the one the page used.
    CHECK(!b.json_of(b.call("GET", "/api/record"))["active"].boolean(true));
    json::Value rec = b.json_of(b.call("POST", "/api/record", "{}", "lite.local:8080"));
    REQUIRE(rec["active"].boolean(false));
    const std::string code = rec["code"].string();
    CHECK(code.size() == 6 && rec["state"].string() == "waiting" && rec["expires_in"].number() > 29 * 60);
    REQUIRE(rec["links"].size() == 2);
    CHECK(rec["links"][0].string() == "http://192.168.1.30:8080/r/" + code &&
          rec["links"][1].string() == "http://lite.local:8080/r/" + code && rec["short"].string() == "http://192.168.1.30:8080/r");
    CHECK(rec["qr"].string().starts_with("data:image/svg+xml;charset=utf-8,%3Csvg") && rec["qr"].string().find('#') == std::string::npos);
    // Not yet on the card: said, and the files refused, in Standard's words.
    CHECK(rec["assets"].string() == "failed" && rec["assets_message"].string() == missing);
    std::string tag;   // the phone's copy of a file, if it has one
    const auto phone = [&](const std::string& method, const std::string& path, const std::string& body = "") {
        core::HttpRequest r;   // no login: the code stands for one
        r.method = method;
        r.path = path;
        r.body = body;
        r.remote = "192.168.1.44";
        r.headers["x-companion"] = "1";
        r.headers["host"] = "192.168.1.30:8080";
        if (!tag.empty()) r.headers["if-none-match"] = tag;
        core::HttpResponse out = b.web->handle(r);
        if (out.stream) out.stream([&](std::string_view piece) {   // as the servers send it, gathered
            out.body += piece;
            return true;
        });
        return out;
    };
    CHECK(phone("GET", "/r/assets/vision_bundle.mjs").status == 503 && phone("GET", "/r/assets/vision_bundle.mjs").body == missing);
    CHECK(phone("GET", "/r/assets/secrets.json").status == 404);
    // Standard's recorder page, with its own policy (MediaPipe's WebAssembly, the live camera's socket); at the short
    // link too.
    for (const std::string path : {"/r/" + code, std::string("/r")}) {
        const auto page = phone("GET", path);
        CHECK(page.status == 200 && page.type.starts_with("text/html") && page.body.find("record.js") != std::string::npos);
        CHECK(header(page, "Content-Security-Policy") ==
              "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; img-src 'self' data: blob:; media-src 'self' blob:; "
              "style-src 'self' 'unsafe-inline'; connect-src 'self' wss://192.168.1.30:8080 ws://192.168.1.30:8080");
    }
    // Its script, and Standard's stylesheet it asks for (the settings page's own is lite.css).
    std::string standard_style;
    host::read_text(check::shared("core/companion/console/style.css"), standard_style);
    CHECK(phone("GET", "/static/record.js").status == 200 && phone("GET", "/static/style.css").body == standard_style);
    // Opened on the phone: what the recorder needs to know, and the settings page hears of it.
    json::Value info = b.json_of(phone("GET", "/r/" + code + "/info"));
    CHECK(info["assets"].string() == "failed" && info["max_seconds"].number() == 20 && !info["body"].boolean(true));
    CHECK(info["character"].is_string() && !info["character"].string().empty());
    CHECK(json::dump(info["layout"]) == json::dump(mocap_recording()["layout"]));
    CHECK(b.json_of(b.call("GET", "/api/record"))["state"].string() == "opened");
    const auto news = [&] {
        std::vector<json::Value> out;
        const json::Value all = b.json_of(b.call("GET", "/api/events?since=0"));   // kept: the loop reads into it
        for (const auto& e : all["events"].items())
            if (e["kind"].string() == "recording") out.push_back(e["data"]);
        return out;
    };
    CHECK(news().size() == 2 && news().back()["state"].string() == "opened" && !news().back().find("code"));
    // The files on the card now (stand-ins here): given to the phone.
    for (const char* f : {"vision_bundle.mjs", "vision_wasm_internal.js", "vision_wasm_internal.wasm", "face_landmarker.task",
                          "pose_landmarker_lite.task"}) {
        std::filesystem::create_directories(b.folder + "/card/mocap");
        std::ofstream(b.folder + "/card/mocap/" + f) << "stand-in for " << f;
    }
    const auto wasm = phone("GET", "/r/assets/vision_wasm_internal.wasm");
    CHECK(wasm.status == 200 && wasm.type == "application/wasm" && wasm.body == "stand-in for vision_wasm_internal.wasm");
    // Kept by the phone, which asks again only whether it changed (Standard's): it has not.
    tag = header(wasm, "ETag");
    CHECK(header(wasm, "Cache-Control") == "no-cache" && tag.size() > 4);
    const auto unchanged = phone("GET", "/r/assets/vision_wasm_internal.wasm");
    CHECK(unchanged.status == 304 && unchanged.body.empty());
    CHECK(phone("GET", "/r/assets/vision_bundle.mjs").status == 200);   // another file: another tag
    tag.clear();
    CHECK(phone("GET", "/r/assets/vision_bundle.mjs").type.starts_with("text/javascript"));
    CHECK(b.json_of(phone("GET", "/r/" + code + "/info"))["assets"].string() == "ready");
    // What the phone sends, refused as Standard refuses it.
    core::HttpRequest bare;
    bare.method = "POST";
    bare.path = "/r/" + code + "/motion";
    bare.body = "{}";
    bare.remote = "192.168.1.44";
    CHECK(b.web->handle(bare).status == 403);   // without the header a page of another site cannot send
    CHECK(phone("POST", "/r/" + code + "/play", "{}").body == "send a gesture first");
    CHECK(phone("POST", "/r/" + code + "/motion", "not json").body == "send JSON");
    CHECK(phone("POST", "/r/" + code + "/motion", "[1]").body == "send an object");
    const json::Value& nobody = recorded("clips", "name", "nobody");
    REQUIRE(nobody.is_object());
    const auto refused = phone("POST", "/r/" + code + "/motion", json::dump(nobody["payload"]));
    CHECK(refused.status == 400 && refused.body == nobody["refused"].string());
    // A filmed gesture: made into a clip as Standard makes it, played on the screen at once.
    const json::Value& face = recorded("clips", "name", "face_only");
    REQUIRE(face.is_object());
    const auto made = phone("POST", "/r/" + code + "/motion", json::dump(face["payload"]));
    REQUIRE(made.status == 200);
    const json::Value got = b.json_of(made);
    CHECK(json::dump(got["moves"]) == json::dump(face["moves"]) && got["played"].boolean(false) && got["can"].boolean(false));
    CHECK(b.saw([](const json::Value& e) { return e["event"].string() == "gesture" && e["name"].string() == "_try"; }));
    rec = b.json_of(b.call("GET", "/api/record"));
    CHECK(rec["state"].string() == "ready" && json::dump(rec["moves"]) == json::dump(face["moves"]) && rec["seconds"].number() > 0);
    CHECK(b.json_of(phone("POST", "/r/" + code + "/play", "{\"mirror\": true}"))["played"].boolean(false));
    // Kept under the name the phone gives, with what it means for the conversation.
    json::Value kept = b.json_of(phone("POST", "/r/" + code + "/save", R"({"name": "Little dance!", "words": "do my [little] dance"})"));
    CHECK(kept["name"].string() == "little_dance" && kept["kind"].string() == "gesture" && kept["replaced"].is_null());
    json::Value lib = b.json_of(b.call("GET", "/api/motions"));
    CHECK(lib["clips"]["little_dance"]["origin"].string() == "added" && lib["clips"]["little_dance"]["words"].string() == "do my little dance");
    CHECK(core::parse_tag("little_dance").has_value());
    rec = b.json_of(b.call("GET", "/api/record"));
    CHECK(rec["state"].string() == "saved" && rec["saved"].size() == 1 && rec["saved"][0].string() == "little_dance");
    CHECK(news().back()["state"].string() == "saved");
    // A name taken: asked first, then replaced; a built-in one the same; a kind it cannot be, refused.
    const auto again = phone("POST", "/r/" + code + "/save", R"({"name": "little dance"})");
    CHECK(again.status == 409 && b.json_of(again)["exists"].string() == "added" && b.json_of(again)["name"].string() == "little_dance");
    CHECK(b.json_of(phone("POST", "/r/" + code + "/save", R"({"name": "little dance", "replace": true})"))["replaced"].string() == "added");
    const auto builtin_name = phone("POST", "/r/" + code + "/save", R"({"name": "nod"})");
    CHECK(builtin_name.status == 409 && b.json_of(builtin_name)["exists"].string() == "built in");
    CHECK(phone("POST", "/r/" + code + "/save", R"({"name": "wobble", "kind": "reaction"})").body ==
          "keep it as a gesture or as an idle action");
    CHECK(b.json_of(phone("POST", "/r/" + code + "/save", R"({"name": "wobble", "kind": "idle"})"))["kind"].string() == "idle");
    // Stopped: the link ends.
    CHECK(b.call("DELETE", "/api/record").status == 200);
    CHECK(!b.json_of(b.call("GET", "/api/record"))["active"].boolean(true) && !news().back()["active"].boolean(true));
    const auto ended = phone("GET", "/r/" + code + "/info");
    CHECK(ended.status == 404 && ended.body == "this link has ended: ask for a new one on the device's settings page (Animation tab)");
    // Codes cannot be found by trying them all: after 30 wrong ones in a minute, none is tried.
    rec = b.json_of(b.call("POST", "/api/record", "{}"));
    CHECK(rec["links"].size() == 1 && rec["links"][0].string() == "http://192.168.1.30/r/" + rec["code"].string());
    int wrong = 0;
    for (int i = 0; i < 40; ++i) wrong += phone("GET", "/r/AAAAA" + std::to_string(i % 10) + "/info").status == 429;
    CHECK(wrong == 40 - core::mocap::Recorder::kWrongCodesAMinute + 1);   // the ended link tried above counts too
    CHECK(phone("GET", "/r/" + rec["code"].string() + "/info").status == 429);
}

// ----- "Copy me" (Standard's live_motion.py and phone_apps.py, and their routes): from a face-tracking app on a phone
// (a stand-in here, speaking VTube Studio's protocol over the computer's own network), and from the phone's live
// camera (the recorder page's WebSocket, its messages handed over as the servers hand them).

#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {

// A phone running VTube Studio: it waits to be asked, then sends its face 60 times a second to the port it was given.
struct StandInPhone {
    int fd = -1, port = 0;
    std::atomic<bool> quit{false};
    std::atomic<int> asked{0};
    std::atomic<double> yaw{0};
    std::thread thread;
    StandInPhone() {
        fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(fd, reinterpret_cast<sockaddr*>(&at), sizeof at);
        socklen_t size = sizeof at;
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&at), &size);
        port = ntohs(at.sin_port);
        timeval wait{0, 10 * 1000};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
        thread = std::thread([this] {
            int to = 0;
            auto next = std::chrono::steady_clock::now();
            while (!quit) {
                char buffer[2048];
                const ssize_t n = ::recv(fd, buffer, sizeof buffer, 0);
                if (n > 0) {
                    json::Value request;
                    if (json::parse(std::string_view(buffer, static_cast<size_t>(n)), request) &&
                        request["messageType"].string() == "iOSTrackingDataRequest" && request["ports"].size() == 1) {
                        to = static_cast<int>(request["ports"][0].number());
                        ++asked;
                    }
                }
                if (to && std::chrono::steady_clock::now() >= next) {
                    next += std::chrono::milliseconds(16);
                    char packet[256];
                    std::snprintf(packet, sizeof packet,
                                  "{\"FaceFound\": true, \"Rotation\": {\"x\": 2.0, \"y\": %.3f, \"z\": 1.0}, "
                                  "\"BlendShapes\": [{\"k\": \"JawOpen\", \"v\": 0.3}]}",
                                  yaw.load());
                    sockaddr_in dest{};
                    dest.sin_family = AF_INET;
                    dest.sin_port = htons(static_cast<uint16_t>(to));
                    dest.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                    ::sendto(fd, packet, std::strlen(packet), 0, reinterpret_cast<sockaddr*>(&dest), sizeof dest);
                }
            }
        });
    }
    ~StandInPhone() {
        quit = true;
        thread.join();
        ::close(fd);
    }
};

}  // namespace

TEST(gestures_copied_live_as_standards_are) {
    GestureBench b("lite-gestures-live", true);
    const auto status = [&] { return b.json_of(b.call("GET", "/api/live")); };
    json::Value s = status();
    CHECK(!s["camera"].boolean(true) && !s["https"]["available"].boolean(true) && !s["app"]["connected"].boolean(true));
    CHECK(s["app"]["app"].string() == "vts" && s["app"]["port"].number() == 21412 && !s["live"]["on"].boolean(true) &&
          s["live"]["mirror"].boolean(false));
    // The live camera needs the device's own HTTPS (Standard's tls.py): not on Lite yet, said in Standard's words.
    const auto camera = b.call("PUT", "/api/live", R"({"camera": true})");
    CHECK(camera.status == 503 && camera.body == "the live camera could not start: this device does not offer the live camera");
    CHECK(!status()["camera"].boolean(true) && status()["https"]["error"].string() == "this device does not offer the live camera");
    CHECK(b.call("PUT", "/api/live", "[1]").body == "send camera, mirror or flip");
    CHECK(b.call("PUT", "/api/live", R"({"mirror": "yes"})").body == "live.mirror must be true or false");
    // A face-tracking app: the phone's address and the app checked first.
    CHECK(b.call("POST", "/api/live/app", R"({"app": "vts", "address": "8.8.8.8"})").body ==
          "that is not an address on your home network: the app shows the right one");
    CHECK(b.call("POST", "/api/live/app", R"({"app": "vts"})").body ==
          "type the phone's address as the app shows it, such as 192.168.1.40");
    CHECK(b.call("POST", "/api/live/app", R"({"app": "zoom", "address": "127.0.0.1"})").body ==
          "the app is VTube Studio (or MeowFace) or iFacialMocap");
    CHECK(b.call("POST", "/api/live/record", R"({"action": "start"})").body == "start copying first");
    // Connected to the phone: it is asked, sends its face, and the character copies it.
    StandInPhone phone;
    b.device->phone_port = phone.port;
    b.device->app_port = 0;
    s = b.json_of(b.call("POST", "/api/live/app", R"({"app": "vts", "address": " 127.0.0.1 "})"));
    CHECK(s["app"]["connected"].boolean(false) && s["app"]["address"].string() == "127.0.0.1" && s["live"]["on"].boolean(false) &&
          s["live"]["kind"].string() == "app" && s["live"]["label"].string() == "VTube Studio or MeowFace");
    CHECK(b.device->settings.get()["live"]["app_address"].string() == "127.0.0.1");
    for (int i = 0; i < 300 && (status()["live"]["calibrating"].boolean(true) || b.live_lines == 0); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    s = status();
    CHECK(phone.asked > 0 && s["app"]["frames"].number() > 30 && s["live"]["fps"].number() > 20 && s["live"]["face"].boolean(false));
    CHECK(!s["live"]["calibrating"].boolean(true) && b.live_lines > 0);
    // Flipped and not mirrored, then recorded into a gesture as the head turns.
    CHECK(b.json_of(b.call("PUT", "/api/live", R"({"mirror": false, "flip": true})"))["live"]["flip"].boolean(false));
    CHECK(b.json_of(b.call("POST", "/api/live/record", R"({"action": "start"})"))["live"]["recording"].is_number());
    for (int i = 0; i < 150; ++i) {
        phone.yaw = 25.0 * std::sin(i / 20.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const json::Value got = b.json_of(b.call("POST", "/api/live/record", R"({"action": "stop"})"));
    CHECK(got["entry"]["tracks"]["head_yaw"].is_array() && got["seconds"].number() >= 1.0 && got["moves"].size() > 0 &&
          got["can"].boolean(false));
    CHECK(b.saw([](const json::Value& e) { return e["event"].string() == "gesture" && e["name"].string() == "_try"; }));
    CHECK(b.call("POST", "/api/live/record", R"({"action": "jump"})").body == "start or stop");
    CHECK(b.json_of(b.call("POST", "/api/live/recentre"))["live"]["calibrating"].boolean(false));
    // Disconnected: the character has its controls back.
    s = b.json_of(b.call("DELETE", "/api/live/app"));
    CHECK(!s["app"]["connected"].boolean(true) && !s["live"]["on"].boolean(true) && b.live_ends > 0);
    // The phone's live camera: the recorder page's WebSocket, opened with the link's code, from its own page only.
    const json::Value rec = b.json_of(b.call("POST", "/api/record", "{}", "192.168.1.30:8080"));
    const std::string code = rec["code"].string();
    const auto open = [&](const std::string& path, const std::string& origin) {
        core::HttpRequest r;
        r.method = "GET";
        r.path = path;
        r.remote = "192.168.1.44";
        r.headers["host"] = "192.168.1.30:8080";
        if (!origin.empty()) r.headers["origin"] = origin;
        return b.web->handle(r);
    };
    CHECK(open("/r/" + code + "/live", "http://elsewhere.example").body == "the live movement comes from the recorder's own page");
    CHECK(open("/r/WRONG1/live", "").status == 404);
    const core::HttpResponse ws = open("/r/" + code + "/live", "http://192.168.1.30:8080");
    REQUIRE(ws.socket != nullptr && ws.socket->message && ws.socket->closed);
    CHECK(status()["live"]["kind"].string() == "browser" && status()["live"]["label"].string() == "the phone's live camera");
    // Frames as the recorder sends them (Standard's recording of a phone's landmarks), and its answers: the status.
    const json::Value& face = recorded("clips", "name", "face_only");
    REQUIRE(face.is_object());
    std::string reply;
    int answered = 0, before = b.live_lines;
    for (size_t i = 0; i < face["payload"]["frames"].size() && i < 45; ++i) {
        json::Value message = json::Value::make_object();
        message.set("width", face["payload"]["width"]);
        message.set("height", face["payload"]["height"]);
        message.set("frame", face["payload"]["frames"][i]);
        reply.clear();
        CHECK(ws.socket->message(json::dump(message), reply));
        if (!reply.empty()) {
            json::Value said;
            answered += json::parse(reply, said) && said["on"].boolean(false) && said["kind"].string() == "browser";
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    CHECK(answered >= 2 && b.live_lines > before && !status()["live"]["calibrating"].boolean(true));
    reply.clear();
    CHECK(ws.socket->message("not json", reply));   // ignored, as Standard ignores it
    CHECK(ws.socket->message(R"({"mirror": false, "recentre": true})", reply));
    CHECK(!status()["live"]["mirror"].boolean(true) && status()["live"]["calibrating"].boolean(false) &&
          !b.device->settings.get()["live"]["mirror"].boolean(true));
    // The owner stops the link: the socket closes, and the character has its controls back.
    CHECK(b.call("DELETE", "/api/record").status == 200);
    CHECK(!ws.socket->message(R"({"recentre": true})", reply));
    ws.socket->closed();
    CHECK(!status()["live"]["on"].boolean(true));
    // The page heard of it all ("live" events), as Standard's does.
    const json::Value all = b.json_of(b.call("GET", "/api/events?since=0"));
    int live_events = 0;
    for (const auto& e : all["events"].items()) live_events += e["kind"].string() == "live";
    CHECK(live_events > 3);
}

// ----- the live camera's HTTPS (Standard's tls.py and its rules): the server around the core makes the certificate
// and serves (a stand-in here); the core turns it on and off, says how it stands, gives phones https links while it
// is on, answers only the phone's pages over it, and starts it again at start-up if the owner left it on.

TEST(gestures_the_live_cameras_https_as_standards_is) {
    GestureBench b("lite-gestures-https", true);
    std::string certificate;
    host::read_text(check::fixture("tls/test-cert.pem"), certificate);
    int started = 0, stopped = 0;
    std::vector<std::string> named;
    std::string refuse;
    b.web->https.start = [&](const std::vector<std::string>& addresses, std::string& cert, int& port, std::string& why) {
        if (!refuse.empty()) return why = refuse, false;
        ++started;
        named = addresses;
        cert = certificate;
        port = 8443;
        return true;
    };
    b.web->https.stop = [&] { ++stopped; };
    const auto status = [&] { return b.json_of(b.call("GET", "/api/live")); };
    CHECK(status()["https"]["available"].boolean(false) && !status()["https"]["on"].boolean(true) && status()["https"]["port"].is_null());
    // Turned on: the certificate's fingerprint as phones show it, and the recorder's link over https.
    json::Value s = b.json_of(b.call("PUT", "/api/live", R"({"camera": true})"));
    CHECK(started == 1 && named.size() == 1 && named[0] == "192.168.1.30");
    CHECK(s["camera"].boolean(false) && s["https"]["on"].boolean(false) && s["https"]["port"].number() == 8443);
    CHECK(s["https"]["fingerprint"].string() ==
          "F6:33:98:76:27:3F:14:FB:7F:4B:EA:AC:B1:0D:3D:34:28:60:9B:F3:BC:FF:B3:30:05:F9:D9:CE:81:5E:0F:E3");   // as OpenSSL says
    const json::Value rec = b.json_of(b.call("POST", "/api/record", "{}", "lite.local:8080"));
    CHECK(rec["links"][0].string() == "https://192.168.1.30:8443/r/" + rec["code"].string() &&
          rec["links"][1].string() == "https://lite.local:8443/r/" + rec["code"].string());
    // Over it, the phone's pages alone (Standard's PHONE_ONLY).
    const auto over_https = [&](const std::string& path) {
        core::HttpRequest r;
        r.method = "GET";
        r.path = path;
        r.remote = "192.168.1.44";
        r.headers["host"] = "192.168.1.30:8443";
        r.phone_only = true;
        core::HttpResponse out = b.web->handle(r);
        if (out.stream) out.stream([&](std::string_view piece) {
            out.body += piece;
            return true;
        });
        return out;
    };
    CHECK(over_https("/api/status").status == 404 && over_https("/").status == 404 && over_https("/api/live").status == 404);
    CHECK(over_https("/r/" + rec["code"].string()).status == 200 && over_https("/r/" + rec["code"].string() + "/info").status == 200);
    CHECK(over_https("/static/record.js").status == 200 && over_https("/licences").status == 200);
    CHECK(header(over_https("/r/" + rec["code"].string()), "Content-Security-Policy").find("wss://192.168.1.30:8443") != std::string::npos);
    // Turned on again: nothing more; off: stopped, and the links are plain again.
    b.call("PUT", "/api/live", R"({"camera": true})");
    CHECK(started == 1);
    s = b.json_of(b.call("PUT", "/api/live", R"({"camera": false})"));
    CHECK(stopped == 1 && !s["https"]["on"].boolean(true) && !s["camera"].boolean(true));
    CHECK(b.json_of(b.call("POST", "/api/record", "{}"))["links"][0].string().rfind("http://192.168.1.30/r/", 0) == 0);
    // A certificate that cannot be made: said in Standard's words, and the camera left off.
    refuse = "openssl could not make the certificate";
    const auto failed = b.call("PUT", "/api/live", R"({"camera": true})");
    CHECK(failed.status == 503 && failed.body == "the live camera could not start: openssl could not make the certificate");
    CHECK(!status()["camera"].boolean(true) && status()["https"]["error"].string() == "openssl could not make the certificate");
    // At start-up, on again if the owner left it on.
    refuse.clear();
    json::Value change, merged;
    std::string why;
    json::parse(R"({"live": {"camera": true}})", change);
    REQUIRE(b.device->settings.update(change, merged, why));
    b.web->start();
    CHECK(started == 2 && status()["https"]["on"].boolean(false) && status()["https"]["error"].string().empty());
}
