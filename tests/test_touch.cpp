// Touch on the screen and its effects (touch.hpp, fx.hpp): Standard's own tests of its touch edition
// (stage/src/touch.rs and fx.rs), ported, and the stage taking fingers on a real character.
#include <cmath>

#include "check.hpp"
#include "image.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/touch.hpp"
#include "lite/fx.hpp"
#include "lite/stage.hpp"

using namespace lite;

namespace {

TouchSample down(float x, float y, uint64_t id = 1) { return {id, TouchPhase::Down, x, y}; }
TouchSample mv(float x, float y, uint64_t id = 1) { return {id, TouchPhase::Move, x, y}; }
TouchSample up(float x, float y, uint64_t id = 1) { return {id, TouchPhase::Up, x, y}; }

TouchEngine engine() {
    TouchEngine e;
    TouchConfig c;
    c.enabled = true;
    e.set_config(c);
    return e;
}

std::string str(const json::Value& v) { return v.is_string() ? v.string() : ""; }

bool has(const std::vector<const char*>& list, std::string_view name) {
    for (const char* n : list)
        if (name == n) return true;
    return false;
}

std::unique_ptr<Puppet> load_puppet(const std::string& path) {
    std::vector<uint8_t> bytes;
    std::string error;
    if (!host::read_file(path, bytes)) return nullptr;
    return Puppet::load(bytes, error);
}

Library library() {
    std::string text, error;
    Library lib;
    host::read_text(check::shared("stage/motions/library.json"), text);
    Library::parse(text, lib, error);
    return lib;
}

void send(Stage& stage, const std::string& line) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    REQUIRE(parse_command_line(line, at, out, error));
    for (const auto& c : out) stage.handle(c);
}

}  // namespace

TEST(touch_is_off_until_the_core_turns_it_on) {
    TouchEngine e;
    FxState fx(1);
    CHECK(!e.config().enabled);
    const auto o = e.on_sample(down(0.5f, 0.2f), true, fx);
    CHECK(o.events.empty() && !o.wake_screen && o.reactions.empty());   // a device without touch never reacts
    e.on_sample(up(0.5f, 0.2f), false, fx);
    CHECK(fx.count() == 0);
}

TEST(touch_zones_come_from_the_character) {
    const Regions r;
    CHECK(r.zone(0.5f, 0.1f) == Zone::Head && r.zone(0.5f, 0.3f) == Zone::Face && r.zone(0.5f, 0.7f) == Zone::Body);
    CHECK(r.zone(0.05f, 0.4f) == Zone::Background && r.zone(0.5f, 0.19f) == Zone::Head);   // the hairline
    // A character standing to the right and small: its own boxes, through its camera.
    const Regions placed = Regions::from_boxes({300, 100, 500, 300}, {340, 180, 460, 300}, {250, 300, 550, 900}, {200, 500}, 0.5f, 1000, 1000);
    CHECK(std::fabs(placed.head[0] - 0.55f) < 1e-4f && std::fabs(placed.head[1] - 0.3f) < 1e-4f);
    CHECK(placed.zone(0.6f, 0.32f) == Zone::Head && placed.zone(0.6f, 0.38f) == Zone::Face && placed.zone(0.6f, 0.6f) == Zone::Body);
    CHECK(placed.zone(0.3f, 0.38f) == Zone::Background);   // where the fixed zones would have put a face
    CHECK(std::fabs(placed.eyes.first - 0.6f) < 1e-4f);
}

TEST(touching_a_sleeping_screen_wakes_it_and_does_nothing_else) {
    TouchEngine e = engine();
    FxState fx(1);
    auto o = e.on_sample(down(0.5f, 0.3f), true, fx);
    CHECK(o.wake_screen && o.poke_director);
    REQUIRE(!o.events.empty());
    CHECK(str(o.events[0]["event"]) == "touch_wake" && o.reactions.size() == 1 && std::string_view(o.reactions[0]) == "touch_wake");
    o = e.on_sample(up(0.5f, 0.3f), false, fx);
    CHECK(o.events.empty() && o.reactions.empty());   // lifting the waking finger is not a poke
}

