#include "lite/director/touch.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "lite/fx.hpp"

namespace lite {

namespace {

constexpr float kTapMaxDist = 0.045f, kTapMaxTime = 0.45f;
constexpr float kDoubleTapGap = 0.34f, kDoubleTapDist = 0.085f;
constexpr float kLongPressTime = 0.55f;
constexpr float kSwipeMinDist = 0.085f, kEdgeSwipeMin = 0.065f;
constexpr float kPinchMinDelta = 0.11f, kSwipe2MinDist = 0.13f;
constexpr float kLookLinger = 1.2f;          // seconds the eyes stay where the finger was after it lifts
constexpr float kUiMoveInterval = 0.03f;     // a dragged slider is told about at most this often
constexpr float kPetReactionEvery = 1.45f;   // how often a long stroke plays its reaction again
constexpr float kEdgeBottom = 0.88f, kEdgeTop = 0.09f, kEdgeLeft = 0.06f;   // the strips that start swipes

bool in_rect(float x, float y, const Rect& r) { return x >= r[0] && x <= r[2] && y >= r[1] && y <= r[3]; }

std::pair<float, float> rotate_point(float x, float y, uint16_t deg) {
    switch (deg) {
        case 90: return {1.0f - y, x};
        case 180: return {1.0f - x, 1.0f - y};
        case 270: return {y, 1.0f - x};
        default: return {x, y};
    }
}

json::Value round3(float v) { return json::Value::make_number(std::round(static_cast<double>(v) * 1000.0) / 1000.0); }

json::Value event(std::initializer_list<std::pair<const char*, json::Value>> fields) {
    json::Value e = json::Value::make_object();
    for (const auto& [name, value] : fields) e.set(name, value);
    return e;
}

json::Value text(std::string_view s) { return json::Value::make_string(std::string(s)); }

const char* swipe_dir(float dx, float dy) {
    if (std::fabs(dx) > std::fabs(dy)) return dx > 0 ? "right" : "left";
    return dy > 0 ? "down" : "up";
}

float clampf_(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }

}  // namespace

bool parse_touch_phase(std::string_view name, TouchPhase& out) {
    if (name == "down" || name == "start") out = TouchPhase::Down;
    else if (name == "move") out = TouchPhase::Move;
    else if (name == "up" || name == "end") out = TouchPhase::Up;
    else if (name == "cancel") out = TouchPhase::Cancel;
    else return false;
    return true;
}

const char* zone_name(Zone zone) {
    switch (zone) {
        case Zone::Head: return "head";
        case Zone::Face: return "face";
        case Zone::Body: return "body";
        case Zone::Background: return "background";
    }
    return "background";
}

Zone Regions::zone(float x, float y) const {
    if (in_rect(x, y, face)) return y < face[1] + 0.2f * (face[3] - face[1]) ? Zone::Head : Zone::Face;
    if (in_rect(x, y, head)) return Zone::Head;
    if (in_rect(x, y, body)) return Zone::Body;
    return Zone::Background;
}

Regions Regions::from_boxes(const Rect& head, const Rect& face, const Rect& body, std::pair<float, float> centre,
                            float scale, float w, float h) {
    const auto place = [&](const Rect& r) -> Rect {
        const auto x = [&](float v) { return (0.5f * w + scale * (v - centre.first)) / std::max(w, 1.0f); };
        const auto y = [&](float v) { return (0.5f * h + scale * (v - centre.second)) / std::max(h, 1.0f); };
        return {x(r[0]), y(r[1]), x(r[2]), y(r[3])};
    };
    Regions out;
    out.face = place(face);
    out.head = place(head);
    out.eyes = {(out.face[0] + out.face[2]) * 0.5f, out.face[1] + 0.42f * (out.face[3] - out.face[1])};
    out.body = place(body);
    return out;
}

Regions Regions::clamped() const {
    const auto c = [](const Rect& r) -> Rect {
        return {clampf_(r[0], 0, 1), clampf_(r[1], 0, 1), clampf_(r[2], 0, 1), clampf_(r[3], 0, 1)};
    };
    Regions out = *this;
    out.head = c(head);
    out.face = c(face);
    out.body = c(body);
    return out;
}

json::Value Regions::to_json() const {
    const auto r = [](const Rect& b) {
        return json::Value::make_array({round3(b[0]), round3(b[1]), round3(b[2]), round3(b[3])});
    };
    return event({{"head", r(head)}, {"face", r(face)}, {"body", r(body)},
                  {"eyes", json::Value::make_array({round3(eyes.first), round3(eyes.second)})}});
}

TouchEngine::TouchEngine() : look_weight_(0.0f, 0.14f), pet_weight_(0.0f, 0.22f), pet_sway_(0.0f, 0.16f) {}

void TouchEngine::set_config(const TouchConfig& config) {
    config_ = config;
    if (!config.enabled) {
        active_.reset();
        multi_.reset();
        look_until_ = -10;
    }
}

void TouchEngine::set_capture(const TouchCapture& capture) {
    capture_ = capture;
    if (capture_.modal) {
        // A panel opened: whatever the finger was doing to the character stops.
        if (active_ && active_->route == Route::Character) active_->route = Route::ConsumedWake;
        multi_.reset();
    }
}

TouchOutput TouchEngine::on_sample(const TouchSample& s, bool screen_sleeping, FxState& fx) {
    TouchOutput out;
    if (!config_.enabled) return out;
    const auto [x, y] = rotate_point(clampf_(s.x, 0, 1), clampf_(s.y, 0, 1), config_.rotation);
    switch (s.phase) {
        case TouchPhase::Down: down(s.id, x, y, screen_sleeping, fx, out); break;
        case TouchPhase::Move: move(s.id, x, y, fx, out); break;
        case TouchPhase::Up: up(s.id, x, y, fx, out); break;
        case TouchPhase::Cancel: cancel(s.id, fx); break;
    }
    return out;
}

void TouchEngine::down(uint64_t id, float x, float y, bool sleeping, FxState& fx, TouchOutput& out) {
    // A second finger on the character starts a pinch or a two-finger swipe; others are passed over.
    if (active_) {
        const Active& primary = *active_;
        if (!multi_ && primary.id != id && !capture_.modal && primary.route == Route::Character && !primary.petting) {
            Multi m;
            m.id1 = primary.id;
            m.id2 = id;
            m.start1 = m.pos1 = {primary.x, primary.y};
            m.start2 = m.pos2 = {x, y};
            m.start_dist = std::hypot(x - primary.x, y - primary.y);
            multi_ = m;
            fx.set_finger(std::nullopt, false);
        }
        return;
    }
    if (sleeping) {
        out.wake_screen = true;
        out.poke_director = true;
        if (config_.character_touch) out.reactions.push_back("touch_wake");
        out.events.push_back(event({{"event", text("touch_wake")}, {"x", round3(x)}, {"y", round3(y)}}));
        fx.spawn_ripple(x, y, {0.58f, 0.78f, 1.0f, 0.85f});
        active_ = fresh(id, Route::ConsumedWake, x, y);
        return;
    }
    const Route route = classify(x, y);
    Active touch = fresh(id, route, x, y);
    switch (route) {
        case Route::UiPanel:
        case Route::UiPill: {
            fx.spawn_ripple(x, y, {0.72f, 0.84f, 1.0f, 0.6f});
            out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("down")},
                                        {"target", text(route == Route::UiPanel ? "panel" : "pill")}, {"x", round3(x)}, {"y", round3(y)}}));
            break;
        }
        case Route::UiBackdrop: break;   // waits for the finger to lift (a tap, or a swipe down, closes the panel)
        case Route::EdgeBottom:
        case Route::EdgeTop:
        case Route::EdgeLeft: fx.spawn_ripple(x, y, {0.6f, 0.78f, 1.0f, 0.5f}); break;
        case Route::Character:
            if (config_.character_touch) {
                const Zone zone = regions_.zone(x, y);
                touch.pet_zone = zone;
                look_at(x, y);
                const bool warm = zone == Zone::Head || zone == Zone::Face;
                fx.set_finger(std::pair{x, y}, warm);
                fx.spawn_ripple(x, y, warm ? std::array<float, 4>{1.0f, 0.68f, 0.84f, 0.72f} : std::array<float, 4>{0.58f, 0.78f, 1.0f, 0.68f});
                out.poke_director = true;
            }
            break;
        case Route::ConsumedWake: break;
    }
    active_ = touch;
}

