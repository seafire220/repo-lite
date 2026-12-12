// The weather (core/src/lite/core/weather.*), against a recording of Standard's own (fixtures/weather.json, made by
// tools/record_standard/record_weather.py): every town's name folded for matching, and typed ones; each service's
// conditions; forecasts read into hours; the weather summed up, told and said at moments through two days in both
// units; refusals in the device's words; time zones' cities, units and clocks; towns found by what was typed; and
// the forecast kept and asked for again as time passes, keys are refused and the internet goes.
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/crypto.hpp"
#include "lite/core/weather.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

const Value& recording() {
    static Value value = [] {
        setenv("TZ", "UTC0", 1);
        tzset();
        std::string text;
        host::read_text(check::fixture("weather.json"), text);
        Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

std::string file(const std::string& path) {
    std::string text;
    host::read_text(path, text);
    return text;
}

const std::vector<std::string_view>& tables() {
    static const std::string a = file(std::string(LITE_FIXTURES) + "/../third_party/tzdata/zone1970.tab");
    static const std::string b = file(std::string(LITE_FIXTURES) + "/../third_party/tzdata/zone.tab");
    static const std::vector<std::string_view> both = {a, b};
    return both;
}

const std::string& places_gz() {
    static const std::string gz = file(check::shared("core/companion/data/places.tsv.gz"));
    return gz;
}

std::span<const uint8_t> bytes(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }

// The same JSON (numbers within a hair: a float read back may differ in its last bit).
bool same(const Value& a, const Value& b) {
    if (a.is_number() && b.is_number()) return std::fabs(a.number() - b.number()) <= 1e-9 * std::max(1.0, std::fabs(b.number()));
    if (a.kind() != b.kind()) return false;
    if (a.is_object()) {
        if (a.size() != b.size()) return false;
        for (const auto& [k, v] : a.members())
            if (!b.find(k) || !same(v, b[k])) return false;
        return true;
    }
    if (a.is_array()) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (!same(a[i], b[i])) return false;
        return true;
    }
    if (a.is_string()) return a.string() == b.string();
    if (a.is_bool()) return a.boolean() == b.boolean();
    return true;
}

// The services, as the recording's steps answer: each ask takes the next answer; "down" (or none left) is no reply.
struct Scripted : Net {
    std::deque<Value> answers;
    std::vector<std::string> asked;
    Answer send(const Request& r, const Body& on_body, const std::atomic<bool>&) override {
        asked.push_back(r.url);
        if (answers.empty()) return {0, "no connection"};
        const Value a = answers.front();
        answers.pop_front();
        if (a[0].is_string()) return {0, "no connection"};
        const std::string body = a[1].is_string() ? a[1].string() : json::dump(a[1]);
        const int status = static_cast<int>(a[0].number());
        on_body(status, body);
        return {status, ""};
    }
};

}  // namespace

TEST(weather_names_fold_as_standards_do) {
    const Value& r = recording()["fold"];
    weather::Places places(bytes(places_gz()));
    std::string joined;
    size_t count = 0;
    places.each([&](const std::string&, const std::string& folded) {
        joined += (count++ ? "\n" : "") + folded;
    });
    CHECK(count == static_cast<size_t>(r["count"].number()));
    CHECK(crypto::hex(crypto::sha256(joined)) == r["sha256"].string());
    int alike = 0;
    for (const auto& [typed, folded] : r["typed"].members()) {
        const bool ok = weather::fold(typed) == folded.string();
        alike += ok;
        CHECK(ok);
        if (!ok) std::printf("  fold(%s): %s, Standard: %s\n", typed.c_str(), weather::fold(typed).c_str(), folded.string().c_str());
    }
    std::printf("  %zu towns' names folded as Standard folds them (one checksum), %d typed names alike\n", count, alike);
}

