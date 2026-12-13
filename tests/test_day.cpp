// The owner's day (core/src/lite/core/day.*), against a recording of Standard's own (fixtures/day.json, made by
// tools/record_standard/record_day.py): Easter for two centuries; what is special about every day of a year and a
// half, with seven sets of settings and four arrival days; the time in words for every minute of a day; 420 lines
// said when an alarm rings without the language model; the hints; hours within spans; and a week of daily wake-ups
// looked at every minute (with two restarts), and the next one at 160 moments.
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <map>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/day.hpp"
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
        host::read_text(check::fixture("day.json"), text);
        Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

}  // namespace

TEST(day_easter_and_special_days_as_standard) {
    const Value& r = recording();
    REQUIRE(r["easter"].size() == 201);
    for (int y = 1950; y <= 2150; ++y) CHECK(day::easter(y).iso() == r["easter"][static_cast<size_t>(y - 1950)].string());
    // Every day: what Standard found (nothing, where it recorded nothing).
    std::map<std::string, const Value*> found;
    for (const auto& e : r["special"].items())
        found[e["day"].string() + "|" + std::to_string(static_cast<int>(e["settings"].number())) + "|" +
              (e["arrived"].is_string() ? e["arrived"].string() : "")] = &e;
    const char* arrivals[] = {"", "2026-01-15", "2025-12-25", "2024-02-29"};
    int days = 0, alike = 0;
    for (int n = 0; n < 550; ++n) {
        const Date d = Date{2026, 1, 1}.plus(n);
        for (size_t s = 0; s < r["settings"].size(); ++s) {
            for (const char* a : arrivals) {
                const auto got = day::specials(d, r["settings"][s], *a ? Date::parse(a) : std::nullopt);
                const auto it = found.find(d.iso() + "|" + std::to_string(s) + "|" + a);
                ++days;
                if (it == found.end()) {
                    CHECK(got.empty());
                    alike += got.empty();
                    continue;
                }
                const Value& want = (*it->second)["special"];
                bool same = got.size() == want.size();
                for (size_t i = 0; same && i < got.size(); ++i)
                    same = got[i].kind == want[i]["kind"].string() && got[i].what == want[i]["what"].string() &&
                           got[i].line == want[i]["line"].string() && got[i].background == want[i]["background"].string();
                const Value& festive = (*it->second)["festive"];
                same = same && day::festive(got, r["settings"][s]) == (festive.is_string() ? festive.string() : "");
                CHECK(same);
                if (!same && got.size()) std::printf("  %s: %s / Standard: %s\n", d.iso().c_str(), got[0].line.c_str(), json::dump(want).c_str());
                alike += same;
            }
        }
    }
    std::printf("  %d of %d days alike with Standard's\n", alike, days);
}

TEST(day_the_time_said_and_what_rings_as_standard) {
    const Value& r = recording();
    const double base = 1796601600;   // Monday 7 December 2026, midnight UTC
    REQUIRE(r["words"].size() == 1440);
    int words = 0;
    for (int m = 0; m < 1440; ++m) words += day::time_in_words(base + 60 * m) == r["words"][static_cast<size_t>(m)].string();
    CHECK(words == 1440);
    int lines = 0;
    for (const auto& l : r["lines"].items()) {
        const std::string got = day::ring_line(l["kind"].string(), l["label"].string(), l["t"].number(), l["name"].string(),
                                               static_cast<int>(l["attempt"].number()), l["weather"].string());
        lines += got == l["line"].string();
        if (got != l["line"].string()) std::printf("  %s / Standard: %s\n", got.c_str(), l["line"].string().c_str());
    }
    CHECK(lines == static_cast<int>(r["lines"].size()));
    for (const auto& h : r["hints"].items()) CHECK(day::ring_hint(h["label"].string(), h["kind"].string()) == h["hint"].string());
    const int spans[][2] = {{22, 7}, {7, 22}, {0, 0}, {23, 0}, {0, 23}, {5, 12}, {12, 5}, {8, 8}};
    for (size_t s = 0; s < 8; ++s)
        for (int h = 0; h < 24; ++h)
            CHECK(day::within_hours(base + h * 3600 + 1800, spans[s][0], spans[s][1]) == r["within"][s][static_cast<size_t>(h)].boolean());
    int clock = 0;
    for (int m = 0; m < 1440; ++m) clock += day::clock_words(base + 60 * m) == r["clock_words"][static_cast<size_t>(m)].string();
    CHECK(clock == 1440);
    for (const char* kind : {"wake", "alarm", "timer"}) CHECK(day::ring_prompt(kind, "7:30 am", "the bins") == r["prompts"][kind].string());
    const day::Ringing ringing;
    for (const char* kind : {"wake", "alarm", "timer"}) {
        CHECK(ringing.times(kind) == static_cast<int>(r["ring"]["times"][kind].number()));
        CHECK(ringing.again(kind) == r["ring"]["again"][kind].number());
    }
    CHECK(ringing.louder == r["ring"]["louder"].number() && ringing.wait_quiet == r["ring"]["wait"].number() &&
          ringing.answer == r["ring"]["answer"].number() && day::kWakeLate == r["ring"]["late"].number());
    std::printf("  %d words, %d short times, %d lines alike with Standard's\n", words, clock, lines);
}

