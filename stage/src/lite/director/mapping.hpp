// Connects the stage's fixed controls (mouth, blink, head, body, breath...) to the puppet's settings by their
// conventional names, either axis of a two-axis setting included (Standard's stage/src/mapping.rs, ported).
// Also the overrides: settings driven directly, eased in and out (Standard's stage/src/overrides.rs).
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/director/behaviour.hpp"
#include "lite/json.hpp"
#include "lite/puppet.hpp"

namespace lite {

enum class Control : uint8_t {
    MouthOpen, BlinkLeft, BlinkRight, HeadYaw, HeadPitch, HeadRoll, BodyYaw, BodyPitch, BodyRoll, Breath, GazeX,
    GazeY, BrowLeft, BrowRight, Smile, ArmLeft, ArmRight, ArmLeftB, ArmRightB, Shoulders, EyeSmileLeft,
    EyeSmileRight, Cheek, BrowFormLeft, BrowFormRight, VowelA, VowelI, VowelU, VowelE, VowelO, HeadTurn, Count
};

const char* control_key(Control c);        // "mouth_open", "blink_left"...
const char* control_pose_key(Control c);   // the controls field it reads: "blink" for both eyes...

struct Target {
    int param = 0;
    int axis = 0;                    // 0: x, 1: y
    float lo = 0, hi = 1, mid = 0;   // the setting at the control's lowest, highest, and (from -1 to 1) at 0
};

class Mapper {
public:
    // Map controls by recognising conventional setting names.
    static Mapper automatic(const Puppet& puppet);
    // The owner's movement settings on top: {"mouth_open": {"param": "Name", "axis": "y", "min": 0, "max": 1,
    // "invert": false, "rest": 0}, "cheek": null, ...}. Returns false (and why) when the file does not fit the
    // puppet.
    static bool with_overrides(const Puppet& puppet, const json::Value& spec, Mapper& out, std::string& error);

    // Whether a controls field reaches one of the character's settings.
    bool drives(std::string_view pose_key) const;
    // The settings for this frame's controls, written into values (one per puppet setting, the axis each
    // control reaches).
    void resolve(const Controls& c, std::span<Vec2> values) const;
    const std::vector<std::pair<Control, Target>>& targets() const { return targets_; }

private:
    std::vector<std::pair<Control, Target>> targets_;
};

// Settings driven directly ({"set": {...}}): each eases in, holds, and eases out when cleared, replacing what
// the behaviour gives the setting while it is present.
class Overrides {
public:
    explicit Overrides(const Puppet& puppet) : puppet_(puppet) {}
    // False when the puppet has no such setting.
    bool set(std::string_view name, Vec2 value, float ease);
    void clear(std::string_view name, float ease);
    void clear_all(float ease);
    bool empty() const { return entries_.empty(); }
    void apply(float dt, std::span<Vec2> values);

private:
    struct Entry {
        int param;
        Vec2 value, target;
        float weight;
        bool leaving;
        float ease;
    };
    const Puppet& puppet_;
    std::vector<Entry> entries_;
};

}  // namespace lite