void TouchEngine::move(uint64_t id, float x, float y, FxState& fx, TouchOutput& out) {
    if (multi_) {
        Multi& m = *multi_;
        if (id == m.id1) m.pos1 = {x, y};
        else if (id == m.id2) m.pos2 = {x, y};
        else return;
        if (!m.fired) {
            const float d1x = m.pos1.first - m.start1.first, d1y = m.pos1.second - m.start1.second;
            const float d2x = m.pos2.first - m.start2.first, d2y = m.pos2.second - m.start2.second;
            const float dist_delta = std::hypot(m.pos2.first - m.pos1.first, m.pos2.second - m.pos1.second) - m.start_dist;
            const float avg_dx = (d1x + d2x) * 0.5f, avg_dy = (d1y + d2y) * 0.5f;
            // Both fingers going the same way, or apart.
            const float parallel = d1x * d2x + d1y * d2y;
            const float cx = (m.pos1.first + m.pos2.first) * 0.5f, cy = (m.pos1.second + m.pos2.second) * 0.5f;
            if (std::fabs(avg_dx) >= kSwipe2MinDist && std::fabs(avg_dx) > std::fabs(avg_dy) * 1.45f && std::fabs(dist_delta) < 0.08f &&
                parallel > 0.0f) {
                m.fired = true;
                fx.spawn_ripple(cx, cy, {0.58f, 0.78f, 1.0f, 0.75f});
                out.events.push_back(event({{"event", text("touch_swipe2")}, {"dir", text(avg_dx < 0 ? "left" : "right")},
                                            {"x", round3(cx)}, {"y", round3(cy)}}));
            } else if (std::fabs(dist_delta) >= kPinchMinDelta && parallel <= 0.002f) {
                m.fired = true;
                fx.spawn_sparkles(cx, cy, 5, false);
                out.events.push_back(event({{"event", text("touch_pinch")}, {"dir", text(dist_delta > 0 ? "out" : "in")},
                                            {"x", round3(cx)}, {"y", round3(cy)}}));
            }
        }
        return;
    }
    if (!active_ || active_->id != id) return;
    Active& touch = *active_;
    const float dx = x - touch.x, dy = y - touch.y, step = std::hypot(dx, dy);
    touch.total_dist += step;
    touch.x = x;
    touch.y = y;
    const float total_dx = x - touch.start_x, total_dy = y - touch.start_y;
    switch (touch.route) {
        case Route::ConsumedWake:
        case Route::UiBackdrop: break;
        case Route::UiPanel:
            // Dragging inside the panel (a slider, a list): told often enough to follow the finger.
            if (t_ - touch.last_ui_move >= kUiMoveInterval) {
                touch.last_ui_move = t_;
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("move")}, {"target", text("panel")},
                                            {"x", round3(x)}, {"y", round3(y)}, {"dx", round3(total_dx)}, {"dy", round3(total_dy)}}));
            }
            break;
        case Route::UiPill:
        case Route::EdgeBottom:
            // Up from the pill or the bottom edge opens the dock.
            if (!touch.edge_swiped && total_dy <= -kEdgeSwipeMin && std::fabs(total_dy) > std::fabs(total_dx) * 1.2f) {
                touch.edge_swiped = true;
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("swipe")},
                                            {"target", text(touch.route == Route::UiPill ? "pill" : "edge")}, {"dir", text("up")},
                                            {"x", round3(x)}, {"y", round3(y)}}));
            }
            break;
        case Route::EdgeTop:
            if (!touch.edge_swiped && total_dy >= kEdgeSwipeMin && std::fabs(total_dy) > std::fabs(total_dx) * 1.2f) {
                touch.edge_swiped = true;
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("swipe")}, {"target", text("edge")},
                                            {"dir", text("down")}, {"x", round3(x)}, {"y", round3(y)}}));
            }
            break;
        case Route::EdgeLeft:
            if (!touch.edge_swiped && total_dx >= kEdgeSwipeMin && std::fabs(total_dx) > std::fabs(total_dy) * 1.2f) {
                touch.edge_swiped = true;
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("swipe")}, {"target", text("edge")},
                                            {"dir", text("right")}, {"x", round3(x)}, {"y", round3(y)}}));
            }
            break;
        case Route::Character: break;
    }
    // A finger that starts in an edge's strip on the character (its head near the top of a wide screen) and moves
    // some other way than the edge's swipe is stroking the character.
    if ((touch.route == Route::EdgeBottom || touch.route == Route::EdgeTop || touch.route == Route::EdgeLeft) && !touch.edge_swiped &&
        touch.total_dist > kTapMaxDist && regions_.zone(touch.start_x, touch.start_y) != Zone::Background &&
        !edge_swipe_way(touch.route, total_dx, total_dy)) {
        touch.route = Route::Character;
        touch.pet_zone = regions_.zone(touch.start_x, touch.start_y);
    }
    if (touch.route != Route::Character || !config_.character_touch) return;
    look_at(x, y);
    const Zone zone = regions_.zone(x, y);
    const bool pettable = zone == Zone::Head || zone == Zone::Face;
    fx.set_finger(std::pair{x, y}, pettable || touch.petting);
    if (!pettable) return;
    touch.pet_dist += step;
    if (std::fabs(dx) > 0.008f) {
        const int8_t sign = dx > 0 ? 1 : -1;
        if (touch.last_dx_sign != 0 && sign != touch.last_dx_sign) ++touch.reversals;
        touch.last_dx_sign = sign;
    }
    // A stroke: rubbing back and forth, or one long smooth stroke.
    if (!touch.petting && (touch.pet_dist >= 0.075f || (touch.reversals >= 1 && touch.pet_dist >= 0.04f))) {
        touch.petting = true;
        touch.pet_zone = zone;
        pet_is_cheek_ = zone == Zone::Face;
    }
    if (!touch.petting) return;
    // The head leans with the stroke, a little.
    const float head_x = (regions_.head[0] + regions_.head[2]) * 0.5f;
    pet_target_sway_ = clampf_((x - head_x) * 2.2f + dx * 6.0f, -0.45f, 0.45f);
    if (t_ - touch.last_pet_fx >= 0.22f) {
        touch.last_pet_fx = t_;
        fx.spawn_hearts(x, y, 1);
        fx.spawn_sparkles(x, y, 2, true);
    }
    if (t_ - touch.last_pet_reaction >= kPetReactionEvery) {
        touch.last_pet_reaction = t_;
        out.reactions.push_back(touch.pet_zone == Zone::Face ? "cheek_rub" : "headpat");
    }
    if (!touch.pet_event_sent) {
        touch.pet_event_sent = true;
        out.poke_director = true;
        out.events.push_back(event({{"event", text("touch")}, {"kind", text("pet")}, {"zone", text(zone_name(touch.pet_zone))},
                                    {"x", round3(x)}, {"y", round3(y)}}));
    }
}

