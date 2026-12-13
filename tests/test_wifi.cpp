// Wi-Fi as Standard keeps it (core/src/lite/core/wifi.*, and the device's network watch): its rules against Standard's
// recording (fixtures/wifi.json, from its network.py by tools/record_standard/record_wifi.py), and the device's setup
// with a stand-in for the board's Wi-Fi: the hotspot opening while there is no network, its card on the screen, the
// owner joining from the page (and failing), trying a saved network again, and a computer with no Wi-Fi at all.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

#include "check.hpp"
#include "fakes.hpp"
#include "image.hpp"
#include "lite/core/device.hpp"
#include "lite/core/web.hpp"
#include "lite/core/wifi.hpp"
#include "lite/json.hpp"

using namespace fakes;
using lite::json::Value;

namespace {

Value recording() {
    std::string text;
    Value v;
    if (host::read_text(check::fixture("wifi.json"), text)) json::parse(text, v);
    return v;
}

// The board's Wi-Fi, stood in for: networks in reach, which one answers to which password, and what was done.
struct StandInWifi : Wifi {
    std::mutex mutex;
    bool on_network = false;
    std::vector<WifiNetwork> reach{{"Home", 80, true}, {"Cafe", 30, false}, {"Home", 60, true}};
    std::map<std::string, std::string> passwords{{"Home", "correct horse"}};
    std::vector<std::string> saved;
    std::optional<std::pair<std::string, std::string>> hotspot;
    std::atomic<int> hotspots_opened{0}, hotspots_closed{0};   // (read by the test without the lock)
    bool connected() override {
        std::lock_guard lock(mutex);
        return on_network;
    }
    std::string address() override {
        std::lock_guard lock(mutex);
        return on_network ? "192.168.1.42" : "";
    }
    bool scan(std::vector<WifiNetwork>& found, std::string&) override {
        std::lock_guard lock(mutex);
        found = reach;
        return true;
    }
    bool connect(const std::string& ssid, const std::string& password, std::string& why) override {
        std::lock_guard lock(mutex);
        auto it = passwords.find(ssid);
        if (it == passwords.end()) return why = "no network called " + ssid + " answered", false;
        if (it->second != password) return why = "the password was not accepted", false;
        on_network = true;
        if (std::find(saved.begin(), saved.end(), ssid) == saved.end()) saved.push_back(ssid);
        return true;
    }
    std::vector<std::string> saved_networks() override {
        std::lock_guard lock(mutex);
        return saved;
    }
    bool open_hotspot(const std::string& ssid, const std::string& password, std::string&) override {
        std::lock_guard lock(mutex);
        hotspot = std::make_pair(ssid, password);
        ++hotspots_opened;
        return true;
    }
    void close_hotspot() override {
        std::lock_guard lock(mutex);
        hotspot.reset();
        ++hotspots_closed;
    }
    void forget() override {
        std::lock_guard lock(mutex);
        saved.clear();
    }
};

// A device on the stand-in Wi-Fi, with its page and the pictures over the character.
struct WifiRig {
    std::string folder;
    FakeNet net;
    Lines lines;
    StageLink stage;
    Speaker speaker{nullptr, kOutputLatency, false};
    std::unique_ptr<FileSecrets> secrets;
    std::vector<uint8_t> font, font_bold;
    OverlayShelf shelf;
    StandInWifi wifi;
    std::unique_ptr<Device> device;
    std::unique_ptr<Web> web;
    std::mutex mutex;
    std::vector<std::pair<std::string, Value>> events;
    std::string cookie;

