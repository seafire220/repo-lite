#include "lite/core/live_motion.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace lite::core::live {

using json::Value;

namespace {

double clamp_control(const std::string& name, double value) {
    return mocap::one_sided(name) ? std::max(0.0, std::min(1.0, value)) : std::max(-1.2, std::min(1.2, value));
}

// Python's round(x, digits): decided on the number's exact value, as printf does.
double rounded(double x, int digits) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", digits, x);
    return std::strtod(text, nullptr);
}

// Python's statistics.median.
double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2;
}

}  // namespace

Controls mirrored(const Controls& controls) {
    Controls out;
    for (const auto& [name, value] : controls) out[mocap::mirror_name(name)] = mocap::mirror_sign(name) ? -value : value;
    return out;
}

Controls flipped(const Controls& controls) {
    Controls out;
    for (const auto& [name, value] : controls) out[name] = name == "head_pitch" || name == "gaze_y" ? -value : value;
    return out;
}

std::vector<Controls> resample(const std::vector<std::pair<double, Controls>>& frames, double fps) {
    std::vector<Controls> out;
    if (frames.empty()) return out;
    const double start = frames.front().first, end = frames.back().first;
    const auto count = static_cast<long>((end - start) * fps) + 1;   // Python's int(): towards zero
    size_t j = 0;
    for (long i = 0; i < count; ++i) {
        const double t = start + static_cast<double>(i) / fps;
        while (j + 1 < frames.size() && std::abs(frames[j + 1].first - t) <= std::abs(frames[j].first - t)) ++j;
        out.push_back(frames[j].second);
    }
    return out;
}

LiveMotion::LiveMotion(std::function<void(const std::string&)> send, std::function<double()> clock,
                       std::function<bool()> speaking, std::function<void()> changed)
    : send_(std::move(send)), clock_(std::move(clock)), speaking_(std::move(speaking)), changed_(std::move(changed)) {
    fresh();
}

void LiveMotion::fresh() {
    rest_.reset();
    calibrating_.clear();
    filters_.clear();
    last_sent_ = 0;
    times_.clear();
    face_ = false;
    recording_.reset();
    recorded_.reset();
    record_error_.clear();
}

void LiveMotion::begin(const std::string& kind, const std::string& label, std::optional<bool> mirror, bool flip) {
    {
        std::lock_guard lock(mutex_);
        if (source_) send_("{\"live\": null}");
        source_ = Source{kind, label, clock_()};
        if (mirror) mirror_ = *mirror;
        flip_ = flip;
        fresh();
    }
    if (changed_) changed_();
}

void LiveMotion::end(const std::string& kind) {
    {
        std::lock_guard lock(mutex_);
        if (!source_ || (!kind.empty() && source_->kind != kind)) return;
        source_.reset();
        recording_.reset();
        send_("{\"live\": null}");
    }
    if (changed_) changed_();
}

void LiveMotion::recentre() {
    {
        std::lock_guard lock(mutex_);
        rest_.reset();
        calibrating_.clear();
    }
    if (changed_) changed_();
}

void LiveMotion::set_mirror(bool on) {
    std::lock_guard lock(mutex_);
    mirror_ = on;
}

void LiveMotion::set_flip(bool on) {
    std::lock_guard lock(mutex_);
    flip_ = on;
}

bool LiveMotion::on() {
    std::lock_guard lock(mutex_);
    return source_.has_value();
}