bool TouchEngine::edge_swipe_way(Route route, float dx, float dy) const {
    switch (route) {
        case Route::EdgeBottom: return dy < 0 && std::fabs(dy) >= std::fabs(dx);
        case Route::EdgeTop: return dy > 0 && std::fabs(dy) >= std::fabs(dx);
        case Route::EdgeLeft: return dx > 0 && std::fabs(dx) >= std::fabs(dy);
        default: return false;
    }
}

void TouchEngine::up(uint64_t id, float x, float y, FxState& fx, TouchOutput& out) {
    if (multi_ && (id == multi_->id1 || id == multi_->id2)) {
        multi_.reset();
        // The finger left behind does nothing when it lifts (a pinch is not a poke).
        if (active_) active_->route = Route::ConsumedWake;
        if (active_ && active_->id == id) active_.reset();
        fx.set_finger(std::nullopt, false);
        return;
    }
    if (!active_ || active_->id != id) return;
    const Active touch = *active_;
    active_.reset();
    fx.set_finger(std::nullopt, false);
    const float duration = std::max(t_ - touch.start_t, 0.0f);
    const float dx = x - touch.start_x, dy = y - touch.start_y, displacement = std::hypot(dx, dy);
    const bool is_tap = touch.total_dist <= kTapMaxDist && duration <= kTapMaxTime && !touch.long_press_fired;
    switch (touch.route) {
        case Route::ConsumedWake: break;
        case Route::UiPanel:
            out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("up")}, {"target", text("panel")},
                                        {"x", round3(x)}, {"y", round3(y)}}));
            if (is_tap) {
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("tap")}, {"target", text("panel")},
                                            {"x", round3(touch.start_x)}, {"y", round3(touch.start_y)}}));
            } else if (displacement >= kSwipeMinDist) {
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("swipe")}, {"target", text("panel")},
                                            {"dir", text(swipe_dir(dx, dy))}, {"x", round3(x)}, {"y", round3(y)},
                                            {"dx", round3(dx)}, {"dy", round3(dy)}}));
            }
            break;
        case Route::UiPill:
            if (!touch.edge_swiped) {
                if (is_tap) {
                    out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("tap")}, {"target", text("pill")},
                                                {"x", round3(touch.start_x)}, {"y", round3(touch.start_y)}}));
                } else if (displacement >= kEdgeSwipeMin) {
                    out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("swipe")}, {"target", text("pill")},
                                                {"dir", text(swipe_dir(dx, dy))}, {"x", round3(x)}, {"y", round3(y)}}));
                }
            }
            break;
        case Route::UiBackdrop:
            if (is_tap || (displacement >= kSwipeMinDist && std::string_view(swipe_dir(dx, dy)) == "down"))
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("tap")}, {"target", text("backdrop")},
                                            {"x", round3(x)}, {"y", round3(y)}}));
            break;
        case Route::EdgeBottom:
        case Route::EdgeTop:
        case Route::EdgeLeft:
            // A tap near an edge, with no swipe, is a tap like any other.
            if (!touch.edge_swiped && is_tap && config_.character_touch) character_tap(x, y, regions_.zone(x, y), fx, out);
            break;
        case Route::Character:
            if (!config_.character_touch) return;
            if (touch.petting) {
                // The end of a stroke: a last flourish.
                fx.spawn_hearts(x, y, 2);
                fx.spawn_sparkles(x, y, 3, true);
                look_until_ = t_ + kLookLinger;
            } else if (touch.long_press_fired) {
                look_until_ = t_ + kLookLinger;
            } else if (is_tap) {
                character_tap(touch.start_x, touch.start_y, regions_.zone(touch.start_x, touch.start_y), fx, out);
            } else if (displacement >= kSwipeMinDist && dy <= -kSwipeMinDist && std::fabs(dy) > std::fabs(dx) * 1.4f && capture_.edge_swipe &&
                       touch.start_y > 0.65f) {
                // A long swipe up from the lower part of the screen opens the dock too.
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("swipe")}, {"target", text("edge")},
                                            {"dir", text("up")}, {"x", round3(x)}, {"y", round3(y)}}));
            } else {
                look_until_ = t_ + kLookLinger;
            }
            break;
    }
}