TEST(touch_stroking_the_head_is_a_pat_with_hearts_and_a_pleased_look) {
    TouchEngine e = engine();
    FxState fx(2);
    e.on_sample(down(0.45f, 0.1f), false, fx);
    std::vector<json::Value> events;
    std::vector<const char*> reactions;
    for (auto [x, y] : {std::pair{0.52f, 0.1f}, {0.58f, 0.11f}, {0.48f, 0.1f}, {0.42f, 0.11f}, {0.55f, 0.1f}}) {
        e.tick(0.08f, fx);
        const auto o = e.on_sample(mv(x, y), false, fx);
        events.insert(events.end(), o.events.begin(), o.events.end());
        reactions.insert(reactions.end(), o.reactions.begin(), o.reactions.end());
    }
    REQUIRE(events.size() == 1);   // one event a stroke
    CHECK(str(events[0]["kind"]) == "pet" && str(events[0]["zone"]) == "head");
    CHECK(has(reactions, "headpat") && fx.count() > 1);
    Controls pose;
    e.tick(0.1f, fx);
    e.apply_pose(pose);
    CHECK(pose.smile > 0.2f && pose.eye_smile > 0.2f && pose.cheek > 0.2f);
    e.on_sample(up(0.55f, 0.1f), false, fx);
    for (int i = 0; i < 40; ++i) e.tick(0.05f, fx);
    Controls after;
    e.apply_pose(after);
    CHECK(after.smile < 0.05f);   // the pleased look fades when the hand lifts
}

TEST(touch_a_long_press_on_the_head_is_a_pat_and_elsewhere_a_long_press) {
    TouchEngine e = engine();
    FxState fx(3);
    e.on_sample(down(0.5f, 0.1f), false, fx);
    TouchOutput out;
    for (int i = 0; i < 8; ++i) {
        const auto o = e.tick(0.1f, fx);
        out.events.insert(out.events.end(), o.events.begin(), o.events.end());
        out.reactions.insert(out.reactions.end(), o.reactions.begin(), o.reactions.end());
    }
    REQUIRE(out.events.size() == 1);
    CHECK(str(out.events[0]["kind"]) == "pet" && out.reactions.size() == 1 && std::string_view(out.reactions[0]) == "headpat");
    CHECK(e.on_sample(up(0.5f, 0.1f), false, fx).events.empty());
    e.on_sample(down(0.5f, 0.7f), false, fx);
    std::vector<json::Value> events;
    for (int i = 0; i < 8; ++i) {
        const auto o = e.tick(0.1f, fx);
        events.insert(events.end(), o.events.begin(), o.events.end());
    }
    REQUIRE(!events.empty());
    CHECK(str(events[0]["kind"]) == "long_press" && str(events[0]["zone"]) == "body");
}

TEST(touch_a_poke_on_the_face_blinks_and_the_eyes_follow_the_finger) {
    TouchEngine e = engine();
    FxState fx(3);
    e.on_sample(down(0.6f, 0.3f), false, fx);
    e.tick(0.06f, fx);
    auto o = e.on_sample(up(0.6f, 0.3f), false, fx);
    CHECK(o.blink);
    REQUIRE(!o.events.empty());
    CHECK(str(o.events[0]["kind"]) == "poke" && str(o.events[0]["zone"]) == "face");
    CHECK(o.reactions.size() == 1 && std::string_view(o.reactions[0]) == "poke_surprised");
    for (int i = 0; i < 10; ++i) e.tick(0.04f, fx);
    Controls pose;
    e.apply_pose(pose);
    CHECK(pose.gaze_x > 0.1f);   // looks to its right, where the finger was
    // Pokes take turns.
    e.tick(1.0f, fx);
    e.on_sample(down(0.4f, 0.3f), false, fx);
    o = e.on_sample(up(0.4f, 0.3f), false, fx);
    CHECK(o.reactions.size() == 1 && std::string_view(o.reactions[0]) == "poke_giggle");
}

