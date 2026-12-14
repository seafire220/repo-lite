// The core's link to the stage that draws the character (the main project's core/companion/stage_link.py, ported).
// Commands go out as Standard's own JSON lines ({"state": "speaking"}, {"mouth": 0.42}, {"emotion": "happy",
// "intensity": 1.0} ...); what the character can do comes back in the stage's "ready" event, for the conversation
// to plan with.
//
// On the board the stage runs in the same program, drawn by another task: the lines wait in a StageLink::Lines
// queue that the drawing task empties before each frame (lite-host does the same). Safe to use from any thread.
#pragma once

#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/core/planner.hpp"
#include "lite/json.hpp"

namespace lite::core {

extern const std::vector<std::string> kDefaultGestures;   // nod, shake, bow, tilt: until the stage says

// The stage's movements, in the order the movement settings show them, with plain names (Standard's CONTROLS).
extern const std::vector<std::pair<std::string, std::string>> kMovements;
std::string movement_label(std::string_view control);   // "" for one that is not a movement
// How much of the character the screen shows (Standard's SHOTS): head to thighs, head and shoulders, the whole body.
extern const std::vector<std::string> kShots;

class StageLink {
public:
    using Send = std::function<bool(const std::string& line)>;
    explicit StageLink(Send send = nullptr) : send_(std::move(send)) {}
    void set_send(Send send);

    // What the stage says, a JSON line: its "ready" and "library" events tell what the character can do.
    void event(std::string_view line);

    bool send(const std::string& line);
    void state(std::string_view name);
    void mouth(double level);
    void perform(const Plan& plan);   // a sentence starts: its syllables' mouth shapes and the movements tied to them
    void syllable(int k);
    void blink();
    void express(std::string_view emotion, double intensity = 1.0);   // only when the feeling changes
    bool gesture(std::string_view name, double intensity = 1.0);      // only one this character can make
    void random_gestures(bool on);
    void temperament(double energy, double expressiveness);
    void gestures_off(const std::set<std::string>& names);
    void clock(double hour);
    void poke();
    void heard(double level);
    // Add a gesture or idle action to the stage's library, or change one; put a changed one back as built, or take an
    // added one away (Standard's define and undefine).
    bool define(const std::string& name, const json::Value& entry);
    bool undefine(const std::string& name);
    // The stage's whole library ({"clips", "controls"}), asked for now and waited for; null if the stage does not
    // answer in time (Standard's describe_library). And the library as last described (null until then).
    json::Value describe(double timeout = 3.0);
    json::Value library() const;

    // What the character can do, as the stage last said (copies: it may change at any time).
    std::vector<std::string> gestures() const;
    std::set<std::string> disabled() const;
    std::map<std::string, float> strokes() const;
    std::vector<std::string> emotions() const;
    std::vector<std::string> actions() const;
    std::vector<std::string> params() const;
    std::set<std::string> controls() const;   // the controls this character has (none until the stage says)
    // For the movement settings: the character's own settings ([{"name", "vec2", "min", "max", "default"}]) and what
    // drives what now ([{"control", "param", "axis", "min", "max", "rest"}]), as the stage last said (empty until then).
    json::Value param_info() const;
    json::Value controls_now() const;
    std::string expression() const;
    // The screen's size in pixels, as the stage's "ready" event last said (the board's 1024 by 600 until then): the
    // pictures over the character are drawn for it.
    std::pair<int, int> screen() const;

    // Lines waiting for the drawing task.
    class Lines {
    public:
        bool put(const std::string& line);
        std::vector<std::string> take();   // all waiting, in order

    private:
        std::mutex mutex_;
        std::vector<std::string> lines_;
    };

private:
    mutable std::mutex mutex_;
    Send send_;
    std::string expression_ = "neutral";
    std::vector<std::string> gestures_ = kDefaultGestures, emotions_, actions_, params_;
    std::set<std::string> disabled_, controls_;
    std::map<std::string, float> strokes_;
    int width_ = 1024, height_ = 600;
    json::Value library_;          // as last described
    json::Value param_info_ = json::Value::make_array(), controls_now_ = json::Value::make_array();
    unsigned described_ = 0;       // how many descriptions have come
    std::condition_variable described_cv_;

    bool send_locked(const std::string& line);
};

// A number as Standard's JSON writes round(x, places): the shortest form, "1.0" for a whole one.
std::string json_number(double value, int places);

}  // namespace lite::core
