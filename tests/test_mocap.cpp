// Gestures from a phone's landmarks (core/src/lite/core/mocap.*: the main project's mocap.py and phone_record.py,
// ported), against Standard's own results (tools/record_standard/record_mocap.py, fixtures/mocap.json): what the phone
// is told to send; single frames' controls from face points, expression scores and body points; whole recordings
// made into clips (a nod, a shake, a wave, a shrug, a smile, a lean, people half out of the picture, a still person,
// slow and quick phones), with what each does in words and its library entry, mirrored and as an idle action; the
// recordings refused, in Standard's words; busy tracks thinned to the library's limit; gesture names; and the
// recording's one-time code.
#include <algorithm>
#include <cfloat>
#include <cmath>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/mocap.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

const Value& recording() {
    static Value v = [] {
        std::string text;
        host::read_text(check::fixture("mocap.json"), text);
        Value out;
        json::parse(text, out);
        return out;
    }();
    return v;
}

// Numbers alike to a hair (a 32-bit build keeps more bits along the way); objects with the same members in order.
bool alike(const Value& a, const Value& b, double tolerance = 1e-9) {
    if (a.is_number() && b.is_number()) return std::abs(a.number() - b.number()) <= tolerance * std::max(1.0, std::abs(b.number()));
    if (a.kind() != b.kind()) return false;
    if (a.is_string()) return a.string() == b.string();
    if (a.is_bool()) return a.boolean() == b.boolean();
    if (a.is_null()) return true;
    if (a.size() != b.size()) return false;
    if (a.is_array()) {
        for (size_t i = 0; i < a.size(); ++i)
            if (!alike(a[i], b[i], tolerance)) return false;
        return true;
    }
    auto& ma = const_cast<Value&>(a).members();
    auto& mb = const_cast<Value&>(b).members();
    for (size_t i = 0; i < ma.size(); ++i)
        if (ma[i].first != mb[i].first || !alike(ma[i].second, mb[i].second, tolerance)) return false;
    return true;
}

Value controls_json(const mocap::Controls& c) {
    Value out = Value::make_object();
    for (const auto& [k, v] : c) out.set(k, Value::make_number(v));
    return out;
}

// The same controls, whatever their order.
bool same_controls(const mocap::Controls& got, const Value& want) {
    if (got.size() != want.size()) return false;
    for (const auto& [k, v] : got) {
        const Value* w = want.find(k);
        if (!w || std::abs(w->number() - v) > 1e-9 * std::max(1.0, std::abs(v))) return false;
    }
    return true;
}

}  // namespace

TEST(mocap_frames_as_standards_are) {
    const Value& r = recording();
    REQUIRE(r.is_object());
    CHECK(alike(mocap::layout(), r["layout"]));
    int alike_frames = 0;
    for (const Value& f : r["frames"].items()) {
        mocap::Controls got;
        if (f.find("face")) {
            std::map<int, std::pair<double, double>> face;
            for (size_t i = 0; i < mocap::kFacePoints.size(); ++i)
                face[mocap::kFacePoints[i]] = {f["face"][i][0].number() * 720, f["face"][i][1].number() * 1280};
            got = mocap::frame_controls(&face, nullptr, nullptr);
        } else if (f.find("blend")) {
            std::map<std::string, double> blend;
            for (size_t i = 0; i < mocap::kBlendshapes.size(); ++i) blend[mocap::kBlendshapes[i]] = f["blend"][i].number();
            got = mocap::frame_controls(nullptr, &blend, nullptr);
        } else {
            std::map<std::string, std::array<double, 4>> pose;
            for (size_t i = 0; i < mocap::kPose.size(); ++i) {
                const Value& p = f["pose"][i];
                pose[mocap::kPose[i].first] = {p[0].number() * 720, p[1].number() * 1280, p[2].number() * 720, p[3].number()};
            }
            got = mocap::frame_controls(nullptr, nullptr, &pose);
        }
        const bool ok = same_controls(got, f["controls"]);
        alike_frames += ok;
        if (!ok) std::printf("  frame: %s / Standard: %s\n", json::dump(controls_json(got)).c_str(), json::dump(f["controls"]).c_str());
    }
    CHECK(static_cast<size_t>(alike_frames) == r["frames"].size());
    std::printf("  %d frames' controls as Standard's\n", alike_frames);
}

