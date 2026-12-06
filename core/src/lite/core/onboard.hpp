// Listening on the board itself: free, private, no key, no network (decision L-010). BabyTalk's speech-to-text
// (third_party/babytalk, MIT; NVIDIA's Citrinet-256 model, CC-BY-4.0): a recording's log-mel features, the
// 4-bit model, then the likeliest word pieces. English only, and of basic accuracy; Groq's Whisper with the
// buyer's free key (listen.hpp) hears far better. The same steps run on the board (its vector unit, both cores)
// and in the tests on a computer (the portable kernels, which compute exactly the same).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace lite::core {

class OnBoardListener {
public:
    static constexpr int rate = 16000;          // samples a second it hears
    static constexpr double longest = 64.0;     // seconds a recording may last

    OnBoardListener();
    ~OnBoardListener();
    OnBoardListener(const OnBoardListener&) = delete;
    OnBoardListener& operator=(const OnBoardListener&) = delete;

    // Use a model (the .mmrt image: on the board, its flash partition mapped into memory; on a computer, the file's
    // bytes), which must stay where it is while in use. False, with why, if it is not one.
    bool open(const void* model, size_t size, std::string& why);
    bool is_open() const;

    struct Timing {
        float features_ms = 0, model_ms = 0, decode_ms = 0;
    };
    // The words in a recording (16-bit mono at `rate`); false, with why, if it could not be heard.
    bool transcribe(std::span<const int16_t> samples, std::string& words, std::string& why, Timing* timing = nullptr);

private:
    struct Model;
    std::unique_ptr<Model> model_;
};

}  // namespace lite::core