    explicit WifiRig(const std::string& name, bool with_wifi = true) : folder(check::scratch(name)) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        host::read_file(check::fixture("../third_party/dejavu/DejaVuSans.ttf"), font);
        host::read_file(check::fixture("../third_party/dejavu/DejaVuSans-Bold.ttf"), font_bold);
        stage.set_send(lines.sender());
        secrets = std::make_unique<FileSecrets>(folder + "/secrets.json");
        Device::Parts parts{folder + "/data", secrets.get(), &net, &speaker, &stage, nullptr};
        parts.font = font;
        parts.font_bold = font_bold;
        parts.shelf = &shelf;
        if (with_wifi) parts.wifi = &wifi;
        parts.serial = "00000000c0ffab12";
        device = std::make_unique<Device>(std::move(parts));
        device->network_timing = {0.3, 0.4, 0.2, 0.02};
        device->on_event = [this](std::string_view kind, const std::string& data) {
            Value v;
            json::parse(data, v);
            std::lock_guard lock(mutex);
            events.emplace_back(std::string(kind), v);
        };
        web = std::make_unique<Web>(*device, folder + "/data", [](const std::string&, std::string&) { return false; });
        REQUIRE(call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    }
    ~WifiRig() {
        web.reset();
        device.reset();
        std::filesystem::remove_all(folder);
    }
    HttpResponse call(const std::string& method, const std::string& path, const std::string& body = "") {
        HttpRequest r;
        r.method = method;
        r.path = path;
        r.body = body;
        r.remote = "10.42.0.17";
        r.headers["x-companion"] = "1";
        if (!cookie.empty()) r.headers["cookie"] = std::string(Web::kSessionCookie) + "=" + cookie;
        HttpResponse out = web->handle(r);
        for (const auto& [n, v] : out.headers)
            if (n == "Set-Cookie") cookie = v.substr(v.find('=') + 1, v.find(';') - v.find('=') - 1);
        return out;
    }
    Value json_of(const HttpResponse& r) {
        Value v;
        json::parse(r.body, v);
        return v;
    }
    std::vector<Value> network_events() {
        std::lock_guard lock(mutex);
        std::vector<Value> out;
        for (const auto& [k, v] : events)
            if (k == "network") out.push_back(v);
        return out;
    }
    bool wait_for(const std::function<bool()>& done, double seconds = 5) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (std::chrono::steady_clock::now() < end) {
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return done();
    }
    // The card on the screen now: the last picture sent to the card slot (its name), or "" when none shows.
    std::string card() {
        if (device->overlays()) device->overlays()->wait();
        std::string shown;
        for (const auto& line : lines.all()) {
            Value v;
            if (!json::parse(line, v) || !v["overlay"].is_object() || v["overlay"]["slot"].string() != "card") continue;
            shown = v["overlay"]["image"].is_string() ? v["overlay"]["image"].string() : "";
        }
        return shown;
    }
};

}  // namespace

TEST(wifi_lists_and_checks_as_standards_does) {
    const Value kept = recording();
    REQUIRE(kept["scans"].size() == 4 && kept["joins"].size() >= 10);
    for (const auto& s : kept["scans"].items()) {
        std::vector<WifiNetwork> scan;
        for (const auto& n : s["scan"].items()) scan.push_back({n["ssid"].string(), static_cast<int>(n["signal"].number()), n["secure"].boolean()});
        const auto best = best_networks(scan);
        REQUIRE(best.size() == s["networks"].size());
        for (size_t i = 0; i < best.size(); ++i) {
            CHECK(best[i].ssid == s["networks"][i]["ssid"].string());
            CHECK(best[i].signal == static_cast<int>(s["networks"][i]["signal"].number()));
            CHECK(best[i].secure == s["networks"][i]["secure"].boolean());
        }
    }
    for (const auto& j : kept["joins"].items()) {
        std::string why;
        const bool ok = wifi_join_allowed(j["ssid"].string(), j["password"].string(), why);
        CHECK(ok == j["ok"].boolean());
        if (!ok) CHECK(why == j["why"].string());
    }
    for (const auto& h : kept["hotspots"].items()) CHECK(hotspot_name("serial" + h["suffix"].string()).substr(0, 10) == "Companion-");
    CHECK(hotspot_name("00000000c0ffab12") == "Companion-AB12");   // the serial's end, in capitals (device.py)
    CHECK(hotspot_name("") == "Companion-0000" && hotspot_name("7f") == "Companion-7F");
    std::set<std::string> seen;
    for (int i = 0; i < 20; ++i) {
        const std::string p = hotspot_password();
        CHECK(p.size() == 8 && p.find_first_not_of("23456789") == std::string::npos);
        seen.insert(p);
    }
    CHECK(seen.size() > 15);   // new each time
}