TEST(day_wake_ups_ring_as_standards_do) {
    const Value& r = recording()["wake_ups"];
    Value settings = Value::make_object(), alarms = Value::make_object();
    alarms.set("wake_ups", r["wake_ups"]);
    settings.set("alarms", alarms);
    const double base = 1796601600;
    Value rung = Value::make_object();
    std::vector<std::pair<double, std::vector<std::string>>> steps;
    for (int m = 0; m < 7 * 24 * 60; ++m) {
        const bool off = (m >= 2 * 1440 + 360 && m < 2 * 1440 + 423) || (m >= 3 * 1440 + 418 && m < 3 * 1440 + 426);
        if (off) continue;
        const auto got = day::wake_ups_due(settings, base + m * 60, rung);
        if (!got.empty()) steps.emplace_back(base + m * 60, got);
    }
    REQUIRE(steps.size() == r["rang"].size());
    for (size_t i = 0; i < steps.size(); ++i) {
        CHECK(steps[i].first == r["rang"][i]["t"].number());
        REQUIRE(steps[i].second.size() == r["rang"][i]["rang"].size());
        for (size_t k = 0; k < steps[i].second.size(); ++k) CHECK(steps[i].second[k] == r["rang"][i]["rang"][k].string());
    }
    int alike = 0;
    for (const auto& n : r["next"].items()) {
        const auto got = day::next_wake_up(settings, n["t"].number());
        const Value& want = n["next"];
        const bool same = want.is_null() ? !got : got && got->label == want["label"].string() && got->at == want["at"].number();
        alike += same;
        CHECK(same);
    }
    std::printf("  %zu wake-ups rung, %d of %zu next wake-ups alike with Standard's\n", steps.size(), alike, r["next"].size());
}

TEST(day_speaking_first_as_standard) {
    const Value& r = recording();
    CHECK(r["greeting"]["presence"].number() == day::kPresenceSeconds);
    CHECK(r["greeting"]["morning_hours"][0].number() == day::kMorningFrom && r["greeting"]["morning_hours"][1].number() == day::kMorningTo);
    int alike = 0, greeted = 0, mornings = 0;
    for (const auto& c : r["greetings"].items()) {
        Value settings = Value::make_object();
        settings.set("speak_first", r["greet_choices"][static_cast<size_t>(c["choices"].number())]);
        const double t = c["t"].number();
        const double last_turn = c["apart"].is_null() ? 0 : t - c["apart"].number();
        double last_greeting = 0;
        bool same = true;
        for (size_t k = 0; k < 2; ++k) {   // someone heard, then again a minute later
            const Value& want = c["tries"][k];
            const auto g = day::greeting(settings, t + 60.0 * static_cast<double>(k), last_turn, last_greeting);
            if (want["prompt"].is_null()) {
                same = same && !g.greet;
                continue;
            }
            same = same && g.greet && g.prompt == want["prompt"].string() && g.morning == want["event"]["morning"].boolean() &&
                   std::nearbyint(g.apart) == want["event"]["apart"].number() && want["listened"].boolean();
            greeted += k == 0 && g.greet;
            mornings += k == 0 && g.morning;
            if (g.greet) last_greeting = t + 60.0 * static_cast<double>(k);
        }
        if (!same) std::printf("  differs: choices %d at %.0f, %s apart\n", static_cast<int>(c["choices"].number()), t,
                               c["apart"].is_null() ? "never" : json::dump(c["apart"]).c_str());
        alike += same;
    }
    CHECK(alike == static_cast<int>(r["greetings"].size()));
    std::printf("  %d of %zu moments alike with Standard's (%d greeted, %d of them good mornings)\n", alike,
                r["greetings"].size(), greeted, mornings);
}


