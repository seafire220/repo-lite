// Sound in and out (the main project's core/companion/audio.py, ported): the speaker, which plays sound in real time
// and reports its loudness at the moment it is heard (that moves the character's mouth); the short tone that says
// something failed; and the detector that finds where someone's speech starts and ends.
//
// The sound itself goes to a SoundOut: the board's speaker, or a computer's sound card. Without one (the tests, a
// computer with no sound) the speaker keeps the same timing and makes no sound.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "lite/core/channel.hpp"

namespace lite::core {

constexpr double kFrame = 0.02;           // seconds per loudness reading
constexpr double kLead = 0.12;            // how far ahead of the speaker sound is written
constexpr double kOutputLatency = 0.06;   // from writing sound to hearing it (measured per device later)

// 16-bit sound -> mouth openness 0..1 (about -50 dBFS silent, -15 dBFS wide open).
float loudness(std::span<const int16_t> frame);

// 24 kHz to 16 kHz, a piece at a time: two samples out for each three in, through a windowed-sinc filter (Blackman,
// 24 taps) that keeps what is under 7 kHz and takes away what would fold back from above 8 kHz. The board's speaker
// and microphone share one clock, the voices' 24 kHz; the listener hears at 16 kHz.
class Downsampler {
public:
    std::vector<int16_t> feed(std::span<const int16_t> in);

private:
    std::vector<float> in_;   // from input sample `base_` on
    long base_ = 0, next_ = 0;
};

class SoundOut {
public:
    virtual ~SoundOut() = default;
    virtual bool open(int rate) = 0;                            // false: no sound this time (the timing is kept)
    virtual void write(std::span<const int16_t> samples) = 0;   // never long: the speaker writes just ahead
    virtual void close(bool at_once) = 0;                       // at once: what is not yet heard is dropped
};

// What the speaker plays: sound (16-bit samples as bytes), or a marker, run at the moment the sound before it is
// heard (a sentence's feeling, its gestures, each syllable's mark).
struct SoundItem {
    std::string pcm;
    std::function<void()> marker;
};

class Speaker {
public:
    enum class Pull { Item, Wait, End };
    // The next thing to play, waited for until `until` (Wait when nothing came by then).
    using Source = std::function<Pull(SoundItem& item, Clock::time_point until)>;

    explicit Speaker(SoundOut* out = nullptr, double latency = kOutputLatency, bool realtime = true)
        : out_(out), latency_(latency), realtime_(realtime) {}

    // Plays what `next` gives until it ends, or stop(). Returns the seconds played. on_level gets each 20 ms's
    // loudness at the moment it is heard, and 0 at the end; on_audio (if any), each 20 ms as it is written. One
    // sound at a time: a second play waits for the first.
    double play(const Source& next, int rate, const std::function<void(float)>& on_level,
                const std::function<void(std::span<const int16_t>)>& on_audio = nullptr);
    // Plays a sound with no markers (a notice).
    double play(std::span<const int16_t> sound, int rate);
    // Stop at once (the character was interrupted). Safe from any thread.
    void stop();

    std::atomic<float> volume{1.0f};   // 0 to 1
    bool realtime() const { return realtime_; }

private:
    SoundOut* out_;
    double latency_;
    bool realtime_;
    std::atomic<bool> stopped_{false};
    std::mutex playing_;
    std::mutex wake_mutex_;
    std::condition_variable wake_;

    void wait_until(Clock::time_point t);
};

// A short tone, for notices when the voice service fails.
std::vector<int16_t> tone(int rate = 24000, double seconds = 0.25, double pitch = 660.0, double level = 0.25);

// Finds where speech starts and ends in 20 ms frames, by loudness against the room's noise. Simple and free of
// models, as Standard's.
class Detector {
public:
    explicit Detector(double end_silence = 0.8, double max_turn = 30.0);   // 20 ms frames at 16 kHz
    // Adds one frame. Returns the finished utterance's sound when one ends.
    std::optional<std::vector<int16_t>> feed(std::span<const int16_t> frame);
    // How loud a frame is against the room's noise: 0 (the noise) to 1 (loud speech).
    float loudness(std::span<const int16_t> frame) const;
    void reset();

    bool speaking = false;
    double noise = -60.0;
    std::vector<std::vector<int16_t>> frames;   // the utterance so far (from when it started being heard)

private:
    int end_frames_, max_frames_;
    int voiced_run_ = 0, silent_run_ = 0;
    std::vector<std::vector<int16_t>> preroll_;
};

// A frame's loudness in dB below full scale (-100 for an empty one).
double frame_db(std::span<const int16_t> frame);

}  // namespace lite::core
