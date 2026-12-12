#include "lite/core/stage_link.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "lite/json.hpp"

namespace lite::core {

const std::vector<std::string> kDefaultGestures = {"nod", "shake", "bow", "tilt"};

namespace {

std::vector<std::string> strings(const json::Value& list) {
    std::vector<std::string> out;
    for (const auto& v : list.items())
        if (v.is_string()) out.push_back(v.string());
    return out;
}

std::map<std::string, float> numbers(const json::Value& object) {
    std::map<std::string, float> out;
    for (const auto& [name, v] : object.members())
        if (v.is_number()) out[name] = static_cast<float>(v.number());
    return out;
}

// The shortest form of a float that reads back the same (as Python writes a float).
std::string shortest(float v) {
    char text[32];
    for (int digits = 1; digits <= 9; ++digits) {
        std::snprintf(text, sizeof text, "%.*g", digits, static_cast<double>(v));
        if (std::strtof(text, nullptr) == v) break;
    }
    std::string s = text;
    if (s.find_first_of(".e") == std::string::npos) s += ".0";
    return s;
}

}  // namespace

std::string json_number(double value, int places) {
    char text[48];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    std::string s = text;
    if (s.find('.') == std::string::npos) return s + ".0";
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s += '0';
    return s;
}

void StageLink::set_send(Send send) {
    std::lock_guard lock(mutex_);
    send_ = std::move(send);
}

void StageLink::event(std::string_view line) {
    json::Value e;
    if (!json::parse(line, e) || !e.is_object()) return;
    const std::string& kind = e["event"].string();
    std::lock_guard lock(mutex_);
    if (kind == "ready") {
        expression_ = "neutral";   // a new stage starts at rest
        params_ = strings(e["param_names"]);
        emotions_ = strings(e["emotions"]);
        if (e.find("gestures")) gestures_ = strings(e["gestures"]);
        strokes_ = numbers(e["strokes"]);   // when each gesture lands, so the planner starts it in time
        actions_ = strings(e["actions"]);
        controls_.clear();
        for (const auto& c : e["controls"].items())
            if (c["control"].is_string()) controls_.insert(c["control"].string());
        if (e["width"].number(0) >= 64 && e["height"].number(0) >= 64) {
            width_ = static_cast<int>(e["width"].number());
            height_ = static_cast<int>(e["height"].number());
        }
    } else if (kind == "library") {
        gestures_ = strings(e["gestures"]);
        actions_ = strings(e["actions"]);
        strokes_ = numbers(e["strokes"]);
        if (e.find("clips")) {
            // The library changed (a gesture defined or put back), or was asked for: then the whole of it.
            library_ = json::Value::make_object();
            library_.set("clips", e["clips"]);
            library_.set("controls", e["controls"].is_array() ? e["controls"] : json::Value::make_array());
            ++described_;
            described_cv_.notify_all();
        }
    }
}

bool StageLink::define(const std::string& name, const json::Value& entry) {
    json::Value with = entry.is_object() ? entry : json::Value::make_object();
    with.set("name", json::Value::make_string(name));
    return send("{\"define\":" + json::dump(with) + "}");
}

bool StageLink::undefine(const std::string& name) { return send("{\"undefine\":" + json::quote(name) + "}"); }

json::Value StageLink::describe(double timeout) {
    std::unique_lock lock(mutex_);
    const unsigned before = described_;
    if (!send_locked("{\"describe\":true}")) return {};
    if (!described_cv_.wait_for(lock, std::chrono::duration<double>(timeout), [&] { return described_ != before; })) return {};
    return library_;
}

std::set<std::string> StageLink::controls() const {
    std::lock_guard lock(mutex_);
    return controls_;
}

json::Value StageLink::library() const {
    std::lock_guard lock(mutex_);
    return library_;
}

std::pair<int, int> StageLink::screen() const {
    std::lock_guard lock(mutex_);
    return {width_, height_};
}

bool StageLink::send_locked(const std::string& line) { return send_ ? send_(line) : false; }

bool StageLink::send(const std::string& line) {
    std::lock_guard lock(mutex_);
    return send_locked(line);
}

void StageLink::state(std::string_view name) { send("{\"state\":" + json::quote(name) + "}"); }

void StageLink::mouth(double level) { send("{\"mouth\":" + json_number(level, 3) + "}"); }

void StageLink::perform(const Plan& plan) {
    std::string line = "{\"perform\":{\"syllables\":" + json::quote(plan.syllables) + ",\"events\":[";
    for (size_t i = 0; i < plan.events.size(); ++i) {
        const auto& [k, name, strength] = plan.events[i];
        if (i) line += ",";
        line += "[" + std::to_string(k) + "," + json::quote(name) + "," + shortest(strength) + "]";
    }
    send(line + "]}}");
}

void StageLink::syllable(int k) { send("{\"syllable\":" + std::to_string(k) + "}"); }

void StageLink::blink() { send("{\"blink\":true}"); }

void StageLink::express(std::string_view emotion, double intensity) {
    std::lock_guard lock(mutex_);
    if (emotion == expression_) return;
    expression_ = std::string(emotion);
    send_locked("{\"emotion\":" + json::quote(emotion) + ",\"intensity\":" + json_number(intensity, 2) + "}");
}

bool StageLink::gesture(std::string_view name, double intensity) {
    std::lock_guard lock(mutex_);
    if (std::find(gestures_.begin(), gestures_.end(), name) == gestures_.end()) return false;
    return send_locked("{\"gesture\":" + json::quote(name) + ",\"intensity\":" + json_number(intensity, 2) + "}");
}

void StageLink::random_gestures(bool on) { send(std::string("{\"random_gestures\":") + (on ? "true" : "false") + "}"); }

void StageLink::temperament(double energy, double expressiveness) {
    send("{\"temperament\":{\"energy\":" + json_number(energy, 2) + ",\"expressiveness\":" +
         json_number(expressiveness, 2) + "}}");
}

void StageLink::gestures_off(const std::set<std::string>& names) {
    std::lock_guard lock(mutex_);
    disabled_ = names;
    std::string line = "{\"gestures_off\":[";
    bool first = true;
    for (const auto& n : disabled_) {
        line += (first ? "" : ",") + json::quote(n);
        first = false;
    }
    send_locked(line + "]}");
}

void StageLink::clock(double hour) { send("{\"clock\":" + json_number(std::fmod(std::fmod(hour, 24.0) + 24.0, 24.0), 3) + "}"); }

void StageLink::poke() { send("{\"poke\":true}"); }

void StageLink::heard(double level) { send("{\"heard\":" + json_number(std::min(1.0, std::max(0.0, level)), 3) + "}"); }

std::vector<std::string> StageLink::gestures() const {
    std::lock_guard lock(mutex_);
    return gestures_;
}
std::set<std::string> StageLink::disabled() const {
    std::lock_guard lock(mutex_);
    return disabled_;
}
std::map<std::string, float> StageLink::strokes() const {
    std::lock_guard lock(mutex_);
    return strokes_;
}
std::vector<std::string> StageLink::emotions() const {
    std::lock_guard lock(mutex_);
    return emotions_;
}
std::vector<std::string> StageLink::actions() const {
    std::lock_guard lock(mutex_);
    return actions_;
}
std::vector<std::string> StageLink::params() const {
    std::lock_guard lock(mutex_);
    return params_;
}
std::string StageLink::expression() const {
    std::lock_guard lock(mutex_);
    return expression_;
}

bool StageLink::Lines::put(const std::string& line) {
    std::lock_guard lock(mutex_);
    if (lines_.size() >= 4096) return false;   // the drawing task has stopped taking them
    lines_.push_back(line);
    return true;
}

std::vector<std::string> StageLink::Lines::take() {
    std::lock_guard lock(mutex_);
    std::vector<std::string> out;
    out.swap(lines_);
    return out;
}

}  // namespace lite::core
