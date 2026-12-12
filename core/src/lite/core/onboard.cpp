#include "lite/core/onboard.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <cstdlib>
#include <vector>

#include "kws.h"
#include "lite_vocab.h"
#include "mmrt.h"
#include "stt_core.h"

namespace lite::core {

namespace {

void* allocate(size_t bytes) { return std::malloc(bytes); }
void release(void* p) { std::free(p); }

float since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t).count();
}

}  // namespace

struct OnBoardListener::Model {
    mmrt_model_t model{};
    bool opened = false;
    std::vector<uint8_t> bytes;   // the image, when the listener keeps it
    // Closed before the bytes go (a destructor's body runs before its members' destructors): closing reads them.
    ~Model() {
        if (opened) mmrt_close(&model, release);
    }
};

OnBoardListener::OnBoardListener() = default;
OnBoardListener::~OnBoardListener() = default;

bool OnBoardListener::is_open() const { return model_ != nullptr; }

bool OnBoardListener::open(const void* image, size_t size, std::string& why) {
    return use(std::make_unique<Model>(), image, size, why);
}

bool OnBoardListener::open(std::vector<uint8_t> image, std::string& why) {
    auto m = std::make_unique<Model>();
    m->bytes = std::move(image);
    const void* data = m->bytes.data();
    const size_t size = m->bytes.size();
    return use(std::move(m), data, size, why);
}

bool OnBoardListener::use(std::unique_ptr<Model> m, const void* image, size_t size, std::string& why) {
    model_.reset();
    const int opened = image && size >= 64 ? mmrt_open(&m->model, image, size) : -1;
    m->opened = m->model.hdr != nullptr;   // bound to the image, even if then short of memory: closed either way
    if (opened == -3) return why = "the board ran out of memory while opening its speech model", false;
    if (opened != 0) return why = "this is not a speech model the board can use", false;
    const mmrt_header_t* hdr = m->model.hdr;
    if (m->model.tensors[hdr->input].channels != babytalk_mel_bins() ||
        static_cast<int>(hdr->out_valid) != babytalk_vocab_size() + 1)
        return why = "this speech model does not match the board's listening (its sizes differ)", false;
    model_ = std::move(m);
    return true;
}

bool OnBoardListener::run(std::span<const int16_t> samples, std::vector<int8_t>& out, int& frames, int& stride,
                          int& exp, std::string& why, Timing& t) {
    if (!model_) return why = "no speech model is loaded", false;
    const int n = static_cast<int>(samples.size());
    if (n < babytalk_hop()) return why = "the recording is too short to hear", false;
    if (static_cast<double>(n) > longest * rate) return why = "the recording is too long to hear on the board", false;
    // As BabyTalk's engine (stt_engine_run): features at the recording's own length, quantized to the model's input
    // scale, clamped to 8 bits; then the model.
    auto start = std::chrono::steady_clock::now();
    const int T = stt_num_frames(n), mel = babytalk_mel_bins();
    std::vector<float> features(static_cast<size_t>(T) * mel), scratch(stt_scratch_floats());
    std::vector<int16_t> q16(static_cast<size_t>(T) * mel);
    std::vector<int8_t> q8(q16.size());
    mmrt_model_t& m = model_->model;
    stt_features(samples.data(), n, features.data(), scratch.data());
    stt_fill_quant(features.data(), T, q16.data(), T, m.tensors[m.hdr->input].exp);
    for (size_t i = 0; i < q16.size(); ++i) q8[i] = static_cast<int8_t>(std::clamp<int>(q16[i], -128, 127));
    t.features_ms = since(start);
    start = std::chrono::steady_clock::now();
    frames = 0;
    const int8_t* y = mmrt_run(&m, q8.data(), T, &frames, allocate, release);
    t.model_ms = since(start);
    if (!y) return why = "the board ran out of memory while listening", false;
    stride = m.tensors[m.hdr->output].channels;
    exp = m.tensors[m.hdr->output].exp;
    out.assign(y, y + static_cast<size_t>(frames) * static_cast<size_t>(stride));
    return true;
}

std::string OnBoardListener::words_of(const std::vector<int8_t>& out, int frames, int stride) {
    // The likeliest pieces, joined into words.
    const int valid = static_cast<int>(model_->model.hdr->out_valid);
    std::vector<int16_t> logits(static_cast<size_t>(frames) * valid);
    for (int f = 0; f < frames; ++f)
        for (int v = 0; v < valid; ++v) logits[static_cast<size_t>(f) * valid + v] = out[static_cast<size_t>(f) * stride + v];
    std::vector<char> text(1024);
    const int length = stt_ctc_greedy(logits.data(), frames, babytalk_vocab_size(), babytalk_vocab(), text.data(), text.size());
    return std::string(text.data(), static_cast<size_t>(std::max(length, 0)));
}

bool OnBoardListener::transcribe(std::span<const int16_t> samples, std::string& words, std::string& why, Timing* timing) {
    words.clear();
    std::lock_guard lock(running_);
    Timing t;
    std::vector<int8_t> out;
    int frames = 0, stride = 0, exp = 0;
    if (!run(samples, out, frames, stride, exp, why, t)) return false;
    const auto start = std::chrono::steady_clock::now();
    words = words_of(out, frames, stride);
    t.decode_ms = since(start);
    if (timing) *timing = t;
    return true;
}

// ----- words to listen for

namespace {

// The scorer's table of the model's pieces, made once (kws_init keeps it for every phrase).
void pieces_once() {
    static std::once_flag once;
    std::call_once(once, [] { kws_init(babytalk_vocab(), babytalk_vocab_size()); });
}

}  // namespace

struct OnBoardListener::Phrase::Pieces {
    kws_phrase_t p{};
};

OnBoardListener::Phrase::Phrase(const std::vector<std::string>& spellings, int cap) : pieces_(std::make_unique<Pieces>()) {
    pieces_once();
    for (const std::string& spelling : spellings) kws_add_spelling(&pieces_->p, spelling.c_str(), cap);
}

OnBoardListener::Phrase::~Phrase() = default;

int OnBoardListener::Phrase::ways() const { return pieces_->p.n_seqs; }

bool OnBoardListener::spot(std::span<const int16_t> samples, const Phrase& phrase, Spotted& found, std::string& why,
                           Timing* timing) {
    found = Spotted{};
    found.length = static_cast<double>(samples.size()) / rate;
    std::lock_guard lock(running_);
    Timing t;
    std::vector<int8_t> out;
    int frames = 0, stride = 0, exp = 0;
    if (!run(samples, out, frames, stride, exp, why, t)) return false;
    const auto start = std::chrono::steady_clock::now();
    found.heard = words_of(out, frames, stride);
    if (phrase.ways() > 0 && frames > 0) {
        int from = 0, to = 0;
        found.score = kws_score(&phrase.pieces_->p, out.data(), frames, stride, exp, &from, &to);
        // The model gives one row for every 8 of the features' 10 ms frames: a row is 80 ms of sound.
        const double row = static_cast<double>(babytalk_hop()) * STT_SUB / rate;
        found.from = from * row;
        found.to = std::min((to + 1) * row, found.length);
    }
    t.decode_ms = since(start);
    if (timing) *timing = t;
    return true;
}

}  // namespace lite::core
