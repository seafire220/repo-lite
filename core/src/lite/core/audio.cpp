#include "lite/core/audio.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>

namespace lite::core {

namespace {

Clock::duration seconds(double s) {
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s));
}

double power_of(std::span<const int16_t> frame) {
    int64_t sum = 0;
    for (int16_t s : frame) sum += int64_t(s) * s;
    return static_cast<double>(sum) / static_cast<double>(frame.size());
}

}  // namespace

float loudness(std::span<const int16_t> frame) {
    if (frame.empty()) return 0.0f;
    const double power = power_of(frame);
    if (power <= 0) return 0.0f;
    const double db = 10.0 * std::log10(power / (32768.0 * 32768.0));
    return static_cast<float>(std::clamp((db + 50.0) / 35.0, 0.0, 1.0));
}

double frame_db(std::span<const int16_t> frame) {
    if (frame.empty()) return -100.0;
    return 10.0 * std::log10(std::max(power_of(frame), 1e-9) / (32768.0 * 32768.0));
}

void Speaker::wait_until(Clock::time_point t) {
    std::unique_lock lock(wake_mutex_);
    wake_.wait_until(lock, t, [&] { return stopped_.load(); });
}

void Speaker::stop() {
    {
        std::lock_guard lock(wake_mutex_);
        stopped_ = true;
    }
    wake_.notify_all();
}

double Speaker::play(const Source& next, int rate, const std::function<void(float)>& on_level,
                     const std::function<void(std::span<const int16_t>)>& on_audio) {
    std::lock_guard one(playing_);
    stopped_ = false;
    const size_t frame_bytes = static_cast<size_t>(rate * kFrame) * 2;
    const bool sound = out_ != nullptr && out_->open(rate);
    std::optional<Clock::time_point> start;
    int64_t index = 0;
    std::string pending;   // sound not yet written (from `taken` on)
    size_t taken = 0;
    std::vector<int16_t> samples(frame_bytes / 2);
    // Levels and markers waiting for the moment they are heard, in order.
    std::multimap<Clock::time_point, std::function<void()>> timers;
    auto at = [&](int64_t i) { return *start + seconds(static_cast<double>(i) * kFrame); };
    auto fire_due = [&] {
        const auto now = Clock::now();
        while (!timers.empty() && timers.begin()->first <= now && !stopped_) {
            auto f = std::move(timers.begin()->second);
            timers.erase(timers.begin());
            f();
        }
    };
    auto until = [&](Clock::time_point cap) { return timers.empty() ? cap : std::min(cap, timers.begin()->first); };

    bool ended = false;
    while (!stopped_) {
        fire_due();
        if (pending.size() - taken >= frame_bytes) {
            const auto now = Clock::now();
            if (!start || at(index) < now - seconds(0.05)) start = now - seconds(static_cast<double>(index) * kFrame);
            const auto due = at(index);   // first frame, or the sound ran dry: the clock restarted above
            if (realtime_ && due - seconds(kLead) > now) {
                wait_until(until(due - seconds(kLead)));
                continue;
            }
            std::memcpy(samples.data(), pending.data() + taken, frame_bytes);
            taken += frame_bytes;
            if (taken * 2 > pending.size()) {
                pending.erase(0, taken);
                taken = 0;
            }
            const double v = volume.load();
            if (v < 0.999) {
                for (auto& s : samples) s = static_cast<int16_t>(static_cast<double>(s) * std::max(0.0, v));
            }
            if (sound) out_->write(samples);
            if (on_audio) on_audio(samples);
            const float level = loudness(samples);
            if (realtime_) timers.emplace(due + seconds(latency_), [&on_level, level] { on_level(level); });
            else on_level(level);
            ++index;
            continue;
        }
        if (ended) break;
        SoundItem item;
        const Pull got = next(item, until(Clock::now() + std::chrono::milliseconds(100)));
        if (got == Pull::End) {
            ended = true;
        } else if (got == Pull::Item) {
            if (!item.marker) {
                pending += item.pcm;
            } else if (!realtime_) {
                item.marker();
            } else {
                const auto now = Clock::now();
                const auto heard = (start ? at(index) : now) +
                                   seconds(static_cast<double>(pending.size() - taken) / 2 / rate);
                timers.emplace(std::max(now, heard) + seconds(latency_), std::move(item.marker));
            }
        }
    }
    if (start && realtime_) {
        // Until the last of it is heard, and anything marked after it.
        const auto end = at(index) + seconds(latency_);
        while (!stopped_ && Clock::now() < end) {
            wait_until(until(end));
            fire_due();
        }
        while (!stopped_ && !timers.empty()) {
            wait_until(timers.begin()->first);
            fire_due();
        }
    }
    timers.clear();
    if (sound) out_->close(stopped_);
    on_level(0.0f);
    return static_cast<double>(index) * kFrame;
}

double Speaker::play(std::span<const int16_t> sound, int rate) {
    bool given = false;
    return play(
        [&](SoundItem& item, Clock::time_point) {
            if (given) return Pull::End;
            given = true;
            item.pcm.assign(reinterpret_cast<const char*>(sound.data()), sound.size() * 2);
            return Pull::Item;
        },
        rate, [](float) {});
}

