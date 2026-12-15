// The commands the core sends the stage, one JSON object a line, as Standard's stage reads them
// (stage/src/control.rs): {"state": "speaking"}, {"mouth": 0.7}, {"emotion": "happy", "intensity": 0.8},
// {"gesture": "nod"}, {"set": {"ParamCheek": 1}, "ease": 0.3}, {"perform": {...}}, {"syllable": 2},
// {"clock": 21.5}, {"poke": true}, {"heard": 0.4}... A script line also carries "at": seconds.
//
// Lite takes the commands about the character's movement, a person's movement copied live ({"live": {...}}), the
// picture behind it ({"background": {...}}), the camera's shot ({"shot": "bust"}), the pictures over it
// ({"overlay": {...}}), the screen at night ({"screen": "dim"}) and Standard's touch edition ({"touch_config": ...},
// {"touch_capture": ...}, {"touch_sim": ...}, {"touch_fx": ...}: touch.hpp); those about Standard's 3D avatars are
// refused (Lite has none).
#pragma once

#include <optional>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

#include "lite/backdrop.hpp"
#include "lite/director/behaviour.hpp"
#include "lite/director/speech.hpp"
#include "lite/director/touch.hpp"
#include "lite/json.hpp"
#include "lite/overlay.hpp"

namespace lite {

struct Command {
    enum class Kind : uint8_t {
        Mouth, State, Look, Blink, Set, Unset, ClearAll, Emotion, Gesture, RandomGestures, Perform, Syllable,
        Clock, Poke, Heard, Temperament, GesturesOff, Define, Undefine, Describe, Live, Background, Shot, Overlay, Screen,
        TouchConfig, TouchCapture, TouchSim, TouchFx, Quit
    };
    Kind kind = Kind::Blink;
    float a = 0, b = 0, ease = 0.25f;   // numbers: mouth, look x and y, a set value, clock, heard, intensity...
    State state = State::Idle;
    bool on = false;
    size_t index = 0;
    std::string name;
    std::vector<std::string> names;
    Performance perf;
    json::Value entry;
    std::vector<std::pair<int, float>> live;   // controls (indices into kKeyNames) and values; none: it ends
    std::optional<BackdropSpec> background;   // a picture behind the character, or none
    // A picture over the character: its slot (`name`), the picture's name (none: the slot fades out), where it sits
    // and how it comes and goes; or the screen's mode.
    std::optional<std::string> image;
    overlay::Anchor anchor = overlay::Anchor::Bottom;
    overlay::Look look;
    overlay::Screen screen = overlay::Screen::On;
    // Touch: the core's settings, where its controls are, a finger (`a`, `b`: an effect's place; `name`: its kind).
    TouchConfig touch_config;
    TouchCapture touch_capture;
    TouchSample sample;
};

// One line: its "at" time, if any, and the commands it holds (in the order Standard takes them: by name).
bool parse_command_line(std::string_view line, std::optional<float>& at, std::vector<Command>& out, std::string& error);

// Timed commands, for tests: lines with "at"; empty lines and lines starting with # are skipped.
class Script {
public:
    bool parse(std::string_view text, std::string& error);
    std::vector<Command> take_due(float t);

private:
    std::vector<std::pair<float, Command>> items_;
    size_t next_ = 0;
};

}  // namespace lite