TEST(touch_a_double_tap_giggles_once) {
    TouchEngine e = engine();
    FxState fx(4);
    e.on_sample(down(0.5f, 0.6f), false, fx);
    e.tick(0.05f, fx);
    const auto first = e.on_sample(up(0.5f, 0.6f), false, fx);
    CHECK(!first.events.empty() && str(first.events[0]["kind"]) == "poke");
    e.tick(0.15f, fx);
    e.on_sample(down(0.51f, 0.61f), false, fx);
    e.tick(0.05f, fx);
    const auto second = e.on_sample(up(0.51f, 0.61f), false, fx);
    CHECK(!second.events.empty() && str(second.events[0]["kind"]) == "double_tap");
    CHECK(second.reactions.size() == 1 && std::string_view(second.reactions[0]) == "poke_giggle");
}

TEST(touch_an_open_panel_takes_every_touch_and_a_tap_outside_closes_it) {
    TouchEngine e = engine();
    FxState fx(4);
    TouchCapture c;
    c.modal = true;
    c.panel = Rect{0.05f, 0.45f, 0.95f, 0.98f};
    c.edge_swipe = false;
    e.set_capture(c);
    const auto d = e.on_sample(down(0.5f, 0.7f), false, fx);
    CHECK(!d.events.empty() && str(d.events[0]["event"]) == "ui_touch" && str(d.events[0]["target"]) == "panel");
    auto u = e.on_sample(up(0.5f, 0.7f), false, fx);
    bool tapped = false;
    for (const auto& ev : u.events) tapped = tapped || (str(ev["phase"]) == "tap" && str(ev["target"]) == "panel");
    CHECK(tapped && u.reactions.empty());
    // Over the character's face, outside the panel: closes it, and the character is not poked.
    e.on_sample(down(0.5f, 0.3f), false, fx);
    u = e.on_sample(up(0.5f, 0.3f), false, fx);
    CHECK(u.events.size() == 1 && str(u.events[0]["target"]) == "backdrop" && u.reactions.empty());
}

TEST(touch_dragging_in_the_panel_is_told_but_not_too_often) {
    TouchEngine e = engine();
    FxState fx(4);
    TouchCapture c;
    c.modal = true;
    c.panel = Rect{0.0f, 0.4f, 1.0f, 1.0f};
    c.edge_swipe = false;
    e.set_capture(c);
    e.on_sample(down(0.2f, 0.7f), false, fx);
    size_t moves = 0;
    for (int i = 0; i < 20; ++i) {
        e.tick(0.01f, fx);
        moves += e.on_sample(mv(0.2f + static_cast<float>(i) * 0.02f, 0.7f), false, fx).events.size();
    }
    CHECK(moves >= 5 && moves <= 8);
    const auto u = e.on_sample(up(0.6f, 0.7f), false, fx);
    bool swiped = false;
    for (const auto& ev : u.events) swiped = swiped || (str(ev["phase"]) == "swipe" && str(ev["dir"]) == "right");
    CHECK(swiped);
}

TEST(touch_the_pill_and_swipes_from_the_edges_open_the_controls) {
    TouchEngine e = engine();
    FxState fx(5);
    TouchCapture c;
    c.pill = Rect{0.32f, 0.91f, 0.68f, 0.98f};
    e.set_capture(c);
    e.on_sample(down(0.5f, 0.94f), false, fx);
    const auto o = e.on_sample(up(0.5f, 0.94f), false, fx);
    CHECK(!o.events.empty() && str(o.events[0]["target"]) == "pill" && str(o.events[0]["phase"]) == "tap");
    struct Swipe {
        float fx, fy, tx, ty;
        const char* dir;
    };
    for (const Swipe& s : {Swipe{0.15f, 0.95f, 0.16f, 0.84f, "up"}, Swipe{0.5f, 0.03f, 0.5f, 0.15f, "down"}, Swipe{0.03f, 0.5f, 0.16f, 0.51f, "right"}}) {
        e.on_sample(down(s.fx, s.fy), false, fx);
        const auto m = e.on_sample(mv(s.tx, s.ty), false, fx);
        CHECK(!m.events.empty() && str(m.events[0]["target"]) == "edge" && str(m.events[0]["dir"]) == s.dir);
        CHECK(e.on_sample(up(s.tx, s.ty), false, fx).events.empty());   // one swipe, told once
    }
    // Edges off (a panel's own swipes): the bottom of the screen is the character's.
    TouchCapture off;
    off.edge_swipe = false;
    e.set_capture(off);
    e.on_sample(down(0.5f, 0.95f), false, fx);
    const auto last = e.on_sample(up(0.5f, 0.95f), false, fx);
    CHECK(!last.events.empty() && str(last.events[0]["event"]) == "touch");
}