TEST(weather_conditions_and_forecasts_as_standard) {
    const Value& r = recording();
    int symbols = 0;
    for (const auto& [code, want] : r["symbols"].members()) {
        const auto s = weather::symbol(code);
        const bool ok = s.words == want[0].string() && s.icon == want[1].string() && std::fabs(s.weight - want[2].number()) < 1e-12;
        symbols += ok;
        CHECK(ok);
    }
    for (const auto& [key, want] : r["openweather"].members()) {
        const std::string id = key.substr(0, key.size() - 1);
        CHECK(weather::openweather_symbol(Value::make_number(std::atof(id.c_str())), "01" + key.substr(key.size() - 1)) == want.string());
    }
    for (const auto& [key, want] : r["weatherapi"].members()) {
        const size_t slash = key.find('/');
        CHECK(weather::weatherapi_symbol(Value::make_number(std::atof(key.substr(0, slash).c_str())),
                                         Value::make_number(std::atof(key.substr(slash + 1).c_str()))) == want.string());
    }
    // Each service's forecast read into hours, as Standard reads it.
    const double now = 1796626800;
    std::map<std::string, std::vector<weather::Hour>> parsed;
    for (const auto& [name, doc] : r["docs"].members()) {
        std::vector<weather::Hour> hours;
        const bool ok = name == "weatherapi" ? weather::parse_weatherapi(doc, now, hours)
                                             : weather::parse_openweather(doc[0], doc[1], now, hours);
        REQUIRE(ok);
        CHECK(same(weather::hours_json(hours), r["hours"][name]));
        parsed[name] = hours;
    }
    // Summed up, told and said, as Standard does.
    int sums = 0;
    for (const auto& s : r["summaries"].items()) {
        const Value got = weather::summary(parsed[s["forecast"].string()], "Perth", s["t"].number(), s["units"].string());
        const bool ok = same(got, s["summary"]) && weather::describe(got) == s["described"].string() &&
                        weather::spoken(got) == s["spoken"].string();
        sums += ok;
        CHECK(ok);
        if (!ok) std::printf("  %s\n  Standard: %s\n", weather::describe(got).c_str(), s["described"].string().c_str());
    }
    for (const auto& f : r["refused"].items()) {
        bool key = false;
        CHECK(weather::refused(f["provider"].string(), static_cast<int>(f["status"].number()), f["body"].string(), key) ==
              f["message"].string());
        CHECK(key == f["key_refused"].boolean());
    }
    std::printf("  %d symbols, %d summaries alike with Standard's\n", symbols, sums);
}

TEST(weather_zones_and_towns_as_standard) {
    const Value& r = recording();
    for (const auto& [zone, want] : r["zones"].members()) {
        const auto info = weather::zone_info(zone, tables());
        if (want["info"].is_null()) {
            CHECK(!info);
        } else {
            REQUIRE(info);
            CHECK(info->name == want["info"]["name"].string());
            CHECK(std::fabs(info->latitude - want["info"]["latitude"].number()) < 1e-9);
            CHECK(std::fabs(info->longitude - want["info"]["longitude"].number()) < 1e-9);
            CHECK(info->countries.size() == want["info"]["countries"].size());
        }
        CHECK(weather::guess_units(zone, tables()) == want["units"].string());
        CHECK(weather::guess_12_hour(zone, tables()) == want["twelve"].boolean());
    }
    weather::Places places(bytes(places_gz()));
    int alike = 0;
    for (const auto& q : r["search"].items()) {
        const auto found = places.search(q["q"].string(), q["zone"].string(), tables());
        Value list = Value::make_array();
        for (const auto& f : found) list.push(f);
        const bool ok = same(list, q["found"]);
        alike += ok;
        CHECK(ok);
        if (!ok) std::printf("  \"%s\": %s\n  Standard: %s\n", q["q"].string().c_str(), json::dump(list).substr(0, 300).c_str(),
                             json::dump(q["found"]).substr(0, 300).c_str());
    }
    CHECK(places.countries() == static_cast<size_t>(r["countries"].number()));
    std::printf("  %d of %zu searches alike with Standard's\n", alike, r["search"].size());
}