namespace {

// A track's value at a time: its keys joined by straight lines, as the stage plays them.
double value_at(const Value& keys, double t) {
    if (t <= keys[0][0].number()) return keys[0][1].number();
    for (size_t i = 1; i < keys.size(); ++i)
        if (t <= keys[i][0].number()) {
            const double t0 = keys[i - 1][0].number(), t1 = keys[i][0].number(), v0 = keys[i - 1][1].number(), v1 = keys[i][1].number();
            return t1 > t0 ? v0 + (v1 - v0) * (t - t0) / (t1 - t0) : v1;
        }
    return keys[keys.size() - 1][1].number();
}

// On a computer whose floating point keeps extra precision (32-bit x86's x87), the last bits of some sums and angles
// differ from Standard's, and a long recording's keys lying right at the thinning's tolerance (0.025) can go the other
// way: there, a clip must be the same movement within twice that tolerance (each thinning stays within it of the
// curve) and the thousandth keys are rounded to. Elsewhere (x86-64, as Standard's computers), the same keys.
constexpr bool kExtraPrecision = FLT_EVAL_METHOD != 0;
constexpr double kSameMovement = 2 * 0.025 + 1e-3;

// The most two sets of tracks differ as movements (every 1/120 s), or 1 if they move different controls.
double movement_gap(const Value& got, const Value& standard) {
    if (got.size() != standard.size()) return 1;
    double worst = 0;
    for (const auto& [name, keys] : const_cast<Value&>(standard).members()) {
        if (!got.find(name)) return 1;
        const Value& mine = got[name];
        const double end = std::max(mine[mine.size() - 1][0].number(), keys[keys.size() - 1][0].number());
        for (double t = 0; t <= end + 1e-9; t += 1.0 / 120) worst = std::max(worst, std::abs(value_at(mine, t) - value_at(keys, t)));
    }
    return worst;
}

}  // namespace

TEST(mocap_recordings_made_into_clips_as_standards_are) {
    const Value& r = recording();
    int made = 0, refused = 0;
    for (const Value& c : r["clips"].items()) {
        mocap::Tracks tracks;
        std::vector<std::string> moves;
        std::string why;
        const bool ok = mocap::make_clip(c["payload"], tracks, moves, why);
        if (c.find("refused")) {
            const bool good = !ok && why == c["refused"].string();
            refused += good;
            if (!good) std::printf("  %s: %s / Standard refused: %s\n", c["name"].string().c_str(), ok ? "made" : why.c_str(),
                                   c["refused"].string().c_str());
            continue;
        }
        REQUIRE(ok);
        Value said = Value::make_array();
        for (const auto& m : moves) said.push(Value::make_string(m));
        // Keys are rounded to thousandths, as Standard rounds them: the same, but for a key a hair from a half.
        bool good = alike(mocap::tracks_json(tracks), c["tracks"], 1.01e-3) && alike(said, c["moves"]) &&
                    alike(mocap::entry(tracks), c["entry"], 1.01e-3) && alike(mocap::entry(tracks, true), c["mirrored"], 1.01e-3) &&
                    alike(mocap::entry(tracks, false, "idle", "a little stretch"), c["idle"], 1.01e-3);
        if (!good && kExtraPrecision) {
            const auto same_entry = [](Value mine, Value standard) {
                const double gap = movement_gap(mine["tracks"], standard["tracks"]);
                mine.erase("tracks");
                standard.erase("tracks");
                return gap <= kSameMovement && alike(mine, standard);
            };
            good = alike(said, c["moves"]) && movement_gap(mocap::tracks_json(tracks), c["tracks"]) <= kSameMovement &&
                   same_entry(mocap::entry(tracks), c["entry"]) && same_entry(mocap::entry(tracks, true), c["mirrored"]) &&
                   same_entry(mocap::entry(tracks, false, "idle", "a little stretch"), c["idle"]);
        }
        made += good;
        if (!good) std::printf("  %s: %s / Standard: %s\n", c["name"].string().c_str(), json::dump(mocap::tracks_json(tracks)).substr(0, 300).c_str(),
                               json::dump(c["tracks"]).substr(0, 300).c_str());
        // And exactly alike, key for key, nearly everywhere.
        size_t keys = 0, exact = 0;
        const Value got = mocap::tracks_json(tracks);
        for (const auto& [name, list] : const_cast<Value&>(c["tracks"]).members())
            for (size_t i = 0; i < list.size() && got.find(name) && i < got[name].size(); ++i, ++keys)
                exact += got[name][i][0].number() == list[i][0].number() && got[name][i][1].number() == list[i][1].number();
        if (exact * 100 < keys * 99)
            std::printf("  %s: %zu of %zu keys exact, the movement within %.4f of Standard's\n", c["name"].string().c_str(), exact,
                        keys, movement_gap(got, c["tracks"]));
        CHECK(kExtraPrecision || exact * 100 >= keys * 99);
    }
    for (const Value& b : r["refused"].items()) {
        if (b["payload"].is_null()) continue;   // a number JSON cannot hold (NaN)
        mocap::Tracks tracks;
        std::vector<std::string> moves;
        std::string why;
        const bool ok = mocap::make_clip(b["payload"], tracks, moves, why);
        const bool good = !ok && why == b["refused"].string();
        refused += good;
        if (!good) std::printf("  %s: %s / Standard: %s\n", b["label"].string().c_str(), ok ? "made" : why.c_str(), b["refused"].string().c_str());
    }
    int expected = 0;
    for (const Value& c : r["clips"].items()) expected += c.find("refused") != nullptr;
    for (const Value& b : r["refused"].items()) expected += !b["payload"].is_null();
    CHECK(refused == expected);
    std::printf("  %d recordings made into clips as Standard's, %d refused in its words\n", made, refused);
    CHECK(made == static_cast<int>(r["clips"].size()) - std::count_if(r["clips"].items().begin(), r["clips"].items().end(),
                                                                      [](const Value& c) { return c.find("refused") != nullptr; }));
    CHECK(made >= 15);
}

