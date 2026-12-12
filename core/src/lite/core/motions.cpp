#include "lite/core/motions.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "lite/core/day.hpp"
#include "lite/core/files.hpp"
#include "lite/core/speech_text.hpp"

namespace lite::core::motions {

using json::Value;

const std::array<const char*, 21> kControls = {
    "head_yaw", "head_pitch", "head_roll", "body_yaw", "body_pitch", "body_roll", "gaze_x", "gaze_y", "brows",
    "brow_form", "smile", "eye_smile", "cheek", "arm_left", "arm_right", "arm_left_b", "arm_right_b", "shoulders",
    "mouth_open", "blink", "head_turn"};
const std::array<const char*, 9> kChannels = {"head", "torso", "eyes", "brows", "expression",
                                              "arm_left", "arm_right", "mouth", "eyelids"};

namespace {

constexpr std::array<std::string_view, 3> kKinds = {"gesture", "idle", "reaction"};

template <size_t N>
bool among(const std::array<const char*, N>& list, std::string_view s) {
    return std::any_of(list.begin(), list.end(), [&](const char* x) { return s == x; });
}

// A JSON number that Python takes as int or float: not true or false.
bool plain_number(const Value& v) { return v.is_number(); }

// Python's round(x, 3): the nearest number of thousandths, decided on the number's exact value (as printf does).
double round3(double x) {
    char text[64];
    std::snprintf(text, sizeof text, "%.3f", x);
    return std::strtod(text, nullptr);
}

const Value* get(const Value& entry, std::string_view key) { return entry.find(key); }

bool tracks(const Value* given, const std::string& where, Value& out, std::string& why) {
    if (!given || !given->is_object() || given->size() == 0) return why = where + ": it needs at least one track", false;
    out = Value::make_object();
    for (const auto& [control, keys] : given->members()) {
        if (!among(kControls, control)) return why = where + ": there is no control called " + control, false;
        if (!keys.is_array() || keys.size() < 2 || keys.size() > kMaxKeys)
            return why = where + ": " + control + " needs two or more keys", false;
        std::vector<std::pair<double, double>> points;
        for (const Value& key : keys.items()) {
            if (!key.is_array() || key.size() != 2 || !plain_number(key[0]) || !plain_number(key[1]))
                return why = where + ": each key of " + control + " is [seconds, value]", false;
            points.emplace_back(round3(key[0].number()), round3(key[1].number()));
        }
        bool forward = points.front().first >= 0 && points.back().first <= kMaxSeconds;
        for (size_t i = 1; i < points.size(); ++i) forward = forward && points[i].first > points[i - 1].first;
        if (!forward) return why = where + ": the keys of " + control + " must go forward in time, within 30 seconds", false;
        if (points.front().second != 0 || points.back().second != 0)
            return why = where + ": " + control + " must start and end at 0", false;
        if (std::any_of(points.begin(), points.end(), [](const auto& p) { return std::abs(p.second) > 1.5; }))
            return why = where + ": the values of " + control + " are between -1.5 and 1.5", false;
        Value list = Value::make_array();
        for (const auto& [t, v] : points) list.push(Value::make_array({Value::make_number(t), Value::make_number(v)}));
        out.set(control, std::move(list));
    }
    return true;
}

}  // namespace

bool good_name(std::string_view name) {
    return !name.empty() && name.size() <= 40 &&
           std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || c == '_'; });
}

bool clean(std::string_view name, const Value& entry, Value& out, std::string& why) {
    return clean(Value::make_string(std::string(name)), entry, out, why);
}

