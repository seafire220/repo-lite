#include "lite/core/mocap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <set>

#include "lite/core/crypto.hpp"
#include "lite/core/speech_text.hpp"

namespace lite::core::mocap {

using json::Value;

// Face landmarks (MediaPipe's 468-point face mesh): the eyes' outer corners, the nose tip, the cheeks' edges and the
// chin. "Right" and "left" are the picture's.
constexpr int kEyeLeft = 33, kEyeRight = 263, kNose = 1, kCheekLeft = 234, kCheekRight = 454, kChin = 152;
const std::array<int, 6> kFacePoints = {kEyeLeft, kEyeRight, kNose, kCheekLeft, kCheekRight, kChin};
// Body landmarks (MediaPipe pose): the person's own right side shows on the picture's left.
const std::array<std::pair<const char*, int>, 9> kPose = {{{"nose", 0}, {"shoulder_l", 12}, {"elbow_l", 14},
                                                           {"wrist_l", 16}, {"shoulder_r", 11}, {"elbow_r", 13},
                                                           {"wrist_r", 15}, {"hip_l", 24}, {"hip_r", 23}}};
const std::array<const char*, 22> kBlendshapes = {
    "eyeLookInLeft",   "eyeLookInRight",   "eyeLookOutLeft",   "eyeLookOutRight", "eyeLookUpLeft",  "eyeLookUpRight",
    "eyeLookDownLeft", "eyeLookDownRight", "browInnerUp",      "browOuterUpLeft", "browOuterUpRight", "browDownLeft",
    "browDownRight",   "mouthSmileLeft",   "mouthSmileRight",  "mouthFrownLeft",  "mouthFrownRight", "eyeSquintLeft",
    "eyeSquintRight",  "jawOpen",          "eyeBlinkLeft",     "eyeBlinkRight"};

namespace {

constexpr double kQuiet = 0.08;      // a track that never moves this far is left out
constexpr double kSimplify = 0.025;  // keys are kept where leaving them out would move a track this much
constexpr double kEase = 0.25;       // seconds eased in at the start and out at the end
constexpr double kNeutral = 0.3;     // seconds at the start that give the person's resting pose
constexpr double kVisible = 0.5;     // how sure the body model must be that a joint is in the picture
constexpr double kRadToDeg = 180.0 / std::numbers::pi;   // Python's math.degrees

double clamp(double x, double lo = -1.2, double hi = 1.2) { return std::max(lo, std::min(hi, x)); }

// Python's round(x, 3): the nearest thousandth, decided on the number's exact value (as printf does).
double round3(double x) {
    char text[64];
    std::snprintf(text, sizeof text, "%.3f", x);
    return std::strtod(text, nullptr);
}

using Point = std::pair<double, double>;

Controls head_controls(const std::map<int, Point>& face) {
    const auto [lx, ly] = face.at(kEyeLeft);
    const auto [rx, ry] = face.at(kEyeRight);
    const auto [nx, ny] = face.at(kNose);
    const double cl = face.at(kCheekLeft).first, cr = face.at(kCheekRight).first;
    const double half = std::max(1e-6, (cr - cl) / 2.0);
    const double yaw = (nx - (cl + cr) / 2.0) / half;                       // nose to the picture's right: turned right
    const double eyes_y = (ly + ry) / 2.0;
    const double pitch = (ny - eyes_y) / std::max(1e-6, face.at(kChin).second - eyes_y);   // bigger looking down
    const double roll = std::atan2(ry - ly, rx - lx) * kRadToDeg;          // clockwise in the picture is positive
    return {{"head_yaw", 2.0 * yaw}, {"head_pitch", -5.0 * pitch}, {"head_roll", roll / 20.0}};
}

Controls face_from_blend(const std::map<std::string, double>& blend) {
    const auto b = [&](const char* name) {
        const auto it = blend.find(name);
        return it == blend.end() ? 0.0 : it->second;
    };
    const auto mean = [&](const char* x, const char* y) { return (b(x) + b(y)) / 2; };
    // The person's right eye shows on the picture's left: looking "in" with it is looking to the picture's right.
    const double gaze_x = mean("eyeLookInRight", "eyeLookOutLeft") - mean("eyeLookOutRight", "eyeLookInLeft");
    const double gaze_y = mean("eyeLookUpLeft", "eyeLookUpRight") - mean("eyeLookDownLeft", "eyeLookDownRight");
    return {{"gaze_x", 1.5 * gaze_x},
            {"gaze_y", 1.5 * gaze_y},
            {"brows", b("browInnerUp") + mean("browOuterUpLeft", "browOuterUpRight") - mean("browDownLeft", "browDownRight")},
            {"smile", 1.2 * (mean("mouthSmileLeft", "mouthSmileRight") - mean("mouthFrownLeft", "mouthFrownRight"))},
            {"eye_smile", mean("eyeSquintLeft", "eyeSquintRight")},
            {"mouth_open", 1.2 * b("jawOpen")},
            {"blink", mean("eyeBlinkLeft", "eyeBlinkRight")}};
}

// One arm: the whole arm at the shoulder (0 hanging, 1 straight out) and the forearm at the elbow (positive raised
// outwards and up, as in a wave; negative bent in towards the body). `outward` is -1 for the arm on the picture's
// left, 1 for the one on its right; `down` is the body's own downward direction.
std::pair<double, double> arm(const std::array<double, 3>& shoulder, const std::array<double, 3>& elbow,
                              const std::array<double, 3>& wrist, int outward, Point down) {
    double ux = elbow[0] - shoulder[0], uy = elbow[1] - shoulder[1];
    double fx = wrist[0] - elbow[0], fy = wrist[1] - elbow[1];
    const auto [dx, dy] = down;   // into the body's frame: x along the shoulders, y down the body
    const double ux2 = ux * dy - uy * dx, uy2 = ux * dx + uy * dy;
    const double fx2 = fx * dy - fy * dx, fy2 = fx * dx + fy * dy;
    ux = ux2, uy = uy2, fx = fx2, fy = fy2;
    const double out = std::atan2(outward * ux, uy) * kRadToDeg;   // the upper arm from hanging straight down
    double bend = std::atan2(ux * fy - uy * fx, ux * fx + uy * fy) * kRadToDeg;   // from the upper arm to the forearm
    bend = outward > 0 ? -bend : bend;
    return {clamp(out / 90.0), clamp(bend / 120.0, -1.0, 1.0)};
}

using Joints = std::map<std::string, std::array<double, 3>>;

std::pair<Controls, Point> shoulder_controls(const Joints& pose) {
    const auto& sl = pose.at("shoulder_l");
    const auto& sr = pose.at("shoulder_r");
    const auto& nose = pose.at("nose");
    const double ax = sr[0] - sl[0], ay = sr[1] - sl[1];
    const double width = std::max(1e-6, std::hypot(ax, ay));
    // How far the nose is above the line through the shoulders, for their width.
    const double above = (ax * (nose[1] - sl[1]) - ay * (nose[0] - sl[0])) / width / width;
    const Point down{-ay / width, ax / width};
    return {{{"shoulders", 3.0 * above}, {"body_roll", std::atan2(ay, ax) * kRadToDeg / 10.0}}, down};
}

Controls body_controls(const Joints& pose) {
    auto [out, down] = shoulder_controls(pose);
    std::tie(out["arm_left"], out["arm_left_b"]) = arm(pose.at("shoulder_l"), pose.at("elbow_l"), pose.at("wrist_l"), -1, down);
    std::tie(out["arm_right"], out["arm_right_b"]) = arm(pose.at("shoulder_r"), pose.at("elbow_r"), pose.at("wrist_r"), 1, down);
    return out;
}

double one_euro_alpha(double cutoff, double dt) {
    const double tau = 1.0 / (2 * std::numbers::pi * cutoff);
    return 1.0 / (1.0 + tau / dt);
}

// Missing readings filled in from their neighbours; none when none were read.
std::optional<std::vector<double>> fill(const std::vector<std::optional<double>>& values) {
    std::vector<size_t> known;
    for (size_t i = 0; i < values.size(); ++i)
        if (values[i]) known.push_back(i);
    if (known.empty()) return std::nullopt;
    std::vector<double> out(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        if (values[i]) {
            out[i] = *values[i];
            continue;
        }
        const auto after_it = std::upper_bound(known.begin(), known.end(), i);
        if (after_it == known.begin()) {
            out[i] = *values[*after_it];
        } else if (after_it == known.end()) {
            out[i] = *values[known.back()];
        } else {
            const size_t before = *(after_it - 1), after = *after_it;
            const double w = static_cast<double>(i - before) / static_cast<double>(after - before);
            out[i] = *values[before] * (1 - w) + *values[after] * w;
        }
    }
    return out;
}

// A number from the phone, checked (Standard's _number and its words: the bounds as Python writes them).
bool number(const Value* v, double low, double high, const char* low_text, const char* high_text, const char* what,
            double& out, std::string& why) {
    if (!v || !v->is_number() || !std::isfinite(v->number()) || v->number() < low || v->number() > high) {
        why = std::string(what) + " is not a number from " + low_text + " to " + high_text;
        return false;
    }
    out = v->number();
    return true;
}

}  // namespace

bool one_sided(std::string_view name) {
    return name == "mouth_open" || name == "blink" || name == "eye_smile" || name == "cheek";
}

Controls face_controls(const std::map<std::string, double>& blend) { return face_from_blend(blend); }

bool mirror_sign(std::string_view name) {
    return name == "head_yaw" || name == "head_roll" || name == "gaze_x" || name == "body_yaw" || name == "body_roll";
}

std::string mirror_name(const std::string& name) {
    return name == "arm_left" ? "arm_right" : name == "arm_right" ? "arm_left"
         : name == "arm_left_b" ? "arm_right_b" : name == "arm_right_b" ? "arm_left_b" : name;
}

double OneEuro::operator()(double value, double dt) {
    if (!x) {
        x = value;
        dx = 0.0;
        return value;
    }
    const double d = (value - *x) / dt;
    double a = one_euro_alpha(d_cutoff, dt);
    dx += a * (d - dx);
    a = one_euro_alpha(min_cutoff + beta * std::abs(dx), dt);
    *x += a * (value - *x);
    return *x;
}

json::Value layout() {
    Value out = Value::make_object();
    Value face = Value::make_array(), blend = Value::make_array(), pose = Value::make_array();
    for (int i : kFacePoints) face.push(Value::make_number(i));
    for (const char* b : kBlendshapes) blend.push(Value::make_string(b));
    for (const auto& [name, i] : kPose) pose.push(Value::make_number(i));
    out.set("face_points", std::move(face));
    out.set("blendshapes", std::move(blend));
    out.set("pose_points", std::move(pose));
    return out;
}

Controls frame_controls(const std::map<int, Point>* face, const std::map<std::string, double>* blend,
                        const std::map<std::string, std::array<double, 4>>* pose) {
    Controls controls;
    if (face && !face->empty()) controls.merge(head_controls(*face));
    if (blend && !blend->empty())
        for (auto& [k, v] : face_from_blend(*blend)) controls[k] = v;
    if (pose && !pose->empty()) {
        // The arms count only when the body model is sure they are in the picture; the shoulders whenever found.
        Joints seen;
        for (const auto& [name, p] : *pose)
            if (p[3] > kVisible || name.starts_with("shoulder") || name.starts_with("nose")) seen[name] = {p[0], p[1], p[2]};
        const auto has = [&](std::initializer_list<const char*> names) {
            return std::all_of(names.begin(), names.end(), [&](const char* n) { return seen.count(n) > 0; });
        };
        if (has({"nose", "shoulder_l", "shoulder_r", "elbow_l", "wrist_l", "elbow_r", "wrist_r"})) {
            for (auto& [k, v] : body_controls(seen)) controls[k] = v;
        } else if (has({"nose", "shoulder_l", "shoulder_r"})) {
            for (auto& [k, v] : shoulder_controls(seen).first) controls[k] = v;
        }
    }
    return controls;
}

Keys simplify(const Keys& points, double epsilon) {
    if (points.size() < 3) return points;
    const auto [t0, v0] = points.front();
    const auto [t1, v1] = points.back();
    double worst = 0.0;
    size_t at = 0;
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        const auto [t, v] = points[i];
        const double line = v0 + (v1 - v0) * (t - t0) / std::max(1e-9, t1 - t0);
        if (std::abs(v - line) > worst) {
            worst = std::abs(v - line);
            at = i;
        }
    }
    if (worst <= epsilon) return {points.front(), points.back()};
    Keys left = simplify(Keys(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(at) + 1), epsilon);
    const Keys right = simplify(Keys(points.begin() + static_cast<std::ptrdiff_t>(at), points.end()), epsilon);
    left.pop_back();
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

bool clip_from_frames(const std::vector<Controls>& frames, double fps, Tracks& out, std::string& why) {
    out.clear();
    if (frames.empty()) return why = "the video has no frames", false;
    const double dt = 1.0 / fps;
    const size_t count = frames.size();
    const double duration = static_cast<double>(count - 1) * dt;
    if (duration < 2 * kEase) return why = "the gesture is too short: film at least a second", false;
    std::set<std::string> names;
    for (const auto& f : frames)
        for (const auto& [k, v] : f) names.insert(k);
    const size_t neutral_frames = std::max<size_t>(1, static_cast<size_t>(kNeutral * fps));
    for (const std::string& name : names) {
        if (name == "blink") continue;   // blinks are the character's own
        std::vector<std::optional<double>> raw;
        for (const auto& f : frames) {
            const auto it = f.find(name);
            raw.push_back(it == f.end() ? std::nullopt : std::optional<double>(it->second));
        }
        auto series = fill(raw);
        if (!series) continue;
        OneEuro smooth;
        for (double& v : *series) v = smooth(v, dt);
        double rest = 0.0;
        if (!one_sided(name)) {
            std::vector<double> first(series->begin(), series->begin() + static_cast<std::ptrdiff_t>(std::min(neutral_frames, series->size())));
            std::sort(first.begin(), first.end());
            rest = first[neutral_frames / 2];
        }
        std::vector<double> values;
        for (size_t i = 0; i < series->size(); ++i) {
            const double t = static_cast<double>(i) * dt;
            double ease = std::min({1.0, t / kEase, (duration - t) / kEase});
            ease = ease * ease * (3 - 2 * ease);
            const double v = ((*series)[i] - rest) * ease;
            values.push_back(one_sided(name) ? clamp(v, 0.0, 1.0) : clamp(v));
        }
        double peak = 0;
        for (double v : values) peak = std::max(peak, std::abs(v));
        if (peak < kQuiet) continue;
        Keys keys;
        for (size_t i = 0; i < values.size(); ++i) keys.emplace_back(round3(static_cast<double>(i) * dt), values[i]);
        keys = simplify(keys, kSimplify);
        for (auto& [t, v] : keys) {
            t = round3(t);
            v = round3(v);
        }
        keys.front().second = keys.back().second = 0.0;
        out.emplace_back(name, std::move(keys));
    }
    if (out.empty()) return why = "nothing moved enough to make a gesture", false;
    return true;
}

Tracks mirror_tracks(const Tracks& tracks) {
    Tracks out;
    for (const auto& [name, keys] : tracks) {
        Keys k = keys;
        if (mirror_sign(name))
            for (auto& [t, v] : k) v = -v;
        std::string to = mirror_name(name);
        // As a Python dictionary: a name given again keeps its place.
        const auto found = std::find_if(out.begin(), out.end(), [&](const auto& t) { return t.first == to; });
        if (found != out.end()) found->second = std::move(k);
        else out.emplace_back(std::move(to), std::move(k));
    }
    return out;
}

json::Value tracks_json(const Tracks& tracks) {
    Value out = Value::make_object();
    for (const auto& [name, keys] : tracks) {
        Value list = Value::make_array();
        for (const auto& [t, v] : keys) list.push(Value::make_array({Value::make_number(t), Value::make_number(v)}));
        out.set(name, std::move(list));
    }
    return out;
}

Tracks tracks_of(const json::Value& v) {
    Tracks out;
    if (!v.is_object()) return out;
    for (const auto& [name, keys] : v.members()) {
        Keys k;
        for (const Value& key : keys.items())
            if (key.is_array() && key.size() == 2) k.emplace_back(key[0].number(), key[1].number());
        out.emplace_back(name, std::move(k));
    }
    return out;
}

json::Value entry_for(const Tracks& tracks, std::string_view kind, std::string_view words) {
    // It needs the control it moves most (the first of the most, as Python's max finds it).
    std::string most;
    double size = -1;
    for (const auto& [name, keys] : tracks) {
        double peak = -1;
        for (const auto& [t, v] : keys) peak = std::max(peak, std::abs(v));
        if (peak > size) {
            size = peak;
            most = name;
        }
    }
    Value out = Value::make_object();
    out.set("kind", Value::make_string(std::string(kind)));
    out.set("needs", Value::make_array({Value::make_string(most)}));
    out.set("tracks", tracks_json(tracks));
    if (!words.empty()) out.set("words", Value::make_string(std::string(words)));
    return out;
}

// ----- a recording from a phone

bool picture_size(const json::Value& body, double& width, double& height, std::string& why) {
    return number(body.find("width"), 16, 8192, "16", "8192", "width", width, why) &&
           number(body.find("height"), 16, 8192, "16", "8192", "height", height, why);
}

bool phone_frame_controls(const json::Value& f, double width, double height, size_t i, Controls& out, std::string& why) {
    const std::string at = "frame " + std::to_string(i);
    if (!f.is_object()) return why = at + " is not an object", false;
    std::optional<std::map<int, Point>> face;
    std::optional<std::map<std::string, double>> blend;
    std::optional<std::map<std::string, std::array<double, 4>>> pose;
    if (const Value* points = f.find("face"); points && !points->is_null()) {
        if (!points->is_array() || points->size() != kFacePoints.size()) return why = at + ": the face needs 6 points", false;
        face.emplace();
        for (size_t k = 0; k < kFacePoints.size(); ++k) {
            const Value& p = (*points)[k];
            if (!p.is_array() || p.size() != 2) return why = at + ": a face point is [x, y]", false;
            double x = 0, y = 0;
            if (!number(&p[0], -2, 3, "-2", "3", "x", x, why) || !number(&p[1], -2, 3, "-2", "3", "y", y, why)) return false;
            (*face)[kFacePoints[k]] = {x * width, y * height};
        }
    }
    if (const Value* scores = f.find("blend"); scores && !scores->is_null()) {
        if (!scores->is_array() || scores->size() != kBlendshapes.size())
            return why = at + ": the face needs 22 expression scores", false;
        blend.emplace();
        for (size_t k = 0; k < kBlendshapes.size(); ++k) {
            double v = 0;
            if (!number(&(*scores)[k], 0, 1, "0", "1", "an expression score", v, why)) return false;
            (*blend)[kBlendshapes[k]] = v;
        }
    }
    if (const Value* points = f.find("pose"); points && !points->is_null()) {
        if (!points->is_array() || points->size() != kPose.size()) return why = at + ": the body needs 9 points", false;
        pose.emplace();
        for (size_t k = 0; k < kPose.size(); ++k) {
            const Value& p = (*points)[k];
            if (!p.is_array() || p.size() != 4) return why = at + ": a body point is [x, y, z, visibility]", false;
            double x = 0, y = 0, z = 0, seen = 0;
            if (!number(&p[0], -2, 3, "-2", "3", "x", x, why) || !number(&p[1], -2, 3, "-2", "3", "y", y, why) ||
                !number(&p[2], -5, 5, "-5", "5", "z", z, why) || !number(&p[3], 0, 1, "0", "1", "visibility", seen, why))
                return false;
            (*pose)[kPose[k].first] = {x * width, y * height, z * width, seen};
        }
    }
    out = frame_controls(face ? &*face : nullptr, blend ? &*blend : nullptr, pose ? &*pose : nullptr);
    return true;
}

bool frames_from_payload(const json::Value& body, std::vector<Controls>& frames, double& fps, std::string& why) {
    frames.clear();
    if (!body.is_object()) return why = "send the landmarks as an object", false;
    double width = 0, height = 0;
    if (!number(body.find("fps"), 2.0, 30.0, "2.0", "30.0", "fps", fps, why)) return false;
    if (!picture_size(body, width, height, why)) return false;
    const Value* raw = body.find("frames");
    if (!raw || !raw->is_array() || raw->size() < 2) return why = "send the landmarks of at least two frames", false;
    if (raw->size() > kMaxFrames || static_cast<double>(raw->size() - 1) / fps > kMaxSeconds + 0.5)
        return why = "a gesture can be 20 seconds at most", false;
    for (size_t i = 0; i < raw->size(); ++i) {
        Controls c;
        if (!phone_frame_controls((*raw)[i], width, height, i, c, why)) return false;
        frames.push_back(std::move(c));
    }
    return true;
}

Tracks fit_keys(const Tracks& tracks, size_t limit) {
    Tracks out;
    for (const auto& [name, keys] : tracks) {
        double epsilon = kSimplify;
        Keys k = keys;
        while (k.size() > limit) {
            epsilon *= 1.5;
            k = simplify(k, epsilon);
        }
        out.emplace_back(name, std::move(k));
    }
    return out;
}

std::vector<std::string> describe(const Tracks& tracks, size_t most) {
    static const std::map<std::string, std::string> moves = {
        {"head_yaw", "turns its head"}, {"head_pitch", "nods"}, {"head_roll", "tilts its head"},
        {"gaze_x", "looks around"}, {"gaze_y", "looks up or down"}, {"brows", "moves its brows"}, {"smile", "smiles"},
        {"eye_smile", "smiles with its eyes"}, {"mouth_open", "opens its mouth"}, {"shoulders", "shrugs"},
        {"body_roll", "leans"}, {"arm_left", "moves an arm"}, {"arm_left_b", "moves an arm"},
        {"arm_right", "moves an arm"}, {"arm_right_b", "moves an arm"}};
    std::vector<std::pair<std::string, double>> peaks;
    double biggest = 0;
    for (const auto& [name, keys] : tracks) {
        double peak = 0;
        bool first = true;
        for (const auto& [t, v] : keys) {
            peak = first ? std::abs(v) : std::max(peak, std::abs(v));
            first = false;
        }
        peaks.emplace_back(name, peak);
        biggest = std::max(biggest, peak);
    }
    const double enough = std::max(0.25, 0.35 * biggest);
    std::stable_sort(peaks.begin(), peaks.end(), [](const auto& a, const auto& b) { return -a.second < -b.second; });
    std::vector<std::string> seen;
    for (const auto& [name, peak] : peaks) {
        const auto it = moves.find(name);
        std::string words = it != moves.end() ? it->second : name;
        if (it == moves.end()) std::replace(words.begin(), words.end(), '_', ' ');
        if ((peak >= enough || seen.empty()) && std::find(seen.begin(), seen.end(), words) == seen.end() && seen.size() < most)
            seen.push_back(words);
    }
    return seen;
}

bool make_clip(const json::Value& body, Tracks& tracks, std::vector<std::string>& moves, std::string& why) {
    std::vector<Controls> frames;
    double fps = 0;
    if (!frames_from_payload(body, frames, fps, why)) return false;
    size_t found = 0;
    for (const auto& f : frames) found += !f.empty();
    const double share = static_cast<double>(found) / static_cast<double>(frames.size());
    if (share < kFoundAtLeast) {
        volatile double percent = 100 * share;   // Python's round(): halves to even
        why = "a person was found in only " + std::to_string(static_cast<long>(std::nearbyint(percent))) +
              "% of the video: film again facing the camera, head and shoulders in view, in good light";
        return false;
    }
    Tracks raw;
    if (!clip_from_frames(frames, fps, raw, why)) return false;
    tracks = fit_keys(raw);
    moves = describe(tracks);
    return true;
}

json::Value entry(const Tracks& tracks, bool mirror, std::string_view kind, std::string_view words) {
    return entry_for(mirror ? mirror_tracks(tracks) : tracks, kind, words);
}

std::string gesture_name(std::string_view label) {
    // As re.sub(r"[^a-z]+", "_", label.lower()).strip("_")[:40].strip("_"), or "my_gesture".
    std::string lowered;
    for (char32_t c : to_u32(label)) {
        if (c >= 'A' && c <= 'Z') lowered += static_cast<char>(c - 'A' + 'a');
        else if (c >= 'a' && c <= 'z') lowered += static_cast<char>(c);
        else if (c == 0x212A) lowered += 'k';    // the Kelvin sign lowers to k
        else if (c == 0x0130) lowered += "i_";   // I with a dot lowers to i and a combining dot
        else lowered += '_';
    }
    std::string name;
    for (char c : lowered)
        if (c != '_' || name.empty() || name.back() != '_') name += c;
    const auto strip = [](std::string s) {
        const size_t a = s.find_first_not_of('_');
        if (a == std::string::npos) return std::string();
        return s.substr(a, s.find_last_not_of('_') - a + 1);
    };
    name = strip(strip(name).substr(0, 40));
    return name.empty() ? "my_gesture" : name;
}

// ----- the recording under way

Recorder::Session& Recorder::start(double now) {
    static constexpr std::string_view kLetters = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";   // none to mix up when typed
    Session s;
    while (s.code.size() < 6) {
        uint8_t byte[1];
        crypto::random_bytes(byte);
        if (byte[0] < 248) s.code += kLetters[byte[0] % kLetters.size()];   // 248 = 8 x 31: each letter as likely
    }
    s.expires = now + kLifetime;
    session_ = std::move(s);
    return *session_;
}

Recorder::Session* Recorder::current(double now) {
    if (session_ && session_->expires <= now) session_.reset();
    return session_ ? &*session_ : nullptr;
}

Recorder::Session* Recorder::find(std::string_view code, double now, std::string& why, bool& locked) {
    locked = false;
    while (!wrong_.empty() && wrong_.front() < now - 60) wrong_.pop_front();
    if (static_cast<int>(wrong_.size()) >= kWrongCodesAMinute) {
        locked = true;
        why = "too many wrong codes: wait a minute, then open the link again";
        return nullptr;
    }
    Session* s = current(now);
    std::string given;
    for (char c : code) {
        const char up = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
        if ((up >= 'A' && up <= 'Z') || (up >= '0' && up <= '9')) given += up;
    }
    if (s && crypto::same(given, s->code)) return s;
    wrong_.push_back(now);
    why = "this link has ended: ask for a new one on the device's settings page (Animation tab)";
    return nullptr;
}

}  // namespace lite::core::mocap