bool LiveMotion::frame(const Controls& controls, const std::string& kind) {
    bool changed = false;
    {
        std::lock_guard lock(mutex_);
        if (!source_ || source_->kind != kind) return false;
        const double now = clock_();
        times_.push_back(now);
        while (!times_.empty() && times_.front() < now - 1.0) times_.pop_front();
        const bool found = !controls.empty();
        if (found != face_) {
            face_ = found;
            changed = true;
        }
        if (found) {
            bool ready = true;
            if (!rest_) {
                calibrating_.emplace_back(now, controls);
                if (now - calibrating_.front().first < kCalibrate) {
                    ready = false;
                } else {
                    std::set<std::string> names;
                    for (const auto& [t, c] : calibrating_)
                        for (const auto& [n, v] : c) names.insert(n);
                    Controls rest;
                    for (const auto& n : names) {
                        std::vector<double> seen;
                        for (const auto& [t, c] : calibrating_)
                            if (const auto it = c.find(n); it != c.end()) seen.push_back(it->second);
                        rest[n] = median(std::move(seen));
                    }
                    rest_ = std::move(rest);
                    calibrating_.clear();
                    changed = true;
                }
            }
            if (ready) {
                Controls values;
                for (const auto& [name, value] : controls) {
                    const auto it = rest_->find(name);
                    const double rest = mocap::one_sided(name) || it == rest_->end() ? 0.0 : it->second;
                    values[name] = value - rest;
                }
                if (mirror_) values = mirrored(values);
                if (flip_) values = flipped(values);
                if (recording_) {
                    recording_->emplace_back(now, values);
                    if (now - recording_->front().first >= mocap::kMaxSeconds) {
                        // The longest a gesture can be: kept for whoever asks for it.
                        mocap::Tracks tracks;
                        std::string why;
                        bool also = false;
                        if (stop_locked(tracks, why, also)) recorded_ = std::move(tracks);
                        else record_error_ = why;
                        changed = true;
                    }
                }
                Controls shown;
                for (const auto& [name, value] : values) {
                    Smooth& smooth = filters_[name];
                    const double dt = smooth.last ? now - *smooth.last : 1.0 / kRate;
                    smooth.last = now;
                    shown[name] = clamp_control(name, smooth.filter(value, std::max(dt, 1e-3)));
                }
                if (speaking_ && speaking_()) shown.erase("mouth_open");
                if (now - last_sent_ >= 1.0 / kRate) {
                    last_sent_ = now;
                    Value live = Value::make_object();
                    for (const auto& [name, value] : shown) live.set(name, Value::make_number(rounded(value, 3)));
                    Value line = Value::make_object();
                    line.set("live", std::move(live));
                    send_(json::dump(line));
                }
            }
        }
    }
    if (changed && changed_) changed_();
    return true;
}

bool LiveMotion::start_recording(std::string& why) {
    {
        std::lock_guard lock(mutex_);
        if (!source_) return why = "start copying first", false;
        if (!rest_) return why = "hold still a moment first, facing the camera", false;
        recording_.emplace();
        recorded_.reset();
        record_error_.clear();
    }
    if (changed_) changed_();
    return true;
}

bool LiveMotion::stop_locked(mocap::Tracks& out, std::string& why, bool& changed) {
    std::optional<std::vector<std::pair<double, Controls>>> frames = std::move(recording_);
    recording_.reset();
    if (!frames) {
        std::optional<mocap::Tracks> tracks = std::move(recorded_);
        recorded_.reset();
        const std::string error = std::move(record_error_);
        record_error_.clear();
        if (tracks && !tracks->empty()) return out = std::move(*tracks), true;
        return why = error.empty() ? "nothing is being recorded" : error, false;
    }
    changed = true;
    if (frames->size() < 2 || frames->back().first - frames->front().first < 1.0)
        return why = "the gesture is too short: record at least a second", false;
    mocap::Tracks tracks;
    if (!mocap::clip_from_frames(resample(*frames, kRecordFps), kRecordFps, tracks, why)) return false;
    out = mocap::fit_keys(tracks);
    return true;
}

bool LiveMotion::stop_recording(mocap::Tracks& out, std::string& why) {
    bool changed = false, ok = false;
    {
        std::lock_guard lock(mutex_);
        ok = stop_locked(out, why, changed);
    }
    if (changed && changed_) changed_();
    return ok;
}

Value LiveMotion::status() {
    std::lock_guard lock(mutex_);
    const double now = clock_();
    Value v = Value::make_object();
    if (!source_) {
        v.set("on", Value::make_bool(false));
        v.set("mirror", Value::make_bool(mirror_));
        v.set("flip", Value::make_bool(flip_));
        return v;
    }
    const bool quiet = times_.empty() || now - times_.back() > kLost;
    Value recording;
    if (recording_) recording = Value::make_number(recording_->empty() ? 0.0 : rounded(now - recording_->front().first, 1));
    v.set("on", Value::make_bool(true));
    v.set("kind", Value::make_string(source_->kind));
    v.set("label", Value::make_string(source_->label));
    v.set("mirror", Value::make_bool(mirror_));
    v.set("flip", Value::make_bool(flip_));
    v.set("fps", Value::make_number(quiet ? 0 : static_cast<double>(times_.size())));
    v.set("face", Value::make_bool(face_ && !quiet));
    v.set("calibrating", Value::make_bool(!rest_));
    v.set("recording", std::move(recording));
    v.set("recorded", Value::make_bool(recorded_.has_value() || !record_error_.empty()));
    return v;
}

}  // namespace lite::core::live
