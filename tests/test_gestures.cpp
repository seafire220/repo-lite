// Gestures changed or added on the device (the stage's side: stage/src/lite/director/motion.*, stage.*; the core's:
// core/src/lite/core/motions.*). Standard's own test of its motion.rs, ported: a gesture added, played and taken away,
// one changed and put back, mistakes refused as the library refuses them, and the library as written (its tracks,
// needs and flags, whether the character can make each clip and with which stand-in, written as read). The stage
// says what changed and, asked, the whole library, as Standard's stage does; and once a second, what the character
// is doing (its heartbeat).
#include <algorithm>
#include <cmath>
#include <filesystem>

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
    core::StageLink link{[this](const std::string& l) { return lines.put(l); }};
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

    explicit GestureBench(const std::string& name) : folder(check::scratch(name)) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        secrets = std::make_unique<core::FileSecrets>(folder + "/secrets.json");
        device = std::make_unique<core::Device>(core::Device::Parts{folder + "/data", secrets.get(), &net, &speaker, &link, nullptr});
        web = std::make_unique<core::Web>(*device, folder + "/data", nullptr);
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
    core::HttpResponse call(const std::string& method, const std::string& path, const std::string& body = "") {
        core::HttpRequest r;
        r.method = method;
        r.path = path;
        r.body = body;
        r.remote = "192.168.1.20";
        r.headers["x-companion"] = "1";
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