void TouchEngine::cancel(uint64_t id, FxState& fx) {
    if (multi_ && (multi_->id1 == id || multi_->id2 == id)) multi_.reset();
    if (active_ && active_->id == id) {
        active_.reset();
        fx.set_finger(std::nullopt, false);
    }
}

void TouchEngine::character_tap(float x, float y, Zone zone, FxState& fx, TouchOutput& out) {
    const bool is_double = last_tap_ && t_ - last_tap_->t <= kDoubleTapGap &&
                           std::hypot(x - last_tap_->x, y - last_tap_->y) <= kDoubleTapDist && last_tap_->zone == zone;
    if (is_double) last_tap_.reset();
    else last_tap_ = Tap{t_, x, y, zone};
    look_at(x, y);
    out.poke_director = true;
    if (is_double) {
        if (zone == Zone::Background) {
            fx.spawn_sparkles(x, y, 4, false);
        } else {
            out.reactions.push_back("poke_giggle");
            fx.spawn_hearts(x, y, 2);
            fx.spawn_sparkles(x, y, 5, true);
        }
        out.events.push_back(event({{"event", text("touch")}, {"kind", text("double_tap")}, {"zone", text(zone_name(zone))},
                                    {"x", round3(x)}, {"y", round3(y)}}));
        return;
    }
    const char* kind = "tap";
    switch (zone) {
        case Zone::Head:
            out.reactions.push_back("headpat");
            fx.spawn_hearts(x, y, 1);
            fx.spawn_sparkles(x, y, 3, true);
            break;
        case Zone::Face:
            poke_toggle_ = !poke_toggle_;
            out.reactions.push_back(poke_toggle_ ? "poke_surprised" : "poke_giggle");
            out.blink = true;
            fx.spawn_sparkles(x, y, 4, true);
            kind = "poke";
            break;
        case Zone::Body:
            poke_toggle_ = !poke_toggle_;
            out.reactions.push_back(poke_toggle_ ? "poke_giggle" : "look_up");
            fx.spawn_sparkles(x, y, 3, false);
            kind = "poke";
            break;
        case Zone::Background: fx.spawn_sparkles(x, y, 2, false); break;
    }
    out.events.push_back(event({{"event", text("touch")}, {"kind", text(kind)}, {"zone", text(zone_name(zone))},
                                {"x", round3(x)}, {"y", round3(y)}}));
}