TEST(wifi_a_new_device_opens_its_hotspot_and_the_owner_joins_from_the_page) {
    WifiRig rig("lite-wifi-new");
    rig.device->start_network();
    // At once: "I'm starting up". Then, with no network, the hotspot named after the serial, and its card.
    CHECK(rig.wait_for([&] { return !rig.card().empty(); }));
    CHECK(rig.wait_for([&] { return rig.wifi.hotspots_opened == 1; }));
    std::string ssid, password;
    {
        std::lock_guard lock(rig.wifi.mutex);
        REQUIRE(rig.wifi.hotspot.has_value());
        ssid = rig.wifi.hotspot->first;
        password = rig.wifi.hotspot->second;
    }
    CHECK(ssid == "Companion-AB12" && password.size() == 8);
    CHECK(rig.wait_for([&] { auto e = rig.network_events(); return !e.empty() && e.back()["hotspot"].string() == ssid; }));
    const std::string hotspot_card = rig.card();
    CHECK(!hotspot_card.empty());
    // The page through the hotspot: not on a network yet, the networks in reach, strongest first, each once.
    Value w = rig.json_of(rig.call("GET", "/api/wifi"));
    CHECK(w["available"].boolean() && !w["connected"].boolean(true) && w["hotspot"].boolean() && w["address"].string().empty());
    REQUIRE(w["networks"].size() == 2);
    CHECK(w["networks"][0]["ssid"].string() == "Home" && w["networks"][0]["signal"].number() == 80 && w["networks"][0]["secure"].boolean());
    CHECK(w["networks"][1]["ssid"].string() == "Cafe" && !w["networks"][1]["secure"].boolean(true));
    // A password too short: Standard's words; the same hotspot stays, its card back on the screen.
    HttpResponse r = rig.call("POST", "/api/wifi", "{\"ssid\":\"Home\",\"password\":\"short\"}");
    CHECK(r.status == 400 && r.body == "a Wi-Fi password is 8 to 63 characters");
    // The wrong password: the board's words.
    r = rig.call("POST", "/api/wifi", "{\"ssid\":\"Home\",\"password\":\"wrong password\"}");
    CHECK(r.status == 400 && r.body == "the password was not accepted");
    {
        std::lock_guard lock(rig.wifi.mutex);
        CHECK(rig.wifi.hotspot.has_value() && rig.wifi.hotspot->second == password && rig.wifi.hotspots_opened == 1);
    }
    // The right one: joined, the hotspot closes, and the screen shows how to reach the page at the new address.
    r = rig.call("POST", "/api/wifi", "{\"ssid\":\"Home\",\"password\":\"correct horse\"}");
    CHECK(r.status == 200 && rig.json_of(r)["ok"].boolean());
    {
        std::lock_guard lock(rig.wifi.mutex);
        CHECK(!rig.wifi.hotspot.has_value() && rig.wifi.hotspots_closed == 1);
    }
    auto e = rig.network_events();
    REQUIRE(!e.empty());
    CHECK(e.back()["connected"].boolean() && e.back()["address"].string() == "192.168.1.42");
    CHECK(!rig.card().empty() && rig.card() != hotspot_card);   // the welcome card, with the address
    w = rig.json_of(rig.call("GET", "/api/wifi"));
    CHECK(w["connected"].boolean() && w["address"].string() == "192.168.1.42" && !w["hotspot"].boolean(true));
}