bool clean(const Value& name_value, const Value& entry, Value& out, std::string& why) {
    if (!name_value.is_string() || !good_name(name_value.string()))
        return why = "a name is lower-case letters and _, such as little_dance", false;
    const std::string name = name_value.string();
    if (!entry.is_object()) return why = "send the gesture as the library writes it", false;
    const Value* kind = get(entry, "kind");
    const std::string kind_name = !kind ? "gesture" : kind->is_string() ? kind->string() : "";
    if (std::find(kKinds.begin(), kKinds.end(), kind_name) == kKinds.end() || (kind && !kind->is_string()))
        return why = "its kind is gesture, idle or reaction", false;
    const Value* needs = get(entry, "needs");
    Value needs_out = Value::make_array();
    if (needs) {
        bool good = needs->is_array();
        for (size_t i = 0; good && i < needs->size(); ++i) {
            const Value& n = (*needs)[i];
            good = n.is_string() && !n.string().empty();
            for (size_t at = 0; good && at <= n.string().size();) {
                size_t bar = n.string().find('|', at);
                if (bar == std::string::npos) bar = n.string().size();
                good = among(kControls, std::string_view(n.string()).substr(at, bar - at));
                at = bar + 1;
            }
        }
        if (!good) return why = "what it needs is a list of controls, such as head_pitch or arm_left|arm_right", false;
        needs_out = *needs;
    }
    Value kept_tracks;
    if (!tracks(get(entry, "tracks"), name, kept_tracks, why)) return false;
    out = Value::make_object();
    out.set("kind", Value::make_string(kind_name));
    out.set("needs", std::move(needs_out));
    out.set("tracks", std::move(kept_tracks));
    if (day::truthy(get(entry, "takes"), false)) {
        const Value& takes = entry["takes"];
        if (!takes.is_array() || takes.size() > 8) return why = name + ": takes are a list of up to 8 {\"tracks\": ...}", false;
        Value list = Value::make_array();
        for (const Value& t : takes.items()) {
            Value one;
            if (!tracks(t.is_object() ? t.find("tracks") : nullptr, name, one, why)) return false;
            Value take = Value::make_object();
            take.set("tracks", std::move(one));
            list.push(std::move(take));
        }
        out.set("takes", std::move(list));
    }
    for (const char* flag : {"big", "mirror", "exact"})
        if (day::truthy(get(entry, flag), false)) out.set(flag, Value::make_bool(true));
    if (day::truthy(get(entry, "instead"), false)) {
        const Value& other = entry["instead"];
        if (!other.is_string() || !good_name(other.string())) return why = "what plays instead is the name of another gesture", false;
        out.set("instead", other);
    }
    if (day::truthy(get(entry, "holds"), false)) {
        const Value& holds = entry["holds"];
        bool good = holds.is_array();
        for (size_t i = 0; good && i < holds.size(); ++i) good = holds[i].is_string() && among(kChannels, holds[i].string());
        if (!good) {
            std::string all;
            for (const char* c : kChannels) all += (all.empty() ? "" : ", ") + std::string(c);
            return why = "what it holds is a list of: " + all, false;
        }
        out.set("holds", holds);
    }
    if (const Value* stroke = get(entry, "stroke"); stroke && !stroke->is_null()) {
        // Python counts true and false as the numbers 1 and 0 here.
        const bool number = stroke->is_number() || stroke->is_bool();
        const double at = stroke->is_bool() ? (stroke->boolean() ? 1.0 : 0.0) : number ? stroke->number() : 0.0;
        if (!number || at < 0 || at > kMaxSeconds) return why = "when it lands is a number of seconds", false;
        out.set("stroke", Value::make_number(at));
    }
    if (day::truthy(get(entry, "words"), false)) {
        const Value& words = entry["words"];
        if (!words.is_string() || to_u32(words.string()).size() > 80 || words.string().find_first_of("[]") != std::string::npos)
            return why = "what it means is a few plain words, such as \"do a little dance\"", false;
        out.set("words", Value::make_string(py_words(words.string())));
    }
    return true;
}

CustomMotions::CustomMotions(std::string path) : path_(std::move(path)) {}

Value CustomMotions::all() const {
    Value out = Value::make_object();
    std::string text;
    Value data;
    if (!files::read(path_, text) || !json::parse(text, data) || !data.is_object()) return out;
    for (const auto& [name, entry] : data.members())
        if (entry.is_object() && good_name(name)) out.set(name, entry);
    return out;
}

bool CustomMotions::write(const Value& all) {
    const size_t slash = path_.rfind('/');
    if (slash != std::string::npos) files::make_dirs(path_.substr(0, slash));
    return files::write(path_, json::dump(all));
}

bool CustomMotions::set(const std::string& name, const Value& entry, Value& kept, std::string& why) {
    if (!clean(name, entry, kept, why)) return false;
    Value data = all();
    data.set(name, kept);
    if (!write(data)) return why = "the gesture could not be kept on the card", false;
    return true;
}

bool CustomMotions::remove(const std::string& name) {
    Value data = all();
    if (!data.erase(name)) return false;
    write(data);
    return true;
}

std::map<std::string, std::string> CustomMotions::words() const {
    std::map<std::string, std::string> out;
    const Value kept = all();   // kept: the loop reads inside it
    for (const auto& [name, entry] : kept.members()) {
        const Value* kind = entry.find("kind");
        if (kind && !(kind->is_string() && kind->string() == "gesture")) continue;
        const Value* words = entry.find("words");
        std::string said = words && day::truthy(words, false) && words->is_string() ? words->string() : name;
        if (!(words && day::truthy(words, false) && words->is_string())) std::replace(said.begin(), said.end(), '_', ' ');
        out[name] = said;
    }
    return out;
}

}  // namespace lite::core::motions
