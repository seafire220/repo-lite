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

#include "lite/backdrop.hpp"
#include "lite/overlay.hpp"
#include "lite/director/behaviour.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/director.hpp"
#include "lite/director/live.hpp"
#include "lite/director/mapping.hpp"
#include "lite/director/motion.hpp"
#include "lite/director/speech.hpp"
#include "lite/director/touch.hpp"
#include "lite/fx.hpp"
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

    // Say what the character is and can do, as Standard's stage does when its window opens ({"event": "ready", ...}
    // with its settings, controls, moods, the gestures and idle actions it can make, and when each gesture lands):
    // the core plans gestures and their timing from it, and the settings page shows it. Once the screen is ready.
    void ready(int width, int height);

    // How the platform reads a picture for {"background": ...}: the file at `path` (on the board, the microSD card),
    // or false with why. Without it, pictures cannot be shown, and the stage says so.
    std::function<bool(const std::string& path, Image& out, std::string& why)> load_picture;
    // Where the core leaves the pictures it shows over the character ({"overlay": ...}, overlay.hpp). Without it,
    // none can be shown, and the stage says so.
    OverlayShelf* shelf = nullptr;

    // Use the owner's movement settings for this character (false, with why, if they do not fit it).
    bool set_mapping(const json::Value& spec, std::string& error);
    void handle(const Command& command);
    // Advance a frame of dt seconds. Afterwards: the settings, the pose and the controls of this frame. Once a second
    // of frames, the stage says what the character is doing (Standard's "heartbeat": its state, mood, gestures and
    // the parts they hold, the budget, the drives, frames a second and the time each took), for the settings page.
    void tick(float dt);
    // How long the platform took to draw the frame just ticked, in seconds (for the heartbeat's draw_ms).
    void note_draw(double seconds) { draw_time_ += seconds; }
    bool quit() const { return quit_; }
    // The picture behind the character: drawn into each strip before the character (backdrop.hpp).
    const Backdrop& backdrop() const { return backdrop_; }
    // The pictures over the character and the screen's veil at night: drawn into each strip after it (overlay.hpp).
    const Overlays& overlays() const { return overlays_; }
    // The screen is dark: the character is neither moved nor drawn (as on Standard), only the pictures over the dark.
    bool dark() const { return overlays_.dark(); }

    // Where the camera looks, in the puppet's units (x0, y0, x1, y1), for the platform to frame each frame with
    // (Camera::fit): the whole figure, or the platform's own view (set_view), until the core asks for a shot
    // ({"shot": "upper"}: from the waist up; "bust": the head and shoulders; "full": all of it); then the camera
    // eases there, as on Standard (its stage/src/main.rs, view_target and the frame's easing).
    std::array<float, 4> view() const;
    void set_view(const std::array<float, 4>& view) { base_view_ = view; }
    // Start at a shot ("full", "upper" or "bust"), the camera there at once, as Standard's stage given --shot: for the
    // shot the owner chose for the character, before the first frame. False for a name that is not a shot.
    bool set_shot(std::string_view name);
    // The head, as Standard's stage finds it for framing and touch: from the face Character Studio named, with
    // the hair round it; else the top fifth of the figure.
    std::optional<std::array<float, 4>> head() const;
    // The head, face and body in the puppet's units, for touch (Standard's PuppetInfo::touch_boxes): the face as
    // named, else the lower part of the head; the body below the head, a little wider than it.
    std::optional<std::array<Rect, 3>> touch_boxes() const;

    // Touch (Standard's touch edition, touch.hpp): where the character is on the screen now, and the effects, drawn
    // into each strip after the character (draw_under) and after the pictures over it (draw_over).
    const TouchEngine& touch() const { return touch_; }
    const FxState& fx() const { return fx_; }

    std::span<const Vec2> animated() const { return animated_; }   // what the animation sets (before the physics)
    std::span<const Vec2> values() const { return values_; }       // after the physics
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
    Live live_;   // a person's movement, copied live (live.hpp)
    // The heartbeat: frames and seconds since the last, and the time spent moving and drawing them.
    int frames_since_beat_ = 0;
    double beat_seconds_ = 0, update_time_ = 0, draw_time_ = 0;
    void heartbeat(float dt);
    void announce_library(bool clips);
    Director director_;
    Overrides overrides_;
    Physics physics_;
    Pose pose_;
    Controls controls_;
    Values animated_, values_;
    Backdrop backdrop_;
    Overlays overlays_;
    int screen_width_ = 1024, screen_height_ = 600;   // the board's screen, until ready() says otherwise
    enum class Shot : uint8_t { Full, Upper, Bust };
    std::optional<Shot> shot_;
    std::optional<std::array<float, 4>> base_view_, view_now_;
    std::array<float, 4> view_target() const;
    float heard_ = 0;
    bool quit_ = false;
    TouchEngine touch_;
    FxState fx_{0x5eed7a11};
    void on_touch(const TouchSample& sample);
    void touch_output(const TouchOutput& out);
    void update_regions();

    void emit(const std::string& json);
    void set_background(const std::optional<BackdropSpec>& spec);
    void react(std::span<const char* const> reactions);
    void gesture_event(const std::string& name, const char* cause, const Start& s, bool report_skipped);
};

}  // namespace lite
