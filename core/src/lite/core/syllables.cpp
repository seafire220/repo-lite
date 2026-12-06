#include "lite/core/syllables.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace lite::core {

namespace {

constexpr double STEP = 0.01;                 // seconds per loudness reading
constexpr double FLOOR_DB = -40.0;            // quieter than this is silence (or 35 dB under the loudest)
constexpr double GAP_DB = 5.0;                // a dip that stays within this of the silence...
constexpr double GAP_MIN = 0.07;              // ...for this many seconds may be a clause's pause
constexpr double CLEAR_PAUSE = 0.2;           // quiet this long is a pause, whether or not a clause ends there
constexpr double PAUSE = 0.15;                // in sound that streams in, quiet this long is a pause
constexpr double LONG_PAUSE = 0.3;            // a pause this long more likely follows a full stop than a comma
constexpr double PRIOR_PHONEMES = 10.0;       // how much the usual pace counts against the pace heard so far
constexpr double HOLD = 0.6;                  // seconds of sound past a full stop, at least, before its pause is given up
const double FULL = 32768.0 * 32768.0;

int readings(int rate) { return std::max(1, static_cast<int>(rate * STEP)); }

double decibels(double power) { return power > 0 ? 10 * std::log10(std::max(power, 1e-12) / FULL) : -100.0; }

// Loudness in dB, one reading every STEP seconds, lightly smoothed (the mean of it and the two before).
std::vector<double> levels(std::span<const int16_t> a, int rate) {
    const size_t n = static_cast<size_t>(readings(rate)), frames = a.size() / n;
    std::vector<double> db(frames), out(frames), total(frames + 1, 0.0);
    for (size_t f = 0; f < frames; ++f) {
        int64_t sum = 0;
        for (size_t i = 0; i < n; ++i) sum += static_cast<int64_t>(a[f * n + i]) * a[f * n + i];
        db[f] = decibels(static_cast<double>(sum) / static_cast<double>(n));
        total[f + 1] = total[f] + db[f];
    }
    for (size_t f = 0; f < frames; ++f) {
        const size_t low = f >= 2 ? f - 2 : 0;
        out[f] = (total[f + 1] - total[low]) / static_cast<double>(f + 1 - low);
    }
    return out;
}

// Clause starts to pauses, both in order, at the least total cost: [(clause, pause)]. A clause after a full stop
// nearly always has a pause before it; one after a comma often has none; and a voice may pause where no clause
// ends.
std::vector<std::pair<int, int>> match(const std::vector<double>& expected, const std::vector<bool>& ends,
                                       const std::vector<double>& pauses, double scale) {
    const int rows = static_cast<int>(expected.size()), cols = static_cast<int>(pauses.size());
    const double inf = std::numeric_limits<double>::infinity();
    std::vector<std::vector<double>> cost(rows + 1, std::vector<double>(cols + 1, inf));
    std::vector<std::vector<char>> how(rows + 1, std::vector<char>(cols + 1, 0));
    for (int k = 0; k <= cols; ++k) cost[0][k] = 0.0;
    for (int b = 1; b <= rows; ++b) {
        const double miss = ends[b - 1] ? 2.0 : 1.0;
        cost[b][0] = cost[b - 1][0] + miss;
        how[b][0] = 'x';
        for (int k = 1; k <= cols; ++k) {
            double best = cost[b][k - 1];
            char step = 'u';
            if (cost[b - 1][k] + miss < best) {
                best = cost[b - 1][k] + miss;
                step = 'x';
            }
            const double d = std::fabs(pauses[k - 1] - expected[b - 1]) / scale;
            if (d < 2.5 && cost[b - 1][k - 1] + d < best) {
                best = cost[b - 1][k - 1] + d;
                step = 'm';
            }
            cost[b][k] = best;
            how[b][k] = step;
        }
    }
    std::vector<std::pair<int, int>> pairs;
    int b = rows, k = cols;
    while (b > 0) {
        const char step = how[b][k];
        if (step == 'm') {
            pairs.emplace_back(b - 1, k - 1);
            --b;
            --k;
        } else if (step == 'x') {
            --b;
        } else {
            --k;
        }
    }
    std::reverse(pairs.begin(), pairs.end());
    return pairs;
}

}  // namespace

Timing even_timing(int count) {
    Timing t;
    for (int k = 0; k < count; ++k) t.at.push_back(3.0 * k);
    t.length = 3.0 * count;
    return t;
}

Timing timing_of(const Plan& plan) {
    Timing t;
    for (float a : plan.at) t.at.push_back(a);
    t.length = plan.length;
    for (const auto& c : plan.clauses) t.clauses.push_back({c.syllable, c.at, c.end});
    return t;
}

