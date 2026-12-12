// Listening on the board itself: free, private, no key, no network (decision L-010). BabyTalk's speech-to-text
// (third_party/babytalk, MIT; NVIDIA's Citrinet-256 model, CC-BY-4.0): a recording's log-mel features, the
// 4-bit model, then the likeliest word pieces. English only, and of basic accuracy; Groq's Whisper with the
// buyer's free key (listen.hpp) hears far better. The same steps run on the board (its vector unit, both cores)
// and in the tests on a computer (the portable kernels, which compute exactly the same).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace lite::core {

class OnBoardListener {
public:
    static constexpr int rate = 16000;          // samples a second it hears
    static constexpr double longest = 64.0;     // seconds a recording may last

    OnBoardListener();
    ~OnBoardListener();
    OnBoardListener(const OnBoardListener&) = delete;
    OnBoardListener& operator=(const OnBoardListener&) = delete;

    // Use a model: the .mmrt file's bytes (on the board, read from the microSD card into memory), kept by the
    // listener for as long as it needs them. False, with why, if it is not one.
    bool open(std::vector<uint8_t> model, std::string& why);
    // The same, with bytes the listener does not keep (flash mapped into memory, say): they must stay where they are
    // until the listener opens another model or is destroyed, as closing a model reads them too.
    bool open(const void* model, size_t size, std::string& why);
    bool is_open() const;

    struct Timing {
        float features_ms = 0, model_ms = 0, decode_ms = 0;
    };
    // The words in a recording (16-bit mono at `rate`); false, with why, if it could not be heard.
    bool transcribe(std::span<const int16_t> samples, std::string& words, std::string& why, Timing* timing = nullptr);

    // Words to listen for (the wake word): their spellings, each split into the model's word pieces every way it
    // can be, up to `cap` ways each (BabyTalk's phrase scorer, third_party/babytalk/stt/kws.*). Only letters count
    // ("tomato face" is "tomatoface").
    class Phrase {
    public:
        explicit Phrase(const std::vector<std::string>& spellings, int cap = 64);
        ~Phrase();
        Phrase(const Phrase&) = delete;
        Phrase& operator=(const Phrase&) = delete;
        int ways() const;   // how many ways it is spelt in pieces: 0 when it cannot be listened for
    private:
        friend class OnBoardListener;
        struct Pieces;
        std::unique_ptr<Pieces> pieces_;
    };
    struct Spotted {
        float score = -1e30f;   // 0: the words are the model's best reading of some of the sound; less: less like them
        double from = 0, to = 0;   // where in the sound they were heard, in seconds
        double length = 0;         // the sound's length, in seconds
        std::string heard;         // the model's likeliest words for all of it
    };
    // How much a recording sounds like the words: the same model, run once, gives both its words and the score.
    bool spot(std::span<const int16_t> samples, const Phrase& phrase, Spotted& out, std::string& why,
              Timing* timing = nullptr);

private:
    struct Model;
    bool use(std::unique_ptr<Model> model, const void* image, size_t size, std::string& why);
    // The model's output for a recording (int8, `frames` rows of `stride`, scaled by 2 to the `exp`).
    bool run(std::span<const int16_t> samples, std::vector<int8_t>& out, int& frames, int& stride, int& exp,
             std::string& why, Timing& timing);
    std::string words_of(const std::vector<int8_t>& out, int frames, int stride);
    std::unique_ptr<Model> model_;
    std::mutex running_;   // one recording at a time: the model's working memory is its own
};

}  // namespace lite::core