TEST(touch_two_fingers_pinch_and_swipe_and_lift_without_poking) {
    TouchEngine e = engine();
    FxState fx(6);
    e.on_sample(down(0.45f, 0.5f, 1), false, fx);
    e.on_sample(down(0.55f, 0.5f, 2), false, fx);
    const auto p = e.on_sample(mv(0.72f, 0.5f, 2), false, fx);
    CHECK(!p.events.empty() && str(p.events[0]["event"]) == "touch_pinch" && str(p.events[0]["dir"]) == "out");
    CHECK(e.on_sample(up(0.45f, 0.5f, 1), false, fx).events.empty());
    CHECK(e.on_sample(up(0.72f, 0.5f, 2), false, fx).events.empty());

    e.on_sample(down(0.6f, 0.45f, 10), false, fx);
    e.on_sample(down(0.65f, 0.55f, 11), false, fx);
    std::vector<json::Value> events;
    for (const TouchSample& s : {mv(0.51f, 0.45f, 10), mv(0.56f, 0.55f, 11), mv(0.42f, 0.45f, 10), mv(0.47f, 0.55f, 11)}) {
        const auto o = e.on_sample(s, false, fx);
        events.insert(events.end(), o.events.begin(), o.events.end());
    }
    REQUIRE(events.size() == 1);
    CHECK(str(events[0]["event"]) == "touch_swipe2" && str(events[0]["dir"]) == "left");
    e.on_sample(up(0.42f, 0.45f, 10), false, fx);
    e.on_sample(up(0.47f, 0.55f, 11), false, fx);
    CHECK(!e.touching());
}

TEST(touch_a_head_in_the_top_strip_can_still_be_stroked_and_the_strip_still_swipes) {
    TouchEngine e = engine();
    FxState fx(11);
    // A wide screen: the head reaches the top edge.
    Regions r;
    r.head = {0.4f, 0.02f, 0.6f, 0.2f};
    r.face = {0.44f, 0.08f, 0.56f, 0.2f};
    r.body = {0.3f, 0.2f, 0.7f, 1.0f};
    r.eyes = {0.5f, 0.12f};
    e.set_regions(r);
    e.on_sample(down(0.5f, 0.05f), false, fx);
    bool petted = false;
    for (float x : {0.53f, 0.56f, 0.52f, 0.47f, 0.44f, 0.5f}) {
        e.tick(0.05f, fx);
        for (const auto& ev : e.on_sample(mv(x, 0.05f), false, fx).events) petted = petted || (str(ev["kind"]) == "pet" && str(ev["zone"]) == "head");
    }
    CHECK(petted);
    e.on_sample(up(0.5f, 0.05f), false, fx);
    // Beside the head, the strip opens the status sheet.
    e.on_sample(down(0.2f, 0.03f), false, fx);
    auto o = e.on_sample(mv(0.21f, 0.15f), false, fx);
    CHECK(!o.events.empty() && str(o.events[0]["target"]) == "edge" && str(o.events[0]["dir"]) == "down");
    e.on_sample(up(0.21f, 0.15f), false, fx);
    // And from the head too, straight down.
    e.on_sample(down(0.5f, 0.05f), false, fx);
    o = e.on_sample(mv(0.5f, 0.17f), false, fx);
    CHECK(!o.events.empty() && str(o.events[0]["dir"]) == "down");
    e.on_sample(up(0.5f, 0.17f), false, fx);
    // A long press there is a pat.
    e.on_sample(down(0.5f, 0.05f), false, fx);
    bool pat = false;
    for (int i = 0; i < 8; ++i)
        for (const auto& ev : e.tick(0.1f, fx).events) pat = pat || str(ev["kind"]) == "pet";
    CHECK(pat);
}