std::vector<int64_t> syllable_offsets(std::span<const int16_t> samples, int rate, const Timing& timing) {
    const std::vector<double>& at = timing.at;
    const int count = static_cast<int>(at.size());
    if (count == 0) return {};
    const int64_t n = readings(rate);
    const std::vector<double> db = levels(samples, rate);
    const double loudest = db.empty() ? -100.0 : *std::max_element(db.begin(), db.end());
    const double floor = db.empty() ? FLOOR_DB : std::max(FLOOR_DB, loudest - 35);
    std::vector<bool> voiced(db.size());
    for (size_t i = 0; i < db.size(); ++i) voiced[i] = db[i] > floor;
    if (std::find(voiced.begin(), voiced.end(), true) == voiced.end()) {
        const int64_t frames = std::max<int64_t>(1, static_cast<int64_t>(db.size()));
        std::vector<int64_t> out;
        for (int k = 0; k < count; ++k) out.push_back(n * (frames * k / count));
        return out;
    }
    const int first = static_cast<int>(std::find(voiced.begin(), voiced.end(), true) - voiced.begin());
    const int last = static_cast<int>(db.size()) - 1 - static_cast<int>(std::find(voiced.rbegin(), voiced.rend(), true) - voiced.rbegin());
    // Dips that may be pauses.
    std::vector<std::pair<int, int>> gaps;
    for (int f = first; f <= last;) {
        if (db[f] <= floor + GAP_DB) {
            int g = f;
            while (g <= last && db[g] <= floor + GAP_DB) ++g;
            if ((g - f) * STEP >= GAP_MIN) gaps.emplace_back(f, g);
            f = g;
        } else {
            ++f;
        }
    }
    std::vector<Timing::Clause> clauses;
    for (const auto& c : timing.clauses)
        if (0 < c.first && c.first < count) clauses.push_back(c);
    const double total = std::max(timing.length, at.back() + 1.0);
    const double span = last + 1 - first;
    std::vector<double> expected, middles;
    std::vector<bool> ends;
    for (const auto& c : clauses) {
        expected.push_back(first + c.place / total * span);
        ends.push_back(c.end);
    }
    for (const auto& [a, b] : gaps) middles.push_back((a + b) / 2.0);
    const auto pairs = match(expected, ends, middles, 0.1 * span + 15);
    std::vector<bool> matched(gaps.size(), false);
    for (const auto& p : pairs) matched[p.second] = true;
    std::vector<bool> paused(db.size(), false);
    for (size_t i = 0; i < gaps.size(); ++i)
        if (matched[i] || (gaps[i].second - gaps[i].first) * STEP >= CLEAR_PAUSE)
            for (int f = gaps[i].first; f < gaps[i].second; ++f) paused[f] = true;
    std::vector<int> sounding;   // frames the clock runs in
    std::vector<int> before(db.size(), -1);
    for (int f = first; f <= last; ++f)
        if (!paused[f]) {
            before[f] = static_cast<int>(sounding.size());
            sounding.push_back(f);
        }
    std::vector<std::pair<double, double>> anchors = {{0.0, 0.0}};
    for (const auto& [c, g] : pairs) {
        int start = gaps[g].second;
        while (start <= last && before[start] < 0) ++start;
        if (start <= last && before[start] >= 0 && clauses[c].place > anchors.back().first)
            anchors.emplace_back(clauses[c].place, static_cast<double>(before[start]));
    }
    anchors.emplace_back(total, static_cast<double>(sounding.size()));
    std::vector<int64_t> out;
    int64_t previous = -1;
    for (double u : at) {
        size_t k = 0;
        while (k + 2 < anchors.size() && anchors[k + 1].first <= u) ++k;
        const auto [u0, s0] = anchors[k];
        const auto [u1, s1] = anchors[k + 1];
        const double x = s0 + (u - u0) / std::max(1e-6, u1 - u0) * (s1 - s0);
        const long index = std::min<long>(static_cast<long>(sounding.size()) - 1,
                                          std::max<long>(0, static_cast<long>(std::ceil(x - 1e-9))));
        int64_t frame = sounding[static_cast<size_t>(index)];
        if (previous >= 0) frame = std::max(frame, previous);
        out.push_back(frame);
        previous = frame;
    }
    for (auto& f : out) f *= n;
    return out;
}

