#include "lite/director/mapping.hpp"

#include <algorithm>
#include <cctype>

namespace lite {

namespace {

struct Candidate {
    const char* name;
    int axis;
    bool inverted;
};

struct ControlInfo {
    const char* key;
    const char* pose_key;
    bool bipolar;   // runs from -1 to 1 with 0 at the setting's default; else 0 to 1 across its range
    std::vector<Candidate> candidates;
};

// Standard's candidates, in its order: the Inochi2D convention first (two-axis settings such as "Head::
// Yaw-Pitch", one axis per control), then the Live2D-style names automatic riggers emit.
const std::vector<ControlInfo>& controls() {
    static const std::vector<ControlInfo> all = {
        {"mouth_open", "mouth_open", false, {{"Mouth:: Shape", 1, false}, {"Mouth:: Open", 0, false}, {"ParamMouthOpenY", 0, false}}},
        {"blink_left", "blink", false, {{"Eye:: Left:: Blink", 0, false}, {"ParamEyeLOpen", 0, true}}},
        {"blink_right", "blink", false, {{"Eye:: Right:: Blink", 0, false}, {"ParamEyeROpen", 0, true}}},
        {"head_yaw", "head_yaw", true, {{"Head:: Yaw-Pitch", 0, false}, {"ParamAngleX", 0, false}}},
        {"head_pitch", "head_pitch", true, {{"Head:: Yaw-Pitch", 1, false}, {"ParamAngleY", 0, false}}},
        {"head_roll", "head_roll", true, {{"Head:: Roll", 0, false}, {"ParamAngleZ", 0, false}}},
        {"body_yaw", "body_yaw", true, {{"Body:: Yaw-Pitch", 0, false}, {"ParamBodyAngleX", 0, false}}},
        {"body_pitch", "body_pitch", true, {{"Body:: Yaw-Pitch", 1, false}, {"ParamBodyAngleY", 0, false}}},
        {"body_roll", "body_roll", true, {{"Body:: Roll", 0, false}, {"ParamBodyAngleZ", 0, false}}},
        {"breath", "breath", false, {{"Breath", 0, false}, {"ParamBreath", 0, false}}},
        {"gaze_x", "gaze_x", true, {{"ParamEyeBallX", 0, false}}},
        {"gaze_y", "gaze_y", true, {{"ParamEyeBallY", 0, false}}},
        {"brow_left", "brows", true, {{"ParamBrowLY", 0, false}}},
        {"brow_right", "brows", true, {{"ParamBrowRY", 0, false}}},
        {"smile", "smile", true, {{"ParamMouthForm", 0, false}}},
        {"arm_left", "arm_left", true, {{"ParamArmLA", 0, false}}},
        {"arm_right", "arm_right", true, {{"ParamArmRA", 0, false}}},
        {"arm_left_b", "arm_left_b", true, {{"ParamArmLB", 0, false}}},
        {"arm_right_b", "arm_right_b", true, {{"ParamArmRB", 0, false}}},
        {"shoulders", "shoulders", true, {{"ParamShoulderY", 0, false}}},
        {"eye_smile_left", "eye_smile", false, {{"ParamEyeLSmile", 0, false}}},
        {"eye_smile_right", "eye_smile", false, {{"ParamEyeRSmile", 0, false}}},
        {"cheek", "cheek", false, {{"ParamCheek", 0, false}}},
        {"brow_form_left", "brow_form", true, {{"ParamBrowLForm", 0, false}}},
        {"brow_form_right", "brow_form", true, {{"ParamBrowRForm", 0, false}}},
        {"vowel_a", "vowel_a", false, {{"ParamA", 0, false}, {"ParamMouthA", 0, false}}},
        {"vowel_i", "vowel_i", false, {{"ParamI", 0, false}, {"ParamMouthI", 0, false}}},
        {"vowel_u", "vowel_u", false, {{"ParamU", 0, false}, {"ParamMouthU", 0, false}}},
        {"vowel_e", "vowel_e", false, {{"ParamE", 0, false}, {"ParamMouthE", 0, false}}},
        {"vowel_o", "vowel_o", false, {{"ParamO", 0, false}, {"ParamMouthO", 0, false}}},
        {"head_turn", "head_turn", true, {{"ParamHeadTurn", 0, false}}},
    };
    return all;
}

float value_of(Control c, const Controls& p) {
    switch (c) {
        case Control::MouthOpen: return p.mouth_open;
        case Control::BlinkLeft:
        case Control::BlinkRight: return p.blink;
        case Control::HeadYaw: return p.head_yaw;
        case Control::HeadPitch: return p.head_pitch;
        case Control::HeadRoll: return p.head_roll;
        case Control::BodyYaw: return p.body_yaw;
        case Control::BodyPitch: return p.body_pitch;
        case Control::BodyRoll: return p.body_roll;
        case Control::Breath: return p.breath;
        case Control::GazeX: return p.gaze_x;
        case Control::GazeY: return p.gaze_y;
        case Control::BrowLeft:
        case Control::BrowRight: return p.brows;
        case Control::Smile: return p.smile;
        case Control::ArmLeft: return p.arm_left;
        case Control::ArmRight: return p.arm_right;
        case Control::ArmLeftB: return p.arm_left_b;
        case Control::ArmRightB: return p.arm_right_b;
        case Control::Shoulders: return p.shoulders;
        case Control::EyeSmileLeft:
        case Control::EyeSmileRight: return p.eye_smile;
        case Control::Cheek: return p.cheek;
        case Control::BrowFormLeft:
        case Control::BrowFormRight: return p.brow_form;
        case Control::VowelA: return p.vowel_a;
        case Control::VowelI: return p.vowel_i;
        case Control::VowelU: return p.vowel_u;
        case Control::VowelE: return p.vowel_e;
        case Control::VowelO: return p.vowel_o;
        case Control::HeadTurn: return p.head_turn;
        default: return 0.0f;
    }
}

float target_value(const Target& t, float u, bool bipolar) {
    if (!bipolar) return t.lo + clampf(u, 0.0f, 1.0f) * (t.hi - t.lo);
    u = clampf(u, -1.0f, 1.0f);
    return u >= 0.0f ? t.mid + u * (t.hi - t.mid) : t.mid - u * (t.lo - t.mid);
}

bool same_name(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

int find(const Puppet& p, std::string_view name) {
    for (size_t i = 0; i < p.params.size(); ++i)
        if (same_name(p.params[i].name, name)) return static_cast<int>(i);
    return -1;
}

// One axis of a setting: its range and default.
struct AxisRange {
    float min, max, def;
};
AxisRange axis_of(const Param& p, int axis) { return axis == 0 ? AxisRange{p.min, p.max, p.def} : AxisRange{p.y.min, p.y.max, p.y.def}; }

// The default, kept inside the range.
float neutral(const Param& p, int axis, float lo, float hi) { return clampf(axis_of(p, axis).def, fmin_(lo, hi), fmax_(lo, hi)); }

}  // namespace

const char* control_key(Control c) { return controls()[static_cast<size_t>(c)].key; }
const char* control_pose_key(Control c) { return controls()[static_cast<size_t>(c)].pose_key; }

Mapper Mapper::automatic(const Puppet& puppet) {
    Mapper m;
    const auto& all = controls();
    for (size_t c = 0; c < all.size(); ++c) {
        for (const Candidate& cand : all[c].candidates) {
            int i = find(puppet, cand.name);
            if (i < 0) continue;
            const Param& p = puppet.params[i];
            AxisRange a = axis_of(p, cand.axis);
            float lo = cand.inverted ? a.max : a.min, hi = cand.inverted ? a.min : a.max;
            m.targets_.emplace_back(static_cast<Control>(c), Target{i, cand.axis, lo, hi, neutral(p, cand.axis, lo, hi)});
            break;
        }
    }
    return m;
}

bool Mapper::with_overrides(const Puppet& puppet, const json::Value& spec, Mapper& out, std::string& error) {
    Mapper m = automatic(puppet);
    if (!spec.is_object()) return error = "the mapping must be a JSON object", false;
    // In name order, as Standard reads it.
    std::vector<const std::pair<std::string, json::Value>*> members;
    for (const auto& member : spec.members()) members.push_back(&member);
    std::stable_sort(members.begin(), members.end(), [](auto* a, auto* b) { return a->first < b->first; });
    const auto& all = controls();
    for (const auto* member : members) {
        const std::string& key = member->first;
        const json::Value& s = member->second;
        auto found = std::find_if(all.begin(), all.end(), [&](const ControlInfo& c) { return key == c.key; });
        if (found == all.end()) return error = "unknown control '" + key + "' in the mapping", false;
        Control control = static_cast<Control>(found - all.begin());
        std::erase_if(m.targets_, [&](const auto& t) { return t.first == control; });
        if (s.is_null()) continue;
        if (!s["param"].is_string()) return error = "'" + key + "' needs a \"param\" name", false;
        int i = find(puppet, s["param"].string());
        if (i < 0) return error = "the puppet has no setting named '" + s["param"].string() + "'", false;
        const Param& p = puppet.params[i];
        int axis = 0;
        if (s.find("axis")) {
            const std::string& a = s["axis"].string();
            if (a == "y") axis = 1;
            else if (a != "x") return error = "axis must be \"x\" or \"y\", not '" + a + "'", false;
        }
        AxisRange range = axis_of(p, axis);
        float lo = s.find("min") ? static_cast<float>(s["min"].number(range.min)) : range.min;
        float hi = s.find("max") ? static_cast<float>(s["max"].number(range.max)) : range.max;
        if (s["invert"].boolean(false)) std::swap(lo, hi);
        float mid = s["rest"].is_number() ? static_cast<float>(s["rest"].number()) : neutral(p, axis, lo, hi);
        m.targets_.emplace_back(control, Target{i, axis, lo, hi, mid});
    }
    out = std::move(m);
    return true;
}

bool Mapper::drives(std::string_view pose_key) const {
    return std::any_of(targets_.begin(), targets_.end(), [&](const auto& t) { return pose_key == control_pose_key(t.first); });
}

void Mapper::resolve(const Controls& pose, std::span<Vec2> values) const {
    // A wide turn becomes an ordinary one, as far as it goes, where the character cannot turn so far.
    Controls folded = pose;
    bool turns = std::any_of(targets_.begin(), targets_.end(), [](const auto& t) { return t.first == Control::HeadTurn; });
    if (pose.head_turn != 0.0f && !turns) {
        folded.head_yaw = clampf(pose.head_yaw + pose.head_turn, -1.0f, 1.0f);
        folded.head_turn = 0.0f;
    }
    const auto& all = controls();
    for (const auto& [control, t] : targets_) {
        float v = target_value(t, value_of(control, folded), all[static_cast<size_t>(control)].bipolar);
        (t.axis == 0 ? values[t.param].x : values[t.param].y) = v;
    }
}

bool Overrides::set(std::string_view name, Vec2 value, float ease) {
    int i = puppet_.param_index(name);
    if (i < 0) return false;
    const Param& p = puppet_.params[i];
    // As Standard: each number kept within its axis's range (a one-axis setting's y has none to speak of).
    Vec2 target{clampf(value.x, p.min, p.max), clampf(value.y, fmin_(p.y.min, p.y.max), fmax_(p.y.min, p.y.max))};
    ease = fmax_(ease, 0.0f);
    for (Entry& e : entries_) {
        if (e.param == i) {
            e.target = target;
            e.leaving = false;
            e.ease = ease;
            return true;
        }
    }
    // Start from the target so that only the weight eases in.
    entries_.push_back({i, target, target, 0.0f, false, ease});
    return true;
}

void Overrides::clear(std::string_view name, float ease) {
    int i = puppet_.param_index(name);
    for (Entry& e : entries_) {
        if (e.param == i) {
            e.leaving = true;
            e.ease = fmax_(ease, 0.0f);
        }
    }
}

void Overrides::clear_all(float ease) {
    for (Entry& e : entries_) {
        e.leaving = true;
        e.ease = fmax_(ease, 0.0f);
    }
}

void Overrides::apply(float dt, std::span<Vec2> values) {
    if (entries_.empty()) return;
    for (Entry& e : entries_) {
        float step = e.ease <= 0.0f ? 1.0f : fmin_(dt / e.ease, 1.0f);
        e.weight = e.leaving ? fmax_(e.weight - step, 0.0f) : fmin_(e.weight + step, 1.0f);
        e.value = e.value + (e.target - e.value) * (e.ease <= 0.0f ? 1.0f : fmin_(dt / (e.ease * 0.5f), 1.0f));
    }
    std::erase_if(entries_, [](const Entry& e) { return e.leaving && e.weight <= 0.0f; });
    for (const Entry& e : entries_) {
        float w = e.weight * e.weight * (3.0f - 2.0f * e.weight);
        values[e.param] = values[e.param] + (e.value - values[e.param]) * w;
    }
}

}  // namespace lite
