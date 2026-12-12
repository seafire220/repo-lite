// Gestures from a person's movement, filmed with a phone (the main project's core/companion/mocap.py and
// phone_record.py, ported, and checked against them: tools/record_standard/record_mocap.py).
//
// The phone finds the face and body in its own video with MediaPipe, in its browser, and sends only the landmarks:
// the video never leaves it. Here they become the stage's controls (the head's turn, nod and tilt; where the eyes
// look; the brows, smile, smiling eyes and mouth; the shoulders and the body's tilt; each arm at the shoulder and the
// elbow), smoothed (the 1-euro filter), measured from the pose at the start, eased in and out so the clip starts and
// ends at rest, cut down to the keys that matter, and written as the motion library writes a clip. A recording is one
// at a time, opened by a one-time code in a link, for 30 minutes.
#pragma once

#include <array>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/json.hpp"

namespace lite::core::mocap {

// What the phone is told to send for each frame, in this order: MediaPipe's face points, its face blendshapes by
// name, and its body points (Standard's LAYOUT).
extern const std::array<int, 6> kFacePoints;
extern const std::array<const char*, 22> kBlendshapes;
extern const std::array<std::pair<const char*, int>, 9> kPose;   // the joint's name, MediaPipe's number
json::Value layout();

constexpr double kMaxSeconds = 20.0;
constexpr size_t kMaxFrames = 601;
constexpr double kFoundAtLeast = 0.5;   // the share of frames a person must be found in

using Controls = std::map<std::string, double>;
using Keys = std::vector<std::pair<double, double>>;
using Tracks = std::vector<std::pair<std::string, Keys>>;   // in order, as Standard's dictionaries keep them

// One frame's controls from whatever was found in it: face points (by MediaPipe's number, picture coordinates),
// blendshapes (by name) and body points (by joint: x, y, z, visibility). Missing parts are absent.
Controls frame_controls(const std::map<int, std::pair<double, double>>* face, const std::map<std::string, double>* blend,
                        const std::map<std::string, std::array<double, 4>>* pose);
// A clip's tracks from per-frame controls, `fps` frames a second; false, with why in Standard's words, when the
// recording is too short or nothing moved enough.
bool clip_from_frames(const std::vector<Controls>& frames, double fps, Tracks& out, std::string& why);
// Ramer-Douglas-Peucker: the keys a track needs to stay within `epsilon` of itself.
Keys simplify(const Keys& points, double epsilon);
// The same clip with left and right swapped: turns and tilts the other way, the arms swapped.
Tracks mirror_tracks(const Tracks& tracks);
// A library entry: it needs the control it moves most.
json::Value entry_for(const Tracks& tracks, std::string_view kind = "gesture", std::string_view words = "");

// ----- for copying a person live (live_motion.*, phone_apps.*)

// The controls that only go one way, 0 to 1 (an open mouth, a blink, smiling eyes, a cheek); the rest go -1.2 to 1.2.
bool one_sided(std::string_view name);
// The face's controls from its expression scores (ARKit's blendshapes, by name), as a video's.
Controls face_controls(const std::map<std::string, double>& blend);
// Turned like a reflection: these change sign, and the arms swap.
bool mirror_sign(std::string_view name);
std::string mirror_name(const std::string& name);

// The 1-euro filter (Casiez, Roussel and Vogel, 2012): smooths jitter, keeps quick moves quick.
struct OneEuro {
    double min_cutoff = 1.0, beta = 0.5, d_cutoff = 1.0;
    std::optional<double> x;
    double dx = 0;
    double operator()(double value, double dt);
};

// ----- a recording from a phone (phone_record.py)

// The picture's width and height from what a phone sends, checked.
bool picture_size(const json::Value& body, double& width, double& height, std::string& why);
// One frame of what a phone sends (the `i`th, for the words), checked, as the stage's controls.
bool phone_frame_controls(const json::Value& frame, double width, double height, size_t i, Controls& out, std::string& why);
// Per-frame controls and the frame rate from what the phone sends; false, with why, when it breaks the rules.
bool frames_from_payload(const json::Value& body, std::vector<Controls>& frames, double& fps, std::string& why);
// Tracks with at most `limit` keys each: a busy one is thinned until it fits.
Tracks fit_keys(const Tracks& tracks, size_t limit = 200);
// The clip's tracks from the phone's landmarks, and what it does in words; false, with why.
bool make_clip(const json::Value& body, Tracks& tracks, std::vector<std::string>& moves, std::string& why);
// What the clip does, in words: its main movements, the biggest first.
std::vector<std::string> describe(const Tracks& tracks, size_t most = 4);
// The library entry for the tracks, mirrored if asked.
json::Value entry(const Tracks& tracks, bool mirror = false, std::string_view kind = "gesture", std::string_view words = "");
// A gesture's name from what the owner called it: "Little dance!" -> little_dance.
std::string gesture_name(std::string_view label);
// Tracks as JSON ({control: [[seconds, value], ...]}, in their order), and back.
json::Value tracks_json(const Tracks& tracks);
Tracks tracks_of(const json::Value& v);

// One recording at a time: the code a phone uses, what it has sent, and what came of it.
class Recorder {
public:
    static constexpr double kLifetime = 30 * 60;
    static constexpr int kWrongCodesAMinute = 30;
    struct Session {
        std::string code;
        double expires = 0;
        std::string state = "waiting";   // waiting, opened, ready, saved
        std::optional<Tracks> tracks;
        std::vector<std::string> moves, saved;
        double seconds = 0;
    };
    // A new code (any earlier one stops working).
    Session& start(double now);
    void end() { session_.reset(); }
    // The recording under way, or none once it has run out of time.
    Session* current(double now);
    // The recording a phone's code opens; none, with why (and `locked` after too many wrong codes in a minute, so a
    // code cannot be found by trying them all).
    Session* find(std::string_view code, double now, std::string& why, bool& locked);

private:
    std::optional<Session> session_;
    std::deque<double> wrong_;
};

}  // namespace lite::core::mocap
