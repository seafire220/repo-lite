#include "lite/core/wakeword.hpp"

#include <algorithm>
#include <array>
#include <map>

#include "lite/core/speech_text.hpp"

namespace lite::core::wakeword {

namespace {

#include "lite/core/wake_table.inc"

// Words a recogniser may write for a greeting run together with a name ("Hamika", "A Mika"): Standard's _LEAD_INS.
constexpr std::array<std::string_view, 13> kLeadIns = {"HEY", "HI",  "HELLO", "HAY",  "HE", "A",     "AH",
                                                       "OH",  "OK",  "OKAY",  "HIYA", "YO", "HELLO'"};

// str.split() (on any white space).
std::vector<std::u32string> split(const std::u32string& text) {
    std::vector<std::u32string> out;
    for (size_t i = 0; i < text.size();) {
        if (is_space(text[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < text.size() && !is_space(text[j])) ++j;
        out.push_back(text.substr(i, j - i));
        i = j;
    }
    return out;
}

}  // namespace

std::string clean(std::string_view text) {
    // A character at a time (tools/make_fold_table.py says why that is the same), then single spaces.
    std::string pieces;
    for (const char32_t c : to_u32(text)) {
        if (c < 0x80) {
            if (c >= 'a' && c <= 'z') pieces += static_cast<char>(c - 'a' + 'A');
            else if ((c >= 'A' && c <= 'Z') || c == '\'') pieces += static_cast<char>(c);
            else pieces += ' ';
            continue;
        }
        const auto* end = kWakeTable + sizeof kWakeTable / sizeof kWakeTable[0];
        const auto* hit = std::lower_bound(kWakeTable, end, c, [](const WakeEntry& e, char32_t v) { return e.from < v; });
        pieces += hit != end && hit->from == c ? hit->to : " ";
    }
    std::string out;
    for (size_t i = 0; i < pieces.size();) {
        if (pieces[i] == ' ') {
            ++i;
            continue;
        }
        size_t j = pieces.find(' ', i);
        if (j == std::string::npos) j = pieces.size();
        if (!out.empty()) out += ' ';
        out.append(pieces, i, j - i);
        i = j;
    }
    return out;
}

std::vector<std::string> phrases(std::string_view name, std::string_view phrase) {
    const std::string own = clean(phrase);
    if (!own.empty()) return {own};
    const std::string all = clean(name);
    const std::string first = all.substr(0, all.find(' '));
    if (first.empty()) return {};
    return {"HEY " + first, "HI " + first, "HELLO " + first};
}

std::string title(std::string_view words) {
    // As Python's str.title on what clean gives (letters, apostrophes, spaces): a letter after a letter is small,
    // any other a capital ("DON'T" is "Don'T").
    std::string out(words);
    bool after_letter = false;
    for (char& c : out) {
        const bool upper = c >= 'A' && c <= 'Z', lower = c >= 'a' && c <= 'z';
        if (upper || lower) {
            if (after_letter && upper) c = static_cast<char>(c - 'A' + 'a');
            if (!after_letter && lower) c = static_cast<char>(c - 'a' + 'A');
            after_letter = true;
        } else {
            after_letter = false;
        }
    }
    return out;
}

double similarity(std::string_view a_text, std::string_view b_text) {
    // difflib.SequenceMatcher(None, a, b).ratio(): twice the characters in its matching blocks, over both lengths.
    const std::u32string a = to_u32(a_text), b = to_u32(b_text);
    const int la = static_cast<int>(a.size()), lb = static_cast<int>(b.size());
    if (la + lb == 0) return 1.0;
    std::map<char32_t, std::vector<int>> b2j;
    for (int j = 0; j < lb; ++j) b2j[b[j]].push_back(j);
    if (lb >= 200) {   // its "autojunk": characters more common than 1 in 100 are not looked up
        const size_t most = static_cast<size_t>(lb / 100 + 1);
        for (auto it = b2j.begin(); it != b2j.end();) it = it->second.size() > most ? b2j.erase(it) : std::next(it);
    }
    struct Match {
        int i, j, k;
    };
    const auto longest = [&](int alo, int ahi, int blo, int bhi) {
        Match best{alo, blo, 0};
        std::map<int, int> j2len;
        for (int i = alo; i < ahi; ++i) {
            std::map<int, int> next;
            const auto at = b2j.find(a[i]);
            if (at != b2j.end()) {
                for (const int j : at->second) {
                    if (j < blo) continue;
                    if (j >= bhi) break;
                    const auto before = j2len.find(j - 1);
                    const int k = next[j] = (before == j2len.end() ? 0 : before->second) + 1;
                    if (k > best.k) best = {i - k + 1, j - k + 1, k};
                }
            }
            j2len = std::move(next);
        }
        // Grown by equal characters on each side (there is no junk to stop at).
        while (best.i > alo && best.j > blo && a[best.i - 1] == b[best.j - 1]) best = {best.i - 1, best.j - 1, best.k + 1};
        while (best.i + best.k < ahi && best.j + best.k < bhi && a[best.i + best.k] == b[best.j + best.k]) ++best.k;
        return best;
    };
    int matches = 0;
    std::vector<std::array<int, 4>> queue{{0, la, 0, lb}};
    while (!queue.empty()) {
        const auto [alo, ahi, blo, bhi] = queue.back();
        queue.pop_back();
        const Match m = longest(alo, ahi, blo, bhi);
        if (!m.k) continue;
        matches += m.k;
        if (alo < m.i && blo < m.j) queue.push_back({alo, m.i, blo, m.j});
        if (m.i + m.k < ahi && m.j + m.k < bhi) queue.push_back({m.i + m.k, ahi, m.j + m.k, bhi});
    }
    return 2.0 * matches / (la + lb);
}

std::string after_wake(std::string_view transcript, const std::vector<std::string>& words) {
    std::vector<std::string> names;   // the last word of each phrase (a set in Standard: only "any" is asked of it)
    for (const std::string& w : words) {
        const std::string c = clean(w);
        if (!c.empty()) names.push_back(c.substr(c.rfind(' ') + 1));
    }
    const std::vector<std::u32string> tokens = split(to_u32(transcript));
    std::vector<std::string> plain;
    for (const auto& t : tokens) plain.push_back(clean(to_utf8(t)));
    size_t cut = 0;
    for (size_t i = 0; i < plain.size() && i < 4; ++i) {
        const std::string& word = plain[i];
        if (word.empty()) continue;
        const bool named = std::any_of(names.begin(), names.end(), [&](const std::string& name) {
            return similarity(word, name) >= 0.6 ||
                   (word.size() > name.size() && word.compare(word.size() - name.size(), name.size(), name) == 0);
        });
        if (named) {
            cut = i + 1;
            break;
        }
    }
    if (!cut)
        while (cut < plain.size() && cut < 2 && std::find(kLeadIns.begin(), kLeadIns.end(), plain[cut]) != kLeadIns.end())
            ++cut;
    std::u32string rest;
    for (size_t i = cut; i < tokens.size(); ++i) {
        if (i > cut) rest += U' ';
        rest += tokens[i];
    }
    // .lstrip(",.!?;: ").strip()
    size_t a = 0;
    while (a < rest.size() && std::u32string_view(U",.!?;: ").find(rest[a]) != std::u32string_view::npos) ++a;
    const std::string kept = py_strip(to_utf8(std::u32string_view(rest).substr(a)));
    const std::u32string k = to_u32(kept);
    return split(k).size() >= 2 || (!k.empty() && k.back() == U'?') ? kept : "";
}

float threshold(std::string_view sensitivity) {
    if (sensitivity == "low") return -6.0f;
    if (sensitivity == "high") return -14.0f;
    return -10.0f;
}

Spotter::Spotter(OnBoardListener* model, std::vector<std::string> words, std::string_view sensitivity)
    : model_(model), threshold_(wakeword::threshold(sensitivity)) {
    for (const std::string& w : words)
        if (std::string c = clean(w); !c.empty()) words_.push_back(std::move(c));
    if (!model_ || !model_->is_open()) {
        error_ = "the wake-word model is not on this device";
        return;
    }
    if (words_.empty()) {
        error_ = "there are no words to listen for";
        return;
    }
    // Only words with letters can be spelt in the model's pieces.
    std::vector<std::string> spellings;
    for (const std::string& w : words_)
        if (std::any_of(w.begin(), w.end(), [](char c) { return c >= 'A' && c <= 'Z'; })) spellings.push_back(w);
    phrase_ = std::make_unique<OnBoardListener::Phrase>(spellings);
    if (phrase_->ways() == 0) error_ = "these words cannot be listened for";
}

Spotter::Spotter(std::vector<std::string> words, Score score, std::string_view sensitivity)
    : stand_in_(std::move(score)), threshold_(wakeword::threshold(sensitivity)) {
    for (const std::string& w : words)
        if (std::string c = clean(w); !c.empty()) words_.push_back(std::move(c));
    if (words_.empty()) error_ = "there are no words to listen for";
}

Spotter::Heard Spotter::listen(std::span<const int16_t> utterance) {
    Heard h;
    if (!ready()) return h;
    if (stand_in_) {
        h = stand_in_(utterance);
    } else {
        OnBoardListener::Spotted s;
        OnBoardListener::Timing t;
        std::string why;
        if (!model_->spot(utterance, *phrase_, s, why, &t)) return Heard{};
        h.score = s.score;
        h.from = s.from;
        h.to = s.to;
        h.length = s.length;
        h.heard = s.heard;
        h.ms = t.features_ms + t.model_ms + t.decode_ms;
    }
    h.woken = h.score >= threshold_;
    h.more = h.woken && h.length - h.to > kMoreAfter;
    return h;
}

}  // namespace lite::core::wakeword