TouchEngine::Route TouchEngine::classify(float x, float y) const {
    if (capture_.modal) return capture_.panel && in_rect(x, y, *capture_.panel) ? Route::UiPanel : Route::UiBackdrop;
    if (capture_.pill && in_rect(x, y, *capture_.pill)) return Route::UiPill;
    if (capture_.edge_swipe) {
        if (y >= kEdgeBottom) return Route::EdgeBottom;
        if (y <= kEdgeTop) return Route::EdgeTop;
        if (x <= kEdgeLeft) return Route::EdgeLeft;
    }
    return Route::Character;
}

TouchEngine::Active TouchEngine::fresh(uint64_t id, Route route, float x, float y) const {
    Active a;
    a.id = id;
    a.route = route;
    a.start_x = a.x = x;
    a.start_y = a.y = y;
    a.start_t = t_;
    return a;
}

void TouchEngine::look_at(float x, float y) {
    // From the character's own eyes, so the finger is followed wherever the character stands.
    const auto [ex, ey] = regions_.eyes;
    look_target_ = {clampf_((x - ex) * 2.2f, -1, 1), clampf_((ey - y) * 2.4f, -1, 1)};
    look_until_ = t_ + kLookLinger;
}

TouchOutput TouchEngine::tick(float dt, FxState& fx) {
    TouchOutput out;
    dt = clampf_(dt, 0.0f, 0.1f);
    t_ += dt;
    bool petting = false;
    if (active_) {
        Active& touch = *active_;
        petting = touch.petting;
        if (!touch.long_press_fired && !touch.petting && touch.total_dist <= kTapMaxDist && t_ - touch.start_t >= kLongPressTime) {
            touch.long_press_fired = true;
            const float x = touch.x, y = touch.y;
            const bool on_character = touch.route == Route::Character || touch.route == Route::EdgeBottom ||
                                      touch.route == Route::EdgeTop || touch.route == Route::EdgeLeft;
            if (touch.route == Route::UiPill || touch.route == Route::UiPanel) {
                out.events.push_back(event({{"event", text("ui_touch")}, {"phase", text("long_press")},
                                            {"target", text(touch.route == Route::UiPill ? "pill" : "panel")}, {"x", round3(x)}, {"y", round3(y)}}));
            } else if (on_character && config_.character_touch) {
                touch.route = Route::Character;
                const Zone zone = regions_.zone(x, y);
                if (zone == Zone::Head || zone == Zone::Face) {
                    // A hand resting on the head is a pat too.
                    touch.petting = true;
                    touch.pet_zone = zone;
                    touch.pet_event_sent = true;
                    touch.last_pet_reaction = t_;
                    pet_is_cheek_ = zone == Zone::Face;
                    petting = true;
                    out.reactions.push_back(zone == Zone::Face ? "cheek_rub" : "headpat");
                    out.poke_director = true;
                    fx.spawn_hearts(x, y, 2);
                    fx.spawn_sparkles(x, y, 3, true);
                    out.events.push_back(event({{"event", text("touch")}, {"kind", text("pet")}, {"zone", text(zone_name(zone))},
                                                {"x", round3(x)}, {"y", round3(y)}}));
                } else {
                    fx.spawn_sparkles(x, y, 3, false);
                    out.events.push_back(event({{"event", text("touch")}, {"kind", text("long_press")}, {"zone", text(zone_name(zone))},
                                                {"x", round3(x)}, {"y", round3(y)}}));
                }
            }
        }
        if (touch.route == Route::Character && config_.character_touch) look_until_ = t_ + kLookLinger;
    }
    const bool looking = config_.enabled && config_.character_touch && t_ <= look_until_ && !capture_.modal;
    look_weight_.update(looking ? 1.0f : 0.0f, dt);
    pet_weight_.update(petting ? 1.0f : 0.0f, dt);
    pet_sway_.update(petting ? pet_target_sway_ : 0.0f, dt);
    return out;
}