// The board's clock knows its time zone only as a POSIX rule (posix_zones.inc, from tzdata): every zone in the tables
// has one, and through this computer's C library each rule gives the same local times over a year as the zone's own
// tables do (tzdata 2026e: all of them; a later release may hold changes a POSIX rule cannot, as Morocco's once did).
TEST(day_each_time_zone_has_the_rule_the_board_reads) {
    CHECK(posix_zone("Australia/Brisbane") == "AEST-10");
    CHECK(posix_zone("Australia/Sydney") == "AEST-10AEDT,M10.1.0,M4.1.0/3");
    CHECK(posix_zone("Europe/London") == "GMT0BST,M3.5.0/1,M10.5.0");
    CHECK(posix_zone("UTC") == "UTC0" && posix_zone("") == "UTC0" && posix_zone("Mars/Olympus") == "UTC0");
    std::string tables, text;
    for (const char* name : {"zone1970.tab", "zone.tab"}) {
        REQUIRE(host::read_text(std::string(LITE_FIXTURES) + "/../third_party/tzdata/" + name, text));
        tables += text;
    }
    std::vector<std::string> zones;
    for (size_t at = 0; at < tables.size();) {
        size_t end = tables.find('\n', at);
        if (end == std::string::npos) end = tables.size();
        const std::string line = tables.substr(at, end - at);
        at = end + 1;
        if (line.empty() || line[0] == '#') continue;
        const size_t a = line.find('\t'), b = line.find('\t', a + 1), c = line.find('\t', b + 1);
        zones.push_back(line.substr(b + 1, c == std::string::npos ? std::string::npos : c - b - 1));
    }
    std::sort(zones.begin(), zones.end());
    zones.erase(std::unique(zones.begin(), zones.end()), zones.end());
    REQUIRE(zones.size() > 400);
    for (const std::string& zone : zones) CHECK(posix_zone(zone) != "UTC0" || zone.rfind("Etc/", 0) == 0);
    // Compared only where this computer's tzdata is the release the tables (and so the rules) are from.
    std::string version, pinned;
    host::read_text("/usr/share/zoneinfo/tzdata.zi", version);
    REQUIRE(host::read_text(std::string(LITE_FIXTURES) + "/../third_party/tzdata/PINNED.md", pinned));
    const size_t v = pinned.find("tzdata 20");
    REQUIRE(v != std::string::npos);
    const std::string release = pinned.substr(v + 7, 5);
    if (version.rfind("# version " + release, 0) != 0) {
        std::printf("  rules not compared: this computer's tzdata is not %s\n", release.c_str());
        return;
    }
    const char* before = std::getenv("TZ");
    const std::string kept = before ? before : "";
    size_t compared = 0;
    std::vector<std::string> differ;
    for (const std::string& zone : zones) {
        const std::string rule(posix_zone(zone));
        bool same = true;
        for (std::time_t t = 1798761600; t < 1798761600 + 366 * 86400; t += 86400 * 3 + 3600) {   // 2027, every 3 days
            std::tm by_rule{}, by_table{};
            setenv("TZ", rule.c_str(), 1);
            tzset();
            localtime_r(&t, &by_rule);
            setenv("TZ", (":" + zone).c_str(), 1);
            tzset();
            localtime_r(&t, &by_table);
            same = same && by_rule.tm_hour == by_table.tm_hour && by_rule.tm_min == by_table.tm_min &&
                   by_rule.tm_mday == by_table.tm_mday;
        }
        ++compared;
        if (!same) differ.push_back(zone);
    }
    if (before) setenv("TZ", kept.c_str(), 1);
    else unsetenv("TZ");
    tzset();
    std::string list;
    for (const auto& z : differ) list += z + " ";
    std::printf("  %zu zones compared over 2027; differing: %s\n", compared, list.empty() ? "none" : list.c_str());
    CHECK(differ.empty());
}