SyllableMarks::SyllableMarks(int rate, const Timing& timing, double seconds_per_phoneme)
    : rate_(rate), n_(readings(rate)), count_(static_cast<int>(timing.at.size())), at_(timing.at) {
    for (const auto& c : timing.clauses)
        if (0 < c.first && c.first < count_) clauses_.push_back(c);
    pace_ = usual_ = seconds_per_phoneme / STEP;   // readings per phoneme
}

std::vector<SyllableMarks::Out> SyllableMarks::feed(std::string_view chunk) {
    std::vector<Out> out;
    const std::string data = pending_ + std::string(chunk);
    const size_t frame_bytes = 2 * static_cast<size_t>(n_);
    const size_t usable = data.size() - data.size() % frame_bytes;
    size_t start = 0;
    for (size_t pos = 0; pos < usable; pos += frame_bytes) {
        int64_t sum = 0;
        for (size_t i = 0; i < static_cast<size_t>(n_); ++i) {
            const auto lo = static_cast<uint8_t>(data[pos + 2 * i]), hi = static_cast<uint8_t>(data[pos + 2 * i + 1]);
            const auto s = static_cast<int16_t>(static_cast<uint16_t>(lo | hi << 8));
            sum += static_cast<int64_t>(s) * s;
        }
        const double power = static_cast<double>(sum) / n_;
        const double level = power > 0 ? 10 * std::log10(power / FULL) : -100.0;
        history_.push_back(level);
        if (history_.size() > 3) history_.erase(history_.begin());
        double mean = 0;
        for (double h : history_) mean += h;
        const int mark = step(mean / static_cast<double>(history_.size()));
        if (mark >= 0) {
            if (pos > start) out.push_back({data.substr(start, pos - start), -1});
            out.push_back({"", mark});
            start = pos;
        }
    }
    if (usable > start) out.push_back({data.substr(start, usable - start), -1});
    pending_ = data.substr(usable);
    return out;
}

std::vector<SyllableMarks::Out> SyllableMarks::flush() {
    std::vector<Out> out;
    if (!pending_.empty()) out.push_back({pending_, -1});
    pending_.clear();
    return out;
}

int SyllableMarks::step(double level) {
    loudest_ = std::max(loudest_, level);
    const int pause = static_cast<int>(PAUSE / STEP);
    if (level <= std::max(FLOOR_DB, loudest_ - 35)) {
        if (started_) {
            ++quiet_;
            if (quiet_ < pause) sounding_ += 1;                 // a stop between sounds, part of the word
            else if (quiet_ == pause) sounding_ -= pause - 1;   // a pause after all
        }
        return -1;
    }
    started_ = true;
    if (quiet_ >= pause) resume(quiet_ * STEP);
    quiet_ = 0;
    sounding_ += 1;
    int due = -1;
    while (next_ < count_) {
        const double when = anchor_sounding_ + (at_[next_] - anchor_place_) * pace_;
        if (when > sounding_ || waiting(when)) break;
        due = next_++;
    }
    return due;
}

bool SyllableMarks::waiting(double when) const {
    // At a full stop, wait for its pause (a voice nearly always makes one): for a while, or for half as long again
    // as the sentence has taken, if longer.
    if (clause_ + 1 >= static_cast<int>(clauses_.size())) return false;
    const auto& upcoming = clauses_[clause_ + 1];
    return upcoming.end && next_ >= upcoming.first &&
           sounding_ - when < std::max(HOLD / STEP, 0.5 * (when - anchor_sounding_));
}

void SyllableMarks::resume(double pause) {
    // Sound again after a pause: decide which clause starts now.
    const double now = anchor_place_ + (sounding_ - anchor_sounding_) / pace_;
    const double scale = std::max(5.0, 0.3 * (now - anchor_place_));
    bool have = false;
    double best_cost = 0;
    int best = -1;
    double skipped = 0.0;
    for (int i = clause_ + 1; i < static_cast<int>(clauses_.size()); ++i) {
        const auto& c = clauses_[i];
        double cost = std::fabs(c.place - now) / scale + skipped;
        if ((pause >= LONG_PAUSE) != c.end) cost += 0.5;
        if (!have || cost < best_cost) {
            have = true;
            best_cost = cost;
            best = i;
        }
        skipped += c.end ? 1.5 : 0.5;
    }
    if (!have || best_cost > 2.5) return;
    clause_ = best;
    const auto& c = clauses_[clause_];
    if (c.place > 0) pace_ = (sounding_ + usual_ * PRIOR_PHONEMES) / (c.place + PRIOR_PHONEMES);
    anchor_place_ = c.place;
    anchor_sounding_ = sounding_;
    next_ = c.first;
}

}  // namespace lite::core