TEST(weather_kept_and_asked_for_as_standards_is) {
    const Value& flow = recording()["flow"];
    const std::string folder = check::scratch("lite-weather");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    Scripted net;
    std::map<std::string, std::string> keys;
    weather::Weather w(folder, net, [&](const std::string& name) { return keys.count(name) ? keys[name] : ""; }, tables(),
                       "lite-recording");
    const std::string zone = flow["zone"].string();
    int alike = 0;
    for (const auto& step : flow["steps"].items()) {
        keys.clear();
        for (const auto& [k, v] : step["keys"].members()) keys[k] = v.string();
        net.answers.clear();
        for (const auto& a : step["answers"].items()) net.answers.push_back(a);
        net.asked.clear();
        const Value& settings = step["settings"];
        const double t = step["t"].number();
        const std::atomic<bool> stop{false};
        bool got = false;
        if (step["refreshed"].boolean()) got = w.refresh(settings, zone, t, stop).is_object();
        Value asked = Value::make_array();
        for (std::string url : net.asked) {
            for (const auto& [name, key] : keys)
                for (size_t at; !key.empty() && (at = url.find(key)) != std::string::npos;) url.replace(at, key.size(), "KEY");
            asked.push(Value::make_string(url));
        }
        bool ok = true;
        auto expect = [&](bool c, const char* what) {
            if (!c) std::printf("  \"%s\": %s differs\n", step["step"].string().c_str(), what);
            ok = ok && c;
        };
        expect(same(asked, step["asked"]), "what was asked");
        expect(got == step["got"].boolean(), "the forecast got");
        expect(w.on(settings) == step["on"].boolean(), "on");
        expect(same(w.place(settings, zone), step["place"]), "the place");
        expect(w.units(settings, zone) == step["units"].string(), "the units");
        expect(w.due(settings, zone, t) == step["due"].boolean(), "due");
        expect(w.cached(settings, zone, t).is_object() == step["cached"].boolean(), "kept");
        expect(w.problem(settings, zone) == step["problem"].string(), "the problem");
        expect(same(w.now(settings, zone, t), step["now"]), "the weather now");
        alike += ok;
        CHECK(ok);
    }
    std::filesystem::remove_all(folder);
    std::printf("  %d of %zu steps alike with Standard's\n", alike, flow["steps"].size());
}

#include "fakes.hpp"
#include "lite/core/device.hpp"
#include "lite/core/web.hpp"