TEST(touch_a_panel_opening_mid_touch_stops_the_character_reacting) {
    TouchEngine e = engine();
    FxState fx(7);
    e.on_sample(down(0.5f, 0.3f), false, fx);
    TouchCapture c;
    c.modal = true;
    c.panel = Rect{0.0f, 0.5f, 1.0f, 1.0f};
    e.set_capture(c);
    const auto o = e.on_sample(up(0.5f, 0.3f), false, fx);
    CHECK(o.events.empty() && o.reactions.empty());
}

TEST(touch_a_cancelled_touch_is_forgotten) {
    TouchEngine e = engine();
    FxState fx(8);
    e.on_sample(down(0.5f, 0.3f), false, fx);
    e.on_sample({1, TouchPhase::Cancel, 0.5f, 0.3f}, false, fx);
    CHECK(!e.touching() && e.on_sample(up(0.5f, 0.3f), false, fx).events.empty());
}

TEST(touch_character_touch_off_leaves_only_the_controls) {
    TouchEngine e;
    TouchConfig c;
    c.enabled = true;
    c.character_touch = false;
    e.set_config(c);
    FxState fx(9);
    e.on_sample(down(0.5f, 0.3f), false, fx);
    auto o = e.on_sample(up(0.5f, 0.3f), false, fx);
    CHECK(o.events.empty() && o.reactions.empty());
    // A dark screen still wakes, but the character does not start.
    o = e.on_sample(down(0.5f, 0.3f), true, fx);
    CHECK(o.wake_screen && o.reactions.empty());
}

TEST(touch_a_panel_mounted_upside_down_is_turned_back) {
    TouchEngine e;
    TouchConfig c;
    c.enabled = true;
    c.rotation = 180;
    e.set_config(c);
    FxState fx(10);
    e.on_sample(down(0.5f, 0.9f), false, fx);
    const auto r = e.on_sample(up(0.5f, 0.9f), false, fx);
    CHECK(!r.events.empty() && str(r.events[0]["zone"]) == "head");
}

TEST(touch_commands_read_as_standards) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    CHECK(parse_command_line(R"({"touch_config": {"enabled": true, "effects": false, "rotation": 90}})", at, out, error) &&
          out[0].kind == Command::Kind::TouchConfig && out[0].touch_config.enabled && !out[0].touch_config.effects &&
          out[0].touch_config.character_touch && out[0].touch_config.rotation == 90);
    CHECK(!parse_command_line(R"({"touch_config": {"rotation": 45}})", at, out, error) && error == "\"touch_config\": \"rotation\" is 0, 90, 180 or 270");
    CHECK(!parse_command_line(R"({"touch_config": {"enabled": 1}})", at, out, error) && error == "\"touch_config\": \"enabled\" is true or false");
    CHECK(!parse_command_line(R"({"touch_config": true})", at, out, error) && error == "\"touch_config\" is an object");
    CHECK(parse_command_line(R"({"touch_capture": {"modal": false, "panel": null, "pill": [0.32, 0.91, 0.68, 0.98]}})", at, out, error) &&
          out[0].touch_capture.pill && !out[0].touch_capture.panel && out[0].touch_capture.edge_swipe);
    CHECK(!parse_command_line(R"({"touch_capture": {"pill": [0.5, 0.9, 0.4, 0.98]}})", at, out, error) &&
          error == "\"touch_capture\": \"pill\" is [left, top, right, bottom] in fractions of the screen, or null");
    CHECK(parse_command_line(R"({"touch_sim": {"phase": "start", "x": 1.4, "y": 0.2, "id": 3}})", at, out, error) &&
          out[0].sample.phase == TouchPhase::Down && out[0].sample.x == 1.0f && out[0].sample.id == 3);
    CHECK(!parse_command_line(R"({"touch_sim": {"phase": "tap", "x": 0.5, "y": 0.5}})", at, out, error) &&
          error == "\"touch_sim\": \"phase\" is down, move, up or cancel");
    CHECK(!parse_command_line(R"({"touch_sim": {"phase": "down", "x": "0.5", "y": 0.5}})", at, out, error) &&
          error == "\"touch_sim\": \"x\" is a number from 0 to 1");
    CHECK(parse_command_line(R"({"touch_fx": {}})", at, out, error) && out[0].name == "celebrate" && out[0].a == 0.5f &&
          std::fabs(out[0].b - 0.35f) < 1e-6f);   // (32-bit x86 keeps the literal with extra precision)
    CHECK(!parse_command_line(R"({"touch_fx": {"kind": "fireworks"}})", at, out, error) &&
          error == "\"touch_fx\": \"kind\" is hearts, sparkles, celebrate or ripple");
}