void TouchEngine::apply_pose(Controls& pose) const {
    const float lw = clampf_(look_weight_.value, 0, 1);
    if (lw > 0.005f) {
        pose.gaze_x = clampf_(pose.gaze_x * (1.0f - lw) + look_target_.first * lw, -1, 1);
        pose.gaze_y = clampf_(pose.gaze_y * (1.0f - lw) + look_target_.second * lw, -1, 1);
        pose.head_yaw = clampf_(pose.head_yaw + look_target_.first * 0.35f * lw, -1, 1);
        pose.head_pitch = clampf_(pose.head_pitch + look_target_.second * 0.28f * lw, -1, 1);
    }
    const float pw = clampf_(pet_weight_.value, 0, 1);
    if (pw > 0.005f) {
        pose.smile = clampf_(pose.smile + 0.55f * pw, -1, 1);
        pose.eye_smile = clampf_(pose.eye_smile + 0.72f * pw, 0, 1);
        pose.cheek = clampf_(pose.cheek + (pet_is_cheek_ ? 0.85f : 0.65f) * pw, 0, 1);
        pose.head_roll = clampf_(pose.head_roll + pet_sway_.value * pw, -1, 1);
        pose.head_pitch = clampf_(pose.head_pitch - 0.12f * pw, -1, 1);
    }
}

}  // namespace lite