TEST(mocap_busy_tracks_thinned_and_names_as_standards_are) {
    const Value& r = recording();
    const mocap::Tracks busy = mocap::tracks_of(r["fit"]["tracks"]);
    CHECK(alike(mocap::tracks_json(mocap::fit_keys(busy)), r["fit"]["kept"], 1e-12));
    for (const auto& [label, name] : const_cast<Value&>(r["names"]).members()) CHECK(mocap::gesture_name(label) == name.string());
    CHECK(mocap::gesture_name("") == r["names_none"].string());
}

TEST(mocap_a_recording_is_opened_by_its_code_for_half_an_hour) {
    mocap::Recorder rec;
    double now = 1000;
    auto& s = rec.start(now);
    CHECK(s.code.size() == 6 && s.code.find_first_not_of("ABCDEFGHJKMNPQRSTUVWXYZ23456789") == std::string::npos);
    const std::string code = s.code;
    std::string why;
    bool locked = false;
    // Typed in small letters, with spaces: still the code.
    std::string typed = code.substr(0, 3) + " " + code.substr(3);
    for (char& c : typed) c = static_cast<char>(std::tolower(c));
    CHECK(rec.find(typed, now, why, locked) != nullptr);
    CHECK(!rec.find("WRONG1", now, why, locked) && !locked);
    CHECK(why == "this link has ended: ask for a new one on the device's settings page (Animation tab)");
    // Too many wrong ones in a minute: none is accepted for a while, not even the right one.
    for (int i = 0; i < 30; ++i) rec.find("WRONG" + std::to_string(i), now, why, locked);
    CHECK(!rec.find(code, now, why, locked) && locked && why == "too many wrong codes: wait a minute, then open the link again");
    now += 61;
    CHECK(rec.find(code, now, why, locked) != nullptr);
    // A new link ends the old one; half an hour ends it too.
    const std::string second = rec.start(now).code;
    CHECK(second == code || !rec.find(code, now, why, locked));
    CHECK(rec.find(second, now, why, locked) != nullptr);
    now += 30 * 60;
    CHECK(!rec.find(second, now, why, locked) && rec.current(now) == nullptr);
}

// ----- the QR code the settings page shows for a phone (core/src/lite/core/qr.*: Nayuki's QR Code generator, drawn
// as an SVG picture). A picture of it from the page check decodes to the link (checked with OpenCV's reader).

#include <cstdio>
#include <set>

#include "lite/core/qr.hpp"

TEST(mocap_the_qr_code_for_a_phones_link) {
    const std::string svg = core::qr_svg("http://192.168.1.30:8080/r/ABCDEF");
    // 33 characters: version 3 (29 modules a side) at medium error correction, with a border of 4.
    CHECK(svg.starts_with("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 37 37\" width=\"200\" height=\"200\""));
    std::set<std::pair<int, int>> dark;
    for (size_t at = svg.find("d=\"M"); at != std::string::npos && at < svg.size(); at = svg.find('M', at + 1)) {
        int x = 0, y = 0;
        if (std::sscanf(svg.c_str() + at + (svg[at] == 'd' ? 3 : 0) + 1, "%d,%d", &x, &y) == 2) dark.insert({x, y});
    }
    CHECK(dark.size() > 300 && dark.size() < 29 * 29);
    // The three finder squares in their corners: a dark ring, a light ring, a dark 3 by 3 middle.
    int alike = 0;
    for (const auto& [cx, cy] : {std::pair{4, 4}, std::pair{4 + 29 - 7, 4}, std::pair{4, 4 + 29 - 7}})
        for (int dy = 0; dy < 7; ++dy)
            for (int dx = 0; dx < 7; ++dx) {
                const bool ring = dx == 0 || dy == 0 || dx == 6 || dy == 6, middle = dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4;
                alike += dark.count({cx + dx, cy + dy}) == static_cast<size_t>(ring || middle);
            }
    CHECK(alike == 3 * 49);
    CHECK(std::none_of(dark.begin(), dark.end(), [](const auto& p) { return p.first < 4 || p.second < 4 || p.first >= 33 || p.second >= 33; }));
    CHECK(core::qr_svg(std::string(3000, 'a')).empty());   // more than any QR code holds
    CHECK(core::qr_svg("x", 120).find("width=\"120\"") != std::string::npos);
}