TEST(touch_effects_animate_and_expire_cleanly) {
    FxState fx(7);
    CHECK(!fx.active());
    fx.spawn_ripple(0.5f, 0.4f, {0.6f, 0.8f, 1.0f, 0.9f});
    fx.spawn_hearts(0.5f, 0.25f, 3);
    fx.spawn_sparkles(0.5f, 0.35f, 4, true);
    CHECK(fx.count() == 8 && fx.active());
    const float heart_y0 = fx.particles()[1].y;
    for (int i = 0; i < 20; ++i) fx.update(0.02f, State::Idle, 0.0f, false);
    bool floated = false;
    for (const auto& p : fx.particles()) floated = floated || (p.kind == ParticleKind::Heart && p.y < heart_y0);
    CHECK(floated);   // hearts float upward
    for (int i = 0; i < 100; ++i) fx.update(0.02f, State::Idle, 0.0f, false);
    CHECK(fx.count() == 0);   // after two seconds every burst is gone
}

TEST(touch_effects_off_clears_them_and_takes_no_more) {
    FxState fx(3);
    fx.spawn_hearts(0.5f, 0.2f, 4);
    CHECK(fx.count() == 4);
    fx.set_enabled(false);
    CHECK(fx.count() == 0);
    fx.spawn_ripple(0.5f, 0.5f, {1, 1, 1, 1});
    fx.spawn_sparkles(0.5f, 0.5f, 3, false);
    CHECK(fx.count() == 0);
}

TEST(touch_the_light_along_the_bottom_follows_the_conversation_and_yields_to_panels) {
    FxState fx(1);
    for (int i = 0; i < 30; ++i) fx.update(0.05f, State::Listening, 0.7f, false);
    CHECK(fx.edge_alpha() > 0.45f);   // listening lights the bottom edge
    for (int i = 0; i < 30; ++i) fx.update(0.05f, State::Listening, 0.7f, true);
    CHECK(fx.edge_alpha() < 0.05f);   // a panel hides it
}

TEST(touch_effects_are_drawn_into_the_screens_strips) {
    // A heart and a ripple on a 200 by 100 screen drawn as two strips: the same pixels as all at once, and the
    // shapes where they were put; the light along the bottom while it listens.
    FxState fx(5);
    fx.spawn_hearts(0.5f, 0.5f, 1);
    fx.spawn_ripple(0.25f, 0.5f, {0.6f, 0.8f, 1.0f, 0.9f});
    for (int i = 0; i < 30; ++i) fx.update(0.02f, State::Listening, 0.5f, false);
    const int w = 800, h = 400;
    std::vector<uint32_t> whole(static_cast<size_t>(w * h), rgba(0, 0, 0)), strips = whole;
    Surface all{whole.data(), w, h, w};
    fx.draw_under(all, 0, w, h);
    fx.draw_over(all, 0, w, h);
    for (int y0 = 0; y0 < h; y0 += 37) {
        Surface s{strips.data() + static_cast<size_t>(y0) * static_cast<size_t>(w), w, std::min(37, h - y0), w};
        fx.draw_under(s, y0, w, h);
        fx.draw_over(s, y0, w, h);
    }
    CHECK(whole == strips);
    const auto px = [&](int x, int y) { return whole[static_cast<size_t>(y * w + x)]; };
    const auto red = [](uint32_t c) { return c & 0xFF; };
    const auto blue = [](uint32_t c) { return c >> 16 & 0xFF; };
    // The heart is rose, not far from where it was put; the far corners untouched; the bottom lit, blue, brightest
    // at the very bottom.
    int rose = 0;
    for (int y = 120; y < 240; ++y)
        for (int x = 330; x < 470; ++x) rose += red(px(x, y)) > 120;
    CHECK(rose > 60);
    CHECK(px(2, 2) == rgba(0, 0, 0) && px(797, 2) == rgba(0, 0, 0));
    CHECK(blue(px(400, 399)) > 100 && blue(px(400, 399)) > blue(px(400, 380)) && blue(px(400, 300)) == 0);
}

