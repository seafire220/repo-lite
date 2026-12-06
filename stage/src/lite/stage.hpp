// The stage: Lite's character, moving and drawn. Each frame it does what Standard's stage does for an Inochi2D
// puppet (stage/src/main.rs, draw and handle): the director's drives, the behaviour's breathing, blinking and
// gaze, the mood and its gestures, the speech's mouth shapes, the mapping to the puppet's settings and the
// overrides on top; then the hair physics and the pose. Commands come in as Standard's (commands.hpp); events go
// out as Standard's JSON lines.
#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

#include "lite/director/behaviour.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/director.hpp"
#include "lite/director/mapping.hpp"
#include "lite/director/motion.hpp"
#include "lite/director/speech.hpp"
#include "lite/physics.hpp"
#include "lite/puppet.hpp"

namespace lite {

class Stage {
public:
    struct Options {
        uint64_t seed = 1;
        bool still = false;   // no idle movement or gestures of its own: only what is commanded
    };

    Stage(const Puppet& puppet, Library library, Options options);
    Stage(const Puppet& puppet, Library library) : Stage(puppet, std::move(library), Options{}) {}

    // Where events go: one JSON object per call ({"event": "gesture", "name": "nod", "cause": "speech"}...).
    std::function<void(const std::string&)> on_event;

    // Use the owner's movement settings for this character (false, with why, if they do not fit it).
    bool set_mapping(const json::Value& spec, std::string& error);
    void handle(const Command& command);
    // Advance a frame of dt seconds. Afterwards: the settings, the pose and the controls of this frame.
    void tick(float dt);
    bool quit() const { return quit_; }

    std::span<const float> animated() const { return animated_; }   // what the animation sets (before the physics)
    std::span<const float> values() const { return values_; }       // after the physics
    const Pose& pose() const { return pose_; }
    const Controls& controls() const { return controls_; }
    const Behaviour& behaviour() const { return behaviour_; }
    const Director& director() const { return director_; }
    const Motion& motion() const { return motion_; }
    const Puppet& puppet() const { return puppet_; }

private:
    const Puppet& puppet_;
    Options options_;
    Mapper mapper_;
    Behaviour behaviour_;
    Motion motion_;
    Speech speech_;
    Director director_;
    Overrides overrides_;
    Physics physics_;
    Pose pose_;
    Controls controls_;
    std::vector<float> animated_, values_;
    float heard_ = 0;
    bool quit_ = false;

    void emit(const std::string& json);
    void react(std::span<const char* const> reactions);
    void gesture_event(const std::string& name, const char* cause, const Start& s, bool report_skipped);
};

}  // namespace lite
