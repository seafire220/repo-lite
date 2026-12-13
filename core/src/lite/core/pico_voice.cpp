#include "lite/core/pico_voice.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>

#include "picoapi.h"

namespace lite::core {

namespace {

constexpr const char* kVoiceName = "Lite British English";
constexpr int kHalf = 8;   // the filter's reach, in input samples, each side

std::string pico_message(pico_System system, pico_Status status) {
    pico_Retstring text = "";
    if (system) pico_getSystemStatusMessage(system, status, text);
    return text[0] ? std::string(text) : "error " + std::to_string(status);
}

std::string engine_message(pico_Engine engine, pico_Status status) {
    pico_Retstring text = "";
    if (engine) pico_getEngineStatusMessage(engine, status, text);
    return text[0] ? std::string(text) : "error " + std::to_string(status);
}

// The three phases' taps (the point 0, 1/3 and 2/3 of the way to the next input sample), each summing to 1.
const std::array<std::array<float, 2 * kHalf>, 3>& taps() {
    static const auto t = [] {
        std::array<std::array<float, 2 * kHalf>, 3> out{};
        for (int r = 0; r < 3; ++r) {
            const double f = r / 3.0;
            double sum = 0;
            std::array<double, 2 * kHalf> h{};
            for (int k = -kHalf + 1; k <= kHalf; ++k) {
                const double d = k - f;   // from the point to input sample i + k
                const double s = d == 0 ? 1.0 : std::sin(std::numbers::pi * d) / (std::numbers::pi * d);
                const double w = std::abs(d) >= kHalf ? 0.0
                               : 0.42 + 0.5 * std::cos(std::numbers::pi * d / kHalf) + 0.08 * std::cos(2 * std::numbers::pi * d / kHalf);
                h[static_cast<size_t>(k + kHalf - 1)] = s * w;
                sum += s * w;
            }
            for (size_t k = 0; k < h.size(); ++k) out[static_cast<size_t>(r)][k] = static_cast<float>(h[k] / sum);
        }
        return out;
    }();
    return t;
}

// The voice the conversation speaks with: Pico on the device, through stream_voice's on-device path.
class PicoVoice final : public Voice {
public:
    PicoVoice(PicoEngine& engine, double speed) : engine_(engine), speed_(speed) {}
    bool request(std::string_view, Request&, Outcome& why) const override {
        why = {false, "the board's own voice speaks on the device", false};
        return false;
    }
    void begin() override {}
    bool feed(std::string_view, const Sink&) override { return false; }
    Outcome finish(const Sink&) override { return {}; }
    std::string service() const override { return "The board's own voice"; }
    bool on_device() const override { return true; }
    Outcome speak_here(std::string_view text, const Sink& on_sound, const std::atomic<bool>& stop) override {
        Upsampler up;
        std::string why;
        const bool ok = engine_.say(text, speed_, [&](std::span<const int16_t> pcm) {
            const auto out = up.feed(pcm);
            if (!out.empty()) on_sound(out);
        }, stop, why);
        if (stop.load()) return {false, "stopped", false};
        if (!ok) return {false, "the board's own voice could not speak (" + why + ")", false};
        const auto rest = up.flush();
        if (!rest.empty()) on_sound(rest);
        return {};
    }

private:
    PicoEngine& engine_;
    double speed_;
};

}  // namespace

std::string pico_text(std::string_view text, double speed) {
    // Pico reads "<...>" as its own commands: none may come from the conversation's words.
    std::string plain;
    plain.reserve(text.size());
    for (char c : text) plain += c == '<' || c == '>' || (static_cast<unsigned char>(c) < 0x20 && c != '\n') ? ' ' : c;
    const int level = std::clamp(static_cast<int>(std::lround(speed * 100)), 20, 500);
    if (level == 100) return plain;
    return "<speed level=\"" + std::to_string(level) + "\">" + plain + "</speed>";
}

// ----- the engine

PicoEngine::~PicoEngine() {
    std::lock_guard lock(mutex_);
    close();
}

void PicoEngine::close() {
    if (engine_) {
        pico_Engine e = engine_;
        pico_disposeEngine(system_, &e);
        pico_releaseVoiceDefinition(system_, reinterpret_cast<const pico_Char*>(kVoiceName));
    }
    if (voice_) {
        pico_Resource r = voice_;
        pico_unloadResource(system_, &r);
    }
    if (text_) {
        pico_Resource r = text_;
        pico_unloadResource(system_, &r);
    }
    if (system_) {
        pico_System s = system_;
        pico_terminate(&s);
    }
    engine_ = nullptr;
    voice_ = text_ = nullptr;
    system_ = nullptr;
    memory_.clear();
    memory_.shrink_to_fit();
}

bool PicoEngine::is_open() {
    std::lock_guard lock(mutex_);
    return engine_ != nullptr;
}

bool PicoEngine::open(const std::string& folder, std::string& why) {
    std::lock_guard lock(mutex_);
    if (engine_) return true;
    memory_.assign(kMemory, 0);
    pico_System system = nullptr;
    pico_Status s = pico_initialize(memory_.data(), static_cast<pico_Uint32>(memory_.size()), &system);
    if (s != PICO_OK) {
        why = "Pico could not start: " + pico_message(nullptr, s);
        close();
        return false;
    }
    system_ = system;
    const auto load = [&](const char* name, pico_resource*& out) {
        const std::string path = folder + "/" + name;
        if (FILE* f = std::fopen(path.c_str(), "rb")) std::fclose(f);
        else return why = std::string(name) + " is not in the card's voice folder", false;
        pico_Resource r = nullptr;
        const pico_Status st = pico_loadResource(system_, reinterpret_cast<const pico_Char*>(path.c_str()), &r);
        if (st != PICO_OK) return why = std::string(name) + " could not be read (" + pico_message(system_, st) + ")", false;
        out = r;
        return true;
    };
    if (!load(kTextFile, text_) || !load(kVoiceFile, voice_)) {
        close();
        return false;
    }
    pico_Retstring text_name = "", voice_name = "";
    pico_getResourceName(system_, text_, text_name);
    pico_getResourceName(system_, voice_, voice_name);
    const auto* name = reinterpret_cast<const pico_Char*>(kVoiceName);
    pico_Engine engine = nullptr;
    if ((s = pico_createVoiceDefinition(system_, name)) != PICO_OK ||
        (s = pico_addResourceToVoiceDefinition(system_, name, reinterpret_cast<const pico_Char*>(text_name))) != PICO_OK ||
        (s = pico_addResourceToVoiceDefinition(system_, name, reinterpret_cast<const pico_Char*>(voice_name))) != PICO_OK ||
        (s = pico_newEngine(system_, name, &engine)) != PICO_OK) {
        why = "Pico could not make its voice: " + pico_message(system_, s);
        close();
        return false;
    }
    engine_ = engine;
    return true;
}

bool PicoEngine::say(std::string_view text, double speed, const std::function<void(std::span<const int16_t>)>& on_sound,
                     const std::atomic<bool>& stop, std::string& why) {
    std::lock_guard lock(mutex_);
    if (!engine_) return why = "the voice is not loaded", false;
    std::string input = pico_text(text, speed);
    input.push_back('\0');   // the end: Pico says everything before it
    std::vector<int16_t> gathered;
    const auto give = [&] {
        if (!gathered.empty()) on_sound(gathered);
        gathered.clear();
    };
    std::array<int16_t, 256> out{};
    size_t at = 0;
    int idle = 0;
    while (at < input.size()) {
        if (stop.load()) {
            pico_resetEngine(engine_, PICO_RESET_SOFT);
            return true;
        }
        pico_Int16 put = 0;
        const auto size = static_cast<pico_Int16>(std::min<size_t>(input.size() - at, 32767));
        pico_Status s = pico_putTextUtf8(engine_, reinterpret_cast<const pico_Char*>(input.data() + at), size, &put);
        if (s != PICO_OK) {
            why = engine_message(engine_, s);
            pico_resetEngine(engine_, PICO_RESET_FULL);
            return false;
        }
        at += static_cast<size_t>(std::max<pico_Int16>(put, 0));
        idle = put > 0 ? 0 : idle + 1;
        if (idle > 3) {   // it takes nothing and has nothing to say: give up rather than spin
            pico_resetEngine(engine_, PICO_RESET_FULL);
            return why = "Pico took none of the text", false;
        }
        do {
            if (stop.load()) {
                pico_resetEngine(engine_, PICO_RESET_SOFT);
                return true;
            }
            pico_Int16 got = 0, type = 0;
            s = pico_getData(engine_, out.data(), static_cast<pico_Int16>(out.size() * sizeof(int16_t)), &got, &type);
            if (got > 0 && type == PICO_DATA_PCM_16BIT) {
                gathered.insert(gathered.end(), out.begin(), out.begin() + got / 2);
                if (gathered.size() >= 2048) give();   // about an eighth of a second at a time
            }
        } while (s == PICO_STEP_BUSY);
        if (s != PICO_STEP_IDLE) {
            why = engine_message(engine_, s);
            pico_resetEngine(engine_, PICO_RESET_FULL);
            return false;
        }
    }
    give();
    return true;
}

// ----- 16 kHz to 24 kHz

std::vector<int16_t> Upsampler::feed(std::span<const int16_t> in) {
    for (int16_t s : in) in_.push_back(static_cast<float>(s));
    return make(false);
}

std::vector<int16_t> Upsampler::flush() {
    if (flushed_) return {};
    flushed_ = true;
    return make(true);
}

std::vector<int16_t> Upsampler::make(bool to_end) {
    std::vector<int16_t> out;
    const long total = base_ + static_cast<long>(in_.size());
    const auto& t = taps();
    for (;;) {
        // Output sample n sits at input position 2n/3: input sample i, and r thirds on.
        const long two = 2 * next_, i = two / 3;
        const int r = static_cast<int>(two % 3);
        if (to_end ? two >= 3 * total : i + kHalf >= total) break;   // past the end, or the look-ahead not here yet
        float acc = 0;
        const auto& h = t[static_cast<size_t>(r)];
        for (int k = -kHalf + 1; k <= kHalf; ++k) {
            const long j = i + k;
            if (j < base_ || j >= total) continue;   // before the start, or past the end: silence
            acc += in_[static_cast<size_t>(j - base_)] * h[static_cast<size_t>(k + kHalf - 1)];
        }
        out.push_back(static_cast<int16_t>(std::clamp(std::lround(acc), -32768L, 32767L)));
        ++next_;
    }
    // What no later output reaches is let go.
    const long keep_from = (2 * next_) / 3 - kHalf + 1;
    if (keep_from > base_) {
        const long drop = std::min<long>(keep_from - base_, static_cast<long>(in_.size()));
        in_.erase(in_.begin(), in_.begin() + drop);
        base_ += drop;
    }
    return out;
}

std::unique_ptr<Voice> make_pico_voice(PicoEngine& engine, double speed) { return std::make_unique<PicoVoice>(engine, speed); }

}  // namespace lite::core