TEST(weather_on_the_page_with_the_day) {
    using namespace fakes;
    const Value& r = recording();
    const std::string folder = check::scratch("lite-weather-page");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    {
        FakeNet net;
        Lines lines;
        StageLink stage;
        stage.set_send(lines.sender());
        Speaker speaker{nullptr, kOutputLatency, false};
        FileSecrets secrets(folder + "/secrets.json");
        Device device(Device::Parts{folder + "/data", &secrets, &net, &speaker, &stage, nullptr, bytes(places_gz()), tables(), "lite-test"});
        double now = 1796626800;
        device.clock = [&] { return now; };
        Web web(device, folder + "/data", nullptr);
        web.clock = [&] { return now; };
        std::string cookie;
        auto call = [&](const std::string& method, const std::string& target, const std::string& body = "") {
            HttpRequest q;
            q.method = method;
            const size_t at = target.find('?');
            q.path = target.substr(0, at);
            q.query = at == std::string::npos ? "" : target.substr(at + 1);
            q.body = body;
            q.remote = "192.168.1.20";
            q.headers["x-companion"] = "1";
            if (!cookie.empty()) q.headers["cookie"] = std::string(Web::kSessionCookie) + "=" + cookie;
            HttpResponse out = web.handle(q);
            for (const auto& [name, value] : out.headers)
                if (name == "Set-Cookie") cookie = value.substr(value.find('=') + 1, value.find(';') - value.find('=') - 1);
            return out;
        };
        auto json_of = [](const HttpResponse& out) {
            Value v;
            json::parse(out.body, v);
            return v;
        };
        REQUIRE(call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
        // The time zone, from the phone: an older name some browsers give is taken as the tables write it.
        CHECK(json_of(call("POST", "/api/timezone", "{\"zone\":\"Asia/Calcutta\"}"))["timezone"].string() == "Asia/Kolkata");
        CHECK(call("POST", "/api/timezone", "{\"zone\":\"Mars/Olympus_Mons\"}").body == "unknown time zone: Mars/Olympus_Mons");
        REQUIRE(call("POST", "/api/timezone", "{\"zone\":\"Australia/Perth\"}").status == 200);
        // Finding the town: on the device, as Standard finds it.
        const Value found = json_of(call("GET", "/api/places?q=perth"));
        REQUIRE(found["places"].size() > 1);
        CHECK(found["places"][0]["label"].string() == "Perth, Western Australia, Australia");
        CHECK(json_of(call("GET", "/api/places?q=S%C3%A3o+Paulo"))["places"][0]["name"].string() == "São Paulo");
        // The weather: not until a service, its key and a town are chosen.
        CHECK(call("POST", "/api/weather/check").body == "choose a weather service first");
        REQUIRE(call("PUT", "/api/settings", "{\"weather\":{\"provider\":\"openweather\",\"units\":\"celsius\",\"place\":" +
                                                 json::dump(found["places"][0]) + "}}").status == 200);
        CHECK(call("POST", "/api/weather/check").body == "add the weather service's key first");
        REQUIRE(call("PUT", "/api/keys/openweather", "{\"value\":\"ow-key-not-real-1234\"}").status == 200);
        net.set([&r](const Request& q) -> FakeNet::Canned {
            const Value& docs = r["docs"]["openweather"];
            if (q.url.find("/data/2.5/weather?") != std::string::npos) return {200, {json::dump(docs[0])}};
            if (q.url.find("/data/2.5/forecast?") != std::string::npos) return {200, {json::dump(docs[1])}};
            return {404, {"{}"}};
        });
        const Value day = json_of(call("POST", "/api/weather/check"));
        CHECK(day["weather"]["now"]["temp"].number() == 12 && day["weather"]["place"].string() == "Perth");
        CHECK(day["weather_said"].string().rfind("The weather in Perth (degrees Celsius): 12 and sunny now", 0) == 0);
        CHECK(day["timezone"].string() == "Australia/Perth" && day["twelve_hour"].boolean() && day["problem"].string().empty());
        // Only the place, rounded, and the key went to the service.
        bool rounded = false;
        for (const auto& q : net.requests()) rounded = rounded || q.url.find("lat=-31.95&lon=115.86&units=metric&appid=ow-key-not-real-1234") != std::string::npos;
        CHECK(rounded);
        // Christmas Day: special, and festive.
        now = 1798156800 + 9 * 3600;   // 25 December 2026, 09:00 UTC (the login has long ended: in again)
        CHECK(call("GET", "/api/day").status == 401);
        REQUIRE(call("POST", "/api/login", "{\"password\":\"long enough\"}").status == 200);
        const Value christmas = json_of(call("GET", "/api/day"));
        REQUIRE(christmas["specials"].size() == 1);
        CHECK(christmas["specials"][0]["what"].string() == "Christmas Day" && christmas["festive"].string() == "snowy");
        // Wake-ups and timers on the page.
        REQUIRE(call("PUT", "/api/settings", "{\"alarms\":{\"wake_ups\":[{\"id\":\"w1\",\"time\":\"07:00\",\"label\":\"work\",\"days\":[0,1,2,3,4]}]}}").status == 200);
        const Value next = json_of(call("GET", "/api/day"))["next_wake_up"];
        CHECK(next["label"].string() == "work" && next["at"].number() == 1798156800 + 3 * 86400 + 7 * 3600);
        CHECK(call("DELETE", "/api/timers/pasta").body == "there is no such timer or alarm");
        CHECK(json_of(call("POST", "/api/alarms/stop"))["stopped"].boolean(true) == false);
    }
    std::filesystem::remove_all(folder);
}
