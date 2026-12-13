// The board's free voice (L-014): SVOX Pico's British English voice (third_party/svox_pico, Apache-2.0), on the device
// itself, with no key and no network: the voice Lite speaks with until the owner chooses a voice service, as
// Standard's own free voice ("local") does on Standard. Its language files are on the microSD card (card/voice/).
//
// Pico makes 16-bit sound at 16 kHz; every voice gives the conversation 24 kHz (voice.hpp), so its sound is
// resampled as it comes (a windowed-sinc filter, three samples out for each two in), and the mouth, the syllables'
// timing and the speaker treat it as any other voice's.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/voice.hpp"

struct pico_system;
struct pico_resource;
struct pico_engine;

namespace lite::core {

// Pico's engine with its British English voice, loaded once; one sentence at a time.
class PicoEngine {
public:
    static constexpr int rate = 16000;                     // Pico's own
    static constexpr size_t kMemory = 2500000;             // its working memory, as Android gave it
    static constexpr const char* kTextFile = "en-GB_ta.bin";
    static constexpr const char* kVoiceFile = "en-GB_kh0_sg.bin";

    PicoEngine() = default;
    ~PicoEngine();
    PicoEngine(const PicoEngine&) = delete;
    PicoEngine& operator=(const PicoEngine&) = delete;

    // Loads the voice from `folder` (the card's voice/); false, with why.
    bool open(const std::string& folder, std::string& why);
    bool is_open();
    // A sentence's sound at 16 kHz, a piece at a time as it is made, at `speed` (1 is Pico's own pace, 0.2 to 5).
    // Stops early when `stop` is set. False, with why, if Pico failed.
    bool say(std::string_view text, double speed, const std::function<void(std::span<const int16_t>)>& on_sound,
             const std::atomic<bool>& stop, std::string& why);

private:
    void close();
    std::mutex mutex_;
    std::vector<unsigned char> memory_;
    pico_system* system_ = nullptr;
    pico_resource* text_ = nullptr;
    pico_resource* voice_ = nullptr;
    pico_engine* engine_ = nullptr;
};

// 16 kHz to 24 kHz, a piece at a time: three samples out for each two in, through a windowed-sinc filter (16 taps,
// Blackman window), so nothing above Pico's 8 kHz is added.
class Upsampler {
public:
    std::vector<int16_t> feed(std::span<const int16_t> in);
    std::vector<int16_t> flush();   // the last samples (the filter's look-ahead filled with silence)

private:
    std::vector<float> in_;   // what is not yet used, from `base_` on
    long base_ = 0;           // the input sample number of in_[0]
    long next_ = 0;           // the next output sample's number
    bool flushed_ = false;
    std::vector<int16_t> make(bool to_end);
};

// The board's voice as the conversation speaks with it (on the device: no request, no key).
std::unique_ptr<Voice> make_pico_voice(PicoEngine& engine, double speed = 1.0);

// What Pico is given for a sentence: its own markup characters ("<" and ">") taken out, and the speed asked for.
std::string pico_text(std::string_view text, double speed);

}  // namespace lite::core