TEST(wifi_a_saved_network_is_tried_again_unless_someone_is_on_the_page) {
    WifiRig rig("lite-wifi-saved");
    rig.wifi.saved = {"Home"};
    rig.device->start_network();
    CHECK(rig.wait_for([&] { return rig.wifi.hotspots_opened == 1; }));
    // Someone using the page through the hotspot keeps it open...
    for (int i = 0; i < 6; ++i) {
        rig.call("GET", "/api/hello");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    CHECK(rig.wifi.hotspots_closed == 0);
    // ...left alone, it closes now and then for the saved network to be tried again, and opens once more after.
    CHECK(rig.wait_for([&] { return rig.wifi.hotspots_closed >= 1; }));
    CHECK(rig.wait_for([&] {
        for (const auto& e : rig.network_events())
            if (e["retrying"].is_array() && e["retrying"][0].string() == "Home") return true;
        return false;
    }));
    CHECK(rig.wait_for([&] { return rig.wifi.hotspots_opened >= 2; }));
    // The router back: the device finds it, and the hotspot stays shut.
    {
        std::lock_guard lock(rig.wifi.mutex);
        rig.wifi.on_network = true;
        rig.wifi.hotspot.reset();
    }
    rig.device.reset();   // (the watch ends with the device)
}

TEST(wifi_on_a_network_already_the_screen_shows_the_address) {
    WifiRig rig("lite-wifi-on");
    rig.wifi.on_network = true;
    rig.device->start_network();
    CHECK(rig.wait_for([&] { auto e = rig.network_events(); return !e.empty() && e.back()["connected"].boolean(); }));
    CHECK(rig.network_events().back()["address"].string() == "192.168.1.42");
    CHECK(rig.wifi.hotspots_opened == 0);
    CHECK(!rig.card().empty());   // no character yet: the welcome card, with how to reach the page
}

TEST(wifi_a_computer_has_none) {
    WifiRig rig("lite-wifi-none", false);
    rig.device->start_network();   // nothing to watch
    const Value w = rig.json_of(rig.call("GET", "/api/wifi"));
    CHECK(w.size() == 1 && w["available"].is_bool() && !w["available"].boolean(true));   // Standard's {"available": false}
    const HttpResponse r = rig.call("POST", "/api/wifi", "{\"ssid\":\"Home\",\"password\":\"correct horse\"}");
    CHECK(r.status == 404 && r.body == "this device has no Wi-Fi control");
}

// The button held, as Standard's (the board's touch screen stands in for it): a press, the microphone off and on
// again, nothing, and a setup reset (the Wi-Fi and the settings-page password forgotten, and the device restarting).
TEST(wifi_the_button_held_as_standards) {
    WifiRig rig("lite-wifi-button");
    rig.device->button_timing = {0.15, 0.35, 0.55, 0.1};
    std::atomic<int> restarts{0};
    rig.device->restart = [&] { ++restarts; };
    rig.wifi.saved = {"Home"};
    auto muted = [&] { return rig.device->settings.get()["microphone"]["muted"].boolean(false); };
    auto hint_shown = [&] { return rig.device->overlays() && rig.device->overlays()->shown("hint"); };
    // A press: nothing changes but what a press does.
    rig.device->button_down();
    rig.device->button_up(0.05);
    CHECK(!muted());
    // Held past the first mark: a hint says what letting go will do; let go, the microphone is off, then on again.
    rig.device->button_down();
    CHECK(rig.wait_for(hint_shown, 2));
    rig.device->button_up(0.2);
    CHECK(muted());
    rig.device->button_down();
    rig.device->button_up(0.2);
    CHECK(!muted());
    // Between the warning and the reset: nothing changes.
    rig.device->button_down();
    rig.device->button_up(0.45);
    CHECK(!muted() && restarts == 0 && rig.wifi.saved_networks().size() == 1);
    // Held to the end: the password and the Wi-Fi forgotten, the reset's card, then a restart; characters and keys kept.
    REQUIRE(std::filesystem::exists(rig.folder + "/data/console-password"));
    rig.device->button_down();
    rig.device->button_up(0.6);
    CHECK(!std::filesystem::exists(rig.folder + "/data/console-password"));
    CHECK(rig.wifi.saved_networks().empty());
    CHECK(!rig.card().empty());
    CHECK(rig.wait_for([&] { return restarts == 1; }, 3));
}
