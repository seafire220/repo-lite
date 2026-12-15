// Touch on the screen (Standard's touch edition, its stage/src/touch.rs, ported).
//
// Each finger arrives as samples in screen fractions, 0 to 1 across and down. They are sorted into:
// - a touch that wakes a dimmed or dark screen (and does nothing else);
// - touches for on-screen controls the core says are there (a panel, a pill, swipes in from the edges: `ui_touch`
//   events);
// - touches on the character: a pat on the head, a rub of the cheek (stroking back and forth, or a hand held
//   still), a poke, a double tap, a long press, and the eyes following the finger;
// - two fingers on the character: pinching (`touch_pinch`) and swiping sideways together (`touch_swipe2`).
//
// Where the head, face and body are comes from the character itself (`Regions`): its own face part, placed by the
// camera that draws it. Nothing here draws (fx.hpp draws the effects), so every gesture is tested.
//
// Touch is off until the core turns it on (`touch_config`).
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/director/behaviour.hpp"
#include "lite/director/smooth.hpp"
#include "lite/json.hpp"

namespace lite {

class FxState;

enum class TouchPhase : uint8_t { Down, Move, Up, Cancel };
bool parse_touch_phase(std::string_view name, TouchPhase& out);   // "down"/"start", "move", "up"/"end", "cancel"

// One finger's place, in fractions of the screen: x from the left edge (0) to the right (1), y from the top (0).
struct TouchSample {
    uint64_t id = 1;
    TouchPhase phase = TouchPhase::Down;
    float x = 0, y = 0;
};

using Rect = std::array<float, 4>;   // left, top, right, bottom, in screen fractions

enum class Zone : uint8_t { Head, Face, Body, Background };
const char* zone_name(Zone zone);

// Where the character's head, face and body are on the screen now, and its eyes.
struct Regions {
    // A character standing in the middle, seen from the waist up: until the character says otherwise.
    Rect head{0.33f, 0.05f, 0.67f, 0.42f}, face{0.38f, 0.18f, 0.62f, 0.42f}, body{0.2f, 0.42f, 0.8f, 1.0f};
    std::pair<float, float> eyes{0.5f, 0.28f};

    // The zone a point is in. The face is inside the head's box (which takes in the hair); the top fifth of the face
    // (the hairline) is the head's, so a head reaching the top of the screen can still be patted.
    Zone zone(float x, float y) const;
    // A character's head, face and body boxes in its own units, placed as its camera draws them: `scale` pixels a
    // unit, `centre` (in its units) in the middle of a w by h screen.
    static Regions from_boxes(const Rect& head, const Rect& face, const Rect& body, std::pair<float, float> centre,
                              float scale, float w, float h);
    Regions clamped() const;   // kept on the screen
    json::Value to_json() const;
};

// The core's touch settings ({"touch_config": ...}).
struct TouchConfig {
    bool enabled = false;          // touch does anything at all
    bool character_touch = true;   // touching the character makes it react
    bool effects = true;           // ripples, hearts and sparkles, and the listening light
    uint16_t rotation = 0;         // a touch panel mounted turned from its screen: degrees clockwise
};

// Where the core's on-screen controls are now ({"touch_capture": ...}).
struct TouchCapture {
    bool modal = false;            // a panel is open: touches never reach the character
    std::optional<Rect> panel;     // the open panel
    std::optional<Rect> pill;      // the small pill at the bottom
    bool edge_swipe = true;        // swipes in from the edges open the controls
};

// What a touch asks of the stage.
struct TouchOutput {
    std::vector<json::Value> events;          // for the core
    std::vector<const char*> reactions;       // for the character to play (the library's reactions)
    bool wake_screen = false;                 // light the screen (it was dimmed or dark)
    bool poke_director = false;               // wake the character if it dozes
    bool blink = false;                       // blink now (a poke near the eyes)
};

class TouchEngine {
public:
    TouchEngine();

    TouchConfig config() const { return config_; }
    void set_config(const TouchConfig& config);
    void set_capture(const TouchCapture& capture);
    Regions regions() const { return regions_; }
    void set_regions(const Regions& regions) { regions_ = regions; }
    bool ui_covering_bottom() const { return capture_.modal; }   // (the listening light hides under a panel)
    bool touching() const { return active_.has_value(); }

    // Take one sample. `screen_sleeping`: the screen is dimmed or dark now.
    TouchOutput on_sample(const TouchSample& sample, bool screen_sleeping, FxState& fx);
    // Move time on: long presses, and the eyes and the stroked look easing in and out.
    TouchOutput tick(float dt, FxState& fx);
    // The eyes on the finger, and the look of being stroked (smiling, eyes closing happily, a blush, leaning into
    // the hand), eased in and out over the character's own movement.
    void apply_pose(Controls& pose) const;

private:
    enum class Route : uint8_t { ConsumedWake, UiPanel, UiBackdrop, UiPill, EdgeBottom, EdgeTop, EdgeLeft, Character };
    struct Active {
        uint64_t id = 0;
        Route route = Route::Character;
        float start_x = 0, start_y = 0, x = 0, y = 0, start_t = 0, total_dist = 0;
        int8_t last_dx_sign = 0;   // stroking back and forth: the last sideways way, how often it turned
        uint32_t reversals = 0;
        float pet_dist = 0;
        bool petting = false;
        Zone pet_zone = Zone::Background;
        bool pet_event_sent = false;
        float last_pet_fx = -10, last_pet_reaction = -10;
        bool long_press_fired = false;
        float last_ui_move = -10;
        bool edge_swiped = false;
    };
    struct Multi {   // two fingers on the character
        uint64_t id1 = 0, id2 = 0;
        std::pair<float, float> start1, start2, pos1, pos2;
        float start_dist = 0;
        bool fired = false;
    };
    struct Tap {
        float t, x, y;
        Zone zone;
    };

    TouchConfig config_;
    TouchCapture capture_;
    Regions regions_;
    float t_ = 0;
    std::optional<Active> active_;
    std::optional<Multi> multi_;
    std::optional<Tap> last_tap_;
    bool poke_toggle_ = false;
    std::pair<float, float> look_target_{0, 0};
    float look_until_ = -10;
    Spring look_weight_, pet_weight_, pet_sway_;
    float pet_target_sway_ = 0;
    bool pet_is_cheek_ = false;

    void down(uint64_t id, float x, float y, bool sleeping, FxState& fx, TouchOutput& out);
    void move(uint64_t id, float x, float y, FxState& fx, TouchOutput& out);
    void up(uint64_t id, float x, float y, FxState& fx, TouchOutput& out);
    void cancel(uint64_t id, FxState& fx);
    void character_tap(float x, float y, Zone zone, FxState& fx, TouchOutput& out);
    Route classify(float x, float y) const;
    bool edge_swipe_way(Route route, float dx, float dy) const;
    Active fresh(uint64_t id, Route route, float x, float y) const;
    void look_at(float x, float y);
};

}  // namespace lite