TEST(touch_on_the_stage_a_real_character_is_patted_where_its_head_is) {
    auto puppet = load_puppet(check::fixture("rig/fixture.lpup"));
    REQUIRE(puppet);
    Stage stage(*puppet, library());
    std::vector<std::string> events;
    stage.on_event = [&](const std::string& line) { events.push_back(line); };
    stage.ready(1024, 600);
    // Off until the core turns it on: a finger does nothing.
    send(stage, R"({"touch_sim": {"phase": "down", "x": 0.5, "y": 0.2}})");
    send(stage, R"({"touch_sim": {"phase": "up", "x": 0.5, "y": 0.2}})");
    for (const auto& e : events) CHECK(e.find("\"cause\":\"touch\"") == std::string::npos);
    events.clear();
    send(stage, R"({"touch_config": {"enabled": true}})");
    REQUIRE(!events.empty());
    json::Value config;
    REQUIRE(json::parse(events.back(), config));
    CHECK(str(config["event"]) == "touch_config" && config["enabled"].boolean(false) && config["effects"].boolean(false));
    // The zones are the character's own, through its camera: a tap in the middle of its head is a pat.
    const auto& head = config["regions"]["head"];
    const double hx = (head[0].number() + head[2].number()) / 2, hy = head[1].number() + (head[3].number() - head[1].number()) * 0.15;
    CHECK(head[2].number() - head[0].number() < 0.6);   // the character's own head, not the whole screen
    stage.tick(0.02f);
    events.clear();
    send(stage, "{\"touch_sim\": {\"phase\": \"down\", \"x\": " + std::to_string(hx) + ", \"y\": " + std::to_string(hy) + "}}");
    stage.tick(0.05f);
    send(stage, "{\"touch_sim\": {\"phase\": \"up\", \"x\": " + std::to_string(hx) + ", \"y\": " + std::to_string(hy) + "}}");
    bool patted = false, told = false;
    for (const auto& line : events) {
        json::Value e;
        if (!json::parse(line, e)) continue;
        patted = patted || (str(e["event"]) == "gesture" && str(e["name"]) == "headpat" && str(e["cause"]) == "touch");
        told = told || (str(e["event"]) == "touch" && str(e["kind"]) == "tap" && str(e["zone"]) == "head");
    }
    CHECK(patted && told);
    CHECK(stage.fx().count() > 0);
    // A dark screen: a touch lights it (and the core is told), and does nothing else.
    send(stage, R"({"screen": "off"})");
    events.clear();
    send(stage, R"({"touch_sim": {"phase": "down", "x": 0.9, "y": 0.9}})");
    bool lit = false;
    for (const auto& line : events) {
        json::Value e;
        lit = lit || (json::parse(line, e) && str(e["event"]) == "screen" && str(e["screen"]) == "on" && str(e["cause"]) == "touch");
    }
    CHECK(lit && !stage.dark());
    // The heartbeat says where the character is and whether a finger is on it.
    events.clear();
    for (int i = 0; i < 60; ++i) stage.tick(1.0f / 60.0f);
    bool beat = false;
    for (const auto& line : events) {
        json::Value e;
        beat = beat || (json::parse(line, e) && str(e["event"]) == "heartbeat" && e["touch"]["touching"].boolean(false) &&
                        e["touch"]["regions"]["head"].size() == 4);
    }
    CHECK(beat);
}
