// Where a sentence's syllables are heard in its sound, so each mouth shape the planner chose comes on time (the
// main project's core/companion/performance.py, "Where the syllables are heard", ported; checked against a
// recording of Standard's own on four test recordings, fixtures/speech_text.json).
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/planner.hpp"

namespace lite::core {

// The syllables' places in the sentence (in phonemes), its length, and where its clauses start.
struct Timing {
    std::vector<double> at;
    double length = 0;
    struct Clause {
        int first;      // the clause's first syllable
        double place;   // where it starts, in phonemes
        bool end;       // after a full stop (else after a comma)
    };
    std::vector<Clause> clauses;
};

// Timing for syllables known only by their number: evenly spaced.
Timing even_timing(int count);
// A plan's timing (planner.hpp).
Timing timing_of(const Plan& plan);

// Where each syllable is heard in a whole sentence's sound (sample offsets): the syllables' places among the
// phonemes spread over the time the voice sounds, each clause with a pause before it starting where the sound
// starts again.
std::vector<int64_t> syllable_offsets(std::span<const int16_t> samples, int rate, const Timing& timing);

// The same as the sound streams in: a clock counts the sentence's phonemes at the voice's pace while it sounds, and
// at each pause decides which clause starts there.
class SyllableMarks {
public:
    SyllableMarks(int rate, const Timing& timing, double seconds_per_phoneme = 0.047);
    // Sound in (16-bit samples, as bytes); sound out, cut where syllables start, each mark between the pieces.
    struct Out {
        std::string sound;   // empty for a mark
        int syllable = -1;   // the syllable that starts here (for a mark)
    };
    std::vector<Out> feed(std::string_view chunk);
    std::vector<Out> flush();

private:
    int rate_, n_, count_;
    std::vector<double> at_;
    std::vector<Timing::Clause> clauses_;
    double pace_, usual_;
    std::string pending_;
    std::vector<double> history_;
    double loudest_ = -100.0;
    bool started_ = false;
    double sounding_ = 0.0;
    int quiet_ = 0;
    double anchor_place_ = 0.0, anchor_sounding_ = 0.0;
    int next_ = 0;
    int clause_ = -1;

    int step(double level);   // the syllable due now, or -1
    bool waiting(double when) const;
    void resume(double pause);
};

}  // namespace lite::core