std::vector<int16_t> tone(int rate, double seconds_, double pitch, double level) {
    const int n = static_cast<int>(rate * seconds_), fade = static_cast<int>(rate * 0.02);
    std::vector<int16_t> out(static_cast<size_t>(std::max(0, n)));
    for (int i = 0; i < n; ++i) {
        const double env = std::min({1.0, static_cast<double>(i) / fade, static_cast<double>(n - i) / fade});
        out[static_cast<size_t>(i)] =
            static_cast<int16_t>(32767 * level * env * std::sin(2 * std::numbers::pi * pitch * i / rate));
    }
    return out;
}

Detector::Detector(double end_silence, double max_turn)
    : end_frames_(std::max(5, static_cast<int>(end_silence / kFrame))), max_frames_(static_cast<int>(max_turn / kFrame)) {
    reset();
}

float Detector::loudness(std::span<const int16_t> frame) const {
    return static_cast<float>(std::clamp((frame_db(frame) - (noise + 6.0)) / 30.0, 0.0, 1.0));
}

void Detector::reset() {
    speaking = false;
    voiced_run_ = silent_run_ = 0;
    frames.clear();
    preroll_.clear();
}

std::optional<std::vector<int16_t>> Detector::feed(std::span<const int16_t> frame) {
    const double db = frame_db(frame);
    const bool voiced = db > std::max(noise + 12.0, -48.0);
    if (!voiced) noise = db < noise ? db : noise + 0.02 * (db - noise);   // down quickly, up slowly
    if (!speaking) {
        preroll_.emplace_back(frame.begin(), frame.end());
        if (preroll_.size() > 15) preroll_.erase(preroll_.begin());
        voiced_run_ = voiced ? voiced_run_ + 1 : 0;
        if (voiced_run_ >= 3) {
            speaking = true;
            frames = preroll_;
            silent_run_ = 0;
        }
        return std::nullopt;
    }
    frames.emplace_back(frame.begin(), frame.end());
    silent_run_ = voiced ? 0 : silent_run_ + 1;
    if (silent_run_ >= end_frames_ || static_cast<int>(frames.size()) >= max_frames_) {
        // The utterance, with a little of the silence after it.
        const size_t keep = std::min(frames.size(), frames.size() - static_cast<size_t>(silent_run_) + 5);
        std::vector<int16_t> pcm;
        for (size_t i = 0; i < keep; ++i) pcm.insert(pcm.end(), frames[i].begin(), frames[i].end());
        reset();
        return pcm;
    }
    return std::nullopt;
}

// ----- 24 kHz to 16 kHz

namespace {

constexpr int kDownHalf = 12;   // taps each side of the point

// The two phases' taps (the point on an input sample, and halfway to the next), each summing to 1: a low-pass at
// 7.5 kHz of the 24 kHz input (a third of its rate, less a little), windowed.
const std::array<std::array<float, 2 * kDownHalf>, 2>& down_taps() {
    static const auto t = [] {
        std::array<std::array<float, 2 * kDownHalf>, 2> out{};
        const double cutoff = 7500.0 / 24000.0;   // cycles a sample
        for (int r = 0; r < 2; ++r) {
            const double f = r * 0.5;
            std::array<double, 2 * kDownHalf> h{};
            double sum = 0;
            for (int k = -kDownHalf + 1; k <= kDownHalf; ++k) {
                const double d = k - f;
                const double x = 2 * cutoff * d;
                const double s = x == 0 ? 1.0 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
                const double w = std::abs(d) >= kDownHalf ? 0.0
                               : 0.42 + 0.5 * std::cos(std::numbers::pi * d / kDownHalf) + 0.08 * std::cos(2 * std::numbers::pi * d / kDownHalf);
                h[static_cast<size_t>(k + kDownHalf - 1)] = s * w;
                sum += s * w;
            }
            for (size_t k = 0; k < h.size(); ++k) out[static_cast<size_t>(r)][k] = static_cast<float>(h[k] / sum);
        }
        return out;
    }();
    return t;
}

}  // namespace

std::vector<int16_t> Downsampler::feed(std::span<const int16_t> in) {
    for (int16_t s : in) in_.push_back(static_cast<float>(s));
    std::vector<int16_t> out;
    const long total = base_ + static_cast<long>(in_.size());
    const auto& t = down_taps();
    for (;;) {
        // Output sample n sits at input position 3n/2: sample i, and half a sample on when n is odd.
        const long three = 3 * next_, i = three / 2;
        const int r = static_cast<int>(three % 2);
        if (i + kDownHalf >= total) break;   // the look-ahead not here yet
        float acc = 0;
        const auto& h = t[static_cast<size_t>(r)];
        for (int k = -kDownHalf + 1; k <= kDownHalf; ++k) {
            const long j = i + k;
            if (j < base_) continue;   // before the start: silence
            acc += in_[static_cast<size_t>(j - base_)] * h[static_cast<size_t>(k + kDownHalf - 1)];
        }
        out.push_back(static_cast<int16_t>(std::clamp(std::lround(acc), -32768L, 32767L)));
        ++next_;
    }
    const long keep_from = (3 * next_) / 2 - kDownHalf + 1;
    if (keep_from > base_) {
        const long drop = std::min<long>(keep_from - base_, static_cast<long>(in_.size()));
        in_.erase(in_.begin(), in_.begin() + drop);
        base_ += drop;
    }
    return out;
}

}  // namespace lite::core
