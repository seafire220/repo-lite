// The character copies a person live ("Copy me": the main project's core/companion/live_motion.py, ported, and
// checked against it: tools/record_standard/record_live.py).
//
// Two kinds of source give it frames, one at a time: the live camera in a phone's browser (Standard's recorder page,
// over a WebSocket: the same MediaPipe points a phone sends when it records a gesture, made into controls by
// mocap.*), and a face-tracking app on the phone (VTube Studio or MeowFace, iFacialMocap: phone_apps.*). Each frame's
// controls are measured from the person's resting pose (their first second, or again when they recentre), turned
// like a reflection if the owner wants (the default), smoothed, and sent to the stage at most 30 times a second as
// {"live": {...}} (stage/src/lite/director/live.*); the stage hands the controls back to the character when updates
// stop. What is shown can also be recorded, up to 20 seconds, into a gesture, made into a clip exactly as a filmed
// one is.
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lite/core/mocap.hpp"
#include "lite/json.hpp"

namespace lite::core::live {

constexpr double kRate = 30.0;       // updates a second to the stage, at most
constexpr double kCalibrate = 1.0;   // seconds of frames that give the resting pose
constexpr double kRecordFps = 15.0;
constexpr double kLost = 2.0;        // seconds without a frame: the source has gone quiet

using mocap::Controls;

// The same controls with left and right swapped, as a reflection moves.
Controls mirrored(const Controls& controls);
// Up and down the other way (for an app whose nod comes the other way).
Controls flipped(const Controls& controls);
// Frames [(time, controls)] at a steady rate: each step takes the controls of the frame nearest it (frames come
// unevenly over a network).
std::vector<Controls> resample(const std::vector<std::pair<double, Controls>>& frames, double fps);

class LiveMotion {
public:
    // `send`: a line for the stage; `clock`: seconds, steadily; `speaking`: whether the character is talking (its
    // mouth is its own then); `changed`: told when the status changes (for the settings page), never while it holds
    // its lock, so it may ask for the status.
    LiveMotion(std::function<void(const std::string&)> send, std::function<double()> clock, std::function<bool()> speaking,
               std::function<void()> changed);

    // A source starts (a new one takes over from any other), and stops (only if it is `kind`, when given): the
    // character has its controls back.
    void begin(const std::string& kind, const std::string& label = "", std::optional<bool> mirror = std::nullopt, bool flip = false);
    void end(const std::string& kind = "");
    // Take the resting pose again (the person sits differently now).
    void recentre();
    void set_mirror(bool on);
    void set_flip(bool on);

    // One frame's controls (mocap's, not yet measured from rest) from the source `kind`: whether it was used.
    bool frame(const Controls& controls, const std::string& kind);

    // Recording what is shown, up to 20 seconds; false, with why in Standard's words. A recording that stopped by
    // itself at the longest a gesture can be is given once, when asked for.
    bool start_recording(std::string& why);
    bool stop_recording(mocap::Tracks& out, std::string& why);

    // For the settings page (Standard's status).
    json::Value status();
    bool on();

private:
    struct Smooth {
        mocap::OneEuro filter{1.5, 0.5, 1.0, std::nullopt, 0.0};
        std::optional<double> last;
    };
    void fresh();
    bool stop_locked(mocap::Tracks& out, std::string& why, bool& changed);

    std::function<void(const std::string&)> send_;
    std::function<double()> clock_;
    std::function<bool()> speaking_;
    std::function<void()> changed_;
    std::mutex mutex_;
    struct Source {
        std::string kind, label;
        double since = 0;
    };
    std::optional<Source> source_;
    bool mirror_ = true, flip_ = false;
    std::optional<Controls> rest_;
    std::vector<std::pair<double, Controls>> calibrating_;
    std::map<std::string, Smooth> filters_;
    double last_sent_ = 0;
    std::deque<double> times_;
    bool face_ = false;
    std::optional<std::vector<std::pair<double, Controls>>> recording_;
    std::optional<mocap::Tracks> recorded_;
    std::string record_error_;
};

}  // namespace lite::core::live
