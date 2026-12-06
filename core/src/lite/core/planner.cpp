#include "lite/core/planner.hpp"

#include <algorithm>
#include <cmath>

namespace lite::core {

namespace {

constexpr double WORD_GAP = 1.2;     // the time between words, in phonemes
constexpr double VOWEL_LEAD = 0.5;   // a mark comes this many phonemes before its vowel
constexpr double SYLLABLE_SECONDS = 0.18;

const std::set<std::string> BIG = {"wave", "laugh", "shrug", "bow", "lean_in", "hands_on_hips"};
const std::map<std::string, int> LEAD = {{"wave", 2}, {"shrug", 2}, {"bow", 2}};
const std::set<std::string> YES = {"yes", "yeah", "yep", "yup", "sure", "absolutely", "definitely", "exactly",
                                   "certainly", "indeed", "okay", "ok", "alright", "agreed", "correct", "totally",
                                   "right"};
const std::set<std::string> NO = {"no", "nope", "nah", "not", "never", "don't", "doesn't", "didn't", "can't",
                                  "cannot", "won't", "isn't", "aren't", "wasn't", "weren't", "shouldn't",
                                  "wouldn't", "couldn't", "haven't", "hasn't", "nothing", "nobody", "neither", "nor"};
const char* const NO_BUT_FINE[] = {"no problem", "no worries", "not bad", "no doubt", "never mind"};
const char* const UNSURE[] = {"maybe", "perhaps", "probably", "possibly", "i think", "i guess", "not sure",
                              "i wonder", "kind of", "sort of", "who knows"};
const char* const HELLO[] = {"hello", "hi", "hey", "hiya", "howdy", "good morning", "good afternoon",
                             "good evening", "welcome back", "welcome"};
const char* const BYE[] = {"goodbye", "bye", "good night", "goodnight", "see you", "take care", "talk soon",
                           "talk later", "farewell"};
const char* const LAUGH[] = {"haha", "hahaha", "hehe", "heh", "lol", "ha ha"};
const char* const THANKS[] = {"thank you", "thanks", "thank"};
const char* const SORRY[] = {"sorry", "apologies", "apologise", "apologize", "unfortunately"};
const std::set<std::string> STRONG = {"really", "so", "very", "totally", "absolutely", "completely", "super",
                                      "incredibly", "amazing", "awesome", "love", "best", "huge", "wonderful",
                                      "fantastic", "perfect", "seriously"};
const std::set<std::string> COUNTING = {"first", "second", "third", "fourth", "next", "then", "finally", "lastly", "also"};

struct Feeling {
    const char* name;
    const char* words;
    std::vector<const char*> phrases;
};
const std::vector<Feeling>& feelings() {
    static const std::vector<Feeling> all = {
        {"happy",
         "love great wonderful awesome amazing yay glad happy fun excited congratulations congrats fantastic perfect "
         "delighted lovely nice cool sweet cute adorable yummy delicious haha hehe welcome enjoy brilliant terrific "
         "hooray",
         {"can't wait", "well done", "good job", "so happy", "that's great"}},
        {"sad",
         "sorry sad miss unfortunately lost cry crying hurt lonely tired heartbroken depressed unhappy awful terrible "
         "rough sigh grief condolences",
         {"i'm sorry", "so sorry", "that's sad", "miss you"}},
        {"angry", "angry annoyed hate unfair stupid ugh furious mad irritating ridiculous outrageous rude",
         {"how dare", "so annoying", "not fair"}},
        {"surprised", "wow whoa woah omg incredible unbelievable seriously really",
         {"no way", "oh my", "what?!", "really?"}},
        {"embarrassed", "um uh er oops eep blush embarrassing flustered awkward shy",
         {"oh no", "you think so", "stop it"}},
        {"thinking", "hmm hm maybe perhaps wonder guess think suppose possibly probably",
         {"let me think", "let's see", "i wonder", "not sure", "i think"}},
    };
    return all;
}

// UTF-8, one code point at a time: (code point, where it starts, its length in bytes).
struct Char {
    uint32_t cp;
    size_t at, size;
};

std::vector<Char> decode(std::string_view s) {
    std::vector<Char> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (i + n > s.size()) n = 1;
        uint32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
        for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back({cp, i, n});
        i += n;
    }
    return out;
}

bool is_space(uint32_t c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v' || c == 0x85 || c == 0xA0 ||
           c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F ||
           c == 0x3000;
}

// A letter or digit (Python's [^\W_]), with characters beyond ASCII letters unless punctuation or space.
bool is_word_char(uint32_t c) {
    if (c < 0x80) return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (is_space(c)) return false;
    if ((c >= 0x2010 && c <= 0x205E) || (c >= 0x3000 && c <= 0x303F) || (c >= 0xFF01 && c <= 0xFF0F) ||
        (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65))
        return false;   // general punctuation, CJK punctuation, full-width punctuation
    switch (c) {
        case 0xA1: case 0xA7: case 0xAB: case 0xB6: case 0xB7: case 0xBB: case 0xBF: case 0xD7: case 0xF7:
        case 0xA9: case 0xAE: case 0xB0: case 0xB1: return false;
        default: return true;
    }
}

bool is_joiner(uint32_t c) { return c == '\'' || c == 0x2019 || c == '-'; }

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string replace_curly(std::string s) {
    for (size_t at; (at = s.find("\xE2\x80\x99")) != std::string::npos;) s.replace(at, 3, "'");
    return s;
}

std::string_view rstrip(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool ends_with(std::string_view s, std::string_view tail) { return s.size() >= tail.size() && s.substr(s.size() - tail.size()) == tail; }

// Python's str.isupper for a word: a cased letter, and none in lower case (ASCII letters; others uncased).
bool is_upper(std::string_view w) {
    bool cased = false;
    for (char c : w) {
        if (c >= 'a' && c <= 'z') return false;
        if (c >= 'A' && c <= 'Z') cased = true;
    }
    return cased;
}

// Python's round(x, 2).
double round2(double x) { return std::nearbyint(x * 100.0) / 100.0; }

}  // namespace

std::vector<Word> find_words(std::string_view text) {
    std::vector<Word> out;
    auto chars = decode(text);
    for (size_t i = 0; i < chars.size();) {
        if (!is_word_char(chars[i].cp)) {
            ++i;
            continue;
        }
        size_t start = i++;
        for (;;) {
            if (i < chars.size() && is_word_char(chars[i].cp)) {
                ++i;
            } else if (i + 1 < chars.size() && is_joiner(chars[i].cp) && is_word_char(chars[i + 1].cp)) {
                i += 2;
            } else {
                break;
            }
        }
        size_t from = chars[start].at, to = i < chars.size() ? chars[i].at : text.size();
        out.push_back({std::string(text.substr(from, to - from)), from});
    }
    return out;
}

std::pair<std::vector<std::pair<char, float>>, float> syllables_from_spelling(std::string_view word) {
    std::string w = lower_ascii(word);
    auto chars = decode(w);
    double length = static_cast<double>(std::max<size_t>(1, chars.size()));
    bool digits = !chars.empty() && std::all_of(chars.begin(), chars.end(), [](const Char& c) { return c.cp >= '0' && c.cp <= '9'; });
    std::vector<std::pair<char, float>> out;
    if (digits) {
        for (size_t i = 0; i < std::max<size_t>(1, chars.size()); ++i) out.emplace_back('e', static_cast<float>(i));
        return {out, static_cast<float>(length)};
    }
    // Groups of vowels (a, e, i, o, u, y), with where each starts (in characters).
    std::vector<std::pair<std::string, size_t>> groups;
    for (size_t i = 0; i < chars.size();) {
        auto vowel = [&](size_t k) {
            uint32_t c = k < chars.size() ? chars[k].cp : 0;
            return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
        };
        if (!vowel(i)) {
            ++i;
            continue;
        }
        size_t start = i;
        std::string g;
        while (vowel(i)) g += static_cast<char>(chars[i++].cp);
        groups.emplace_back(g, start);
    }
    // A silent final e: "make", "time".
    if (groups.size() > 1 && ends_with(w, "e") && !ends_with(w, "le") && !ends_with(w, "ee") && !ends_with(w, "ye") &&
        groups.back().first == "e")
        groups.pop_back();
    for (const auto& [g, at] : groups) {
        char shape;
        if (g.rfind("oo", 0) == 0 || g.rfind("u", 0) == 0) shape = 'u';
        else if (g.rfind("ou", 0) == 0) shape = (w.rfind("ou", 0) == 0 || w.find("out") != std::string::npos) ? 'a' : 'u';
        else shape = g[0] == 'y' ? 'i' : g[0];
        out.emplace_back(shape, static_cast<float>(std::max(0.0, static_cast<double>(at) - VOWEL_LEAD)));
    }
    if (out.empty()) out.emplace_back('e', 0.0f);
    return {out, static_cast<float>(length)};
}

std::optional<std::string> guess_feeling(std::string_view text) {
    // " " + the words, lower case, one space apart + " "
    std::string lower = " ";
    {
        std::string all = lower_ascii(text);
        bool space = true;
        for (char c : all) {
            bool s = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
            if (s) {
                space = true;
                continue;
            }
            if (space && lower.size() > 1) lower += ' ';
            space = false;
            lower += c;
        }
        lower += ' ';
    }
    std::vector<std::pair<std::string, double>> scores;   // in the order first scored
    auto add = [&](const std::string& f, double v) {
        for (auto& [name, s] : scores)
            if (name == f) return void(s += v);
        scores.emplace_back(f, v);
    };
    for (const Feeling& f : feelings())
        for (const char* phrase : f.phrases)
            if (lower.find(phrase) != std::string::npos) add(f.name, 1.5);
    static const std::map<std::string, std::string> lookup = [] {
        std::map<std::string, std::string> m;
        for (const Feeling& f : feelings()) {
            std::string_view list = f.words;
            for (size_t s = 0; s <= list.size();) {
                size_t e = list.find(' ', s);
                if (e == std::string_view::npos) e = list.size();
                m[std::string(list.substr(s, e - s))] = f.name;
                s = e + 1;
            }
        }
        return m;
    }();
    for (const Word& word : find_words(lower)) {
        auto it = lookup.find(replace_curly(word.text));
        if (it != lookup.end()) add(it->second, 1.0);
    }
    if (ends_with(rstrip(text), "!"))
        for (auto& [name, s] : scores)
            if (name == "happy" || name == "surprised" || name == "angry") s += 0.5;
    if (scores.empty()) return std::nullopt;
    std::stable_sort(scores.begin(), scores.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (scores[0].second < 1.0 || (scores.size() > 1 && scores[1].second == scores[0].second)) return std::nullopt;
    return scores[0].first;
}

int lead_for(const std::string& gesture, const std::map<std::string, float>* strokes) {
    if (strokes) {
        auto it = strokes->find(gesture);
        if (it != strokes->end() && std::isfinite(it->second))
            return std::max(0, std::min(3, static_cast<int>(std::nearbyint(static_cast<double>(it->second) / SYLLABLE_SECONDS))));
    }
    auto it = LEAD.find(gesture);
    return it == LEAD.end() ? 1 : it->second;
}

std::optional<Plan> Planner::plan(std::string_view text, const std::set<std::string>& available,
                                  const std::set<std::string>& asked, bool first,
                                  const std::map<std::string, float>* strokes) {
    std::vector<Word> words = find_words(text);
    if (words.empty()) return std::nullopt;
    Plan p;
    std::vector<int> starts;
    std::vector<double> word_at;
    int n = 0;
    double pos = 0.0;
    for (const Word& w : words) {
        auto [sylls, length] = syllables_from_spelling(w.text);
        starts.push_back(n);
        word_at.push_back(pos);
        for (const auto& [shape, offset] : sylls) {
            p.syllables += shape;
            p.at.push_back(static_cast<float>(round2(pos + offset)));
        }
        n += static_cast<int>(sylls.size());
        pos += static_cast<double>(length) + WORD_GAP;
    }
    p.length = static_cast<float>(round2(pos));
    // Each clause after the first starts at the word after a clause-ending mark (a run of , ; : — – . ! ? …
    // followed by a space or the end).
    auto chars = decode(text);
    auto clause_char = [](uint32_t c) {
        return c == ',' || c == ';' || c == ':' || c == 0x2014 || c == 0x2013 || c == '.' || c == '!' || c == '?' || c == 0x2026;
    };
    for (size_t i = 0; i < chars.size();) {
        if (!clause_char(chars[i].cp) || (i > 0 && clause_char(chars[i - 1].cp))) {
            ++i;
            continue;
        }
        size_t j = i;
        bool end = false;
        while (j < chars.size() && clause_char(chars[j].cp)) {
            uint32_t c = chars[j].cp;
            end = end || c == '.' || c == '!' || c == '?' || c == 0x2026;
            ++j;
        }
        if (j == chars.size() || is_space(chars[j].cp)) {
            size_t mark = chars[i].at;
            auto following = std::find_if(words.begin(), words.end(), [&](const Word& w) { return w.at > mark; });
            if (following != words.end() && following != words.begin()) {
                size_t k = static_cast<size_t>(following - words.begin());
                bool seen = std::any_of(p.clauses.begin(), p.clauses.end(), [&](const Plan::Clause& c) { return c.syllable == starts[k]; });
                if (!seen) p.clauses.push_back({starts[k], static_cast<float>(round2(word_at[k])), end});
            }
        }
        i = j;
    }
    p.events = events(text, words, starts, available, asked, first, strokes);
    for (auto& [k, name, strength] : p.events) strength = static_cast<float>(round2(strength));
    return p;
}

std::vector<std::tuple<int, std::string, float>> Planner::events(std::string_view text, const std::vector<Word>& words,
                                                                 const std::vector<int>& starts,
                                                                 const std::set<std::string>& available,
                                                                 const std::set<std::string>& asked, bool first,
                                                                 const std::map<std::string, float>* strokes) {
    std::vector<std::string> lower;
    for (const Word& w : words) lower.push_back(replace_curly(lower_ascii(w.text)));
    std::string joined;
    for (size_t i = 0; i < lower.size(); ++i) joined += (i ? " " : "") + lower[i];
    struct Found {
        int priority;
        int index;
        std::string gesture;
        double strength;
    };
    std::vector<Found> found;

    auto word_at = [&](std::string_view phrase) -> std::optional<int> {
        std::vector<std::string> parts;
        for (size_t s = 0; s <= phrase.size();) {
            size_t e = phrase.find(' ', s);
            if (e == std::string_view::npos) e = phrase.size();
            parts.emplace_back(phrase.substr(s, e - s));
            s = e + 1;
        }
        for (size_t i = 0; i + parts.size() <= lower.size(); ++i)
            if (std::equal(parts.begin(), parts.end(), lower.begin() + static_cast<long>(i))) return static_cast<int>(i);
        return std::nullopt;
    };
    auto add = [&](int priority, std::optional<int> index, const std::string& gesture, double strength, double chance) {
        if (!index || !available.count(gesture) || asked.count(gesture)) return;
        if (rng.random() < std::min(1.0, chance * static_cast<double>(expressiveness)))
            found.push_back({priority, *index, gesture, strength});
    };

    std::string_view trimmed = rstrip(text);
    bool question = ends_with(trimmed, "?");
    bool fine = std::any_of(std::begin(NO_BUT_FINE), std::end(NO_BUT_FINE), [&](const char* p) { return joined.find(p) != std::string::npos; });
    for (const char* phrase : LAUGH) add(5, word_at(phrase), "laugh", 0.8, 0.9);
    if (first) {
        for (const char* phrase : HELLO) {
            auto i = word_at(phrase);
            if (i && *i <= 1) {
                add(5, i, "wave", 0.9, 0.85);
                break;
            }
        }
    }
    for (const char* phrase : BYE) add(5, word_at(phrase), "wave", 0.8, 0.8);
    if (YES.count(lower[0]) || (fine && !question)) add(4, 0, "nod", 0.7, 0.9);
    std::optional<int> negation;
    for (size_t i = 0; i < lower.size() && !negation; ++i)
        if (NO.count(lower[i])) negation = static_cast<int>(i);
    if (negation && !fine && !question) add(4, negation, "shake", 0.55, 0.75);
    for (const char* phrase : THANKS) {
        if (auto i = word_at(phrase)) {
            add(3, i, "nod", 0.6, 0.7);
            break;
        }
    }
    for (const char* phrase : SORRY) {
        if (auto i = word_at(phrase)) {
            add(3, i, "look_down", 0.5, 0.6);
            break;
        }
    }
    for (const char* phrase : UNSURE) {
        if (auto i = word_at(phrase)) {
            std::string g = available.count("shrug") && rng.random() < 0.4 ? "shrug" : "tilt";
            add(3, i, g, 0.6, 0.6);
            break;
        }
    }
    if (question) add(2, std::max(0, static_cast<int>(lower.size()) - 1), "tilt", 0.6, 0.65);
    std::optional<int> strong;
    for (size_t i = 0; i < words.size() && !strong; ++i)
        if (STRONG.count(lower_ascii(words[i].text)) || (decode(words[i].text).size() > 1 && is_upper(words[i].text)))
            strong = static_cast<int>(i);
    if (strong) add(2, strong, "brow_flash", 0.7, 0.55);
    std::vector<int> counted;
    for (size_t i = 0; i < lower.size(); ++i)
        if (COUNTING.count(lower[i])) counted.push_back(static_cast<int>(i));
    if (counted.size() >= 2) {
        for (size_t c = 0; c < std::min<size_t>(3, counted.size()); ++c) add(1, counted[c], "nod", 0.4, 0.8);
    } else if (ends_with(trimmed, "!") && !question) {
        add(1, static_cast<int>(lower.size()) - 1, "nod", 0.45, 0.4);
    }

    // A budget: at most two movements a sentence (one if the model asked for one), one of them big, and big ones
    // only every few sentences, so the character never flails.
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.index < b.index;
    });
    size_t budget = asked.empty() ? 2 : 1;
    std::vector<std::tuple<int, std::string, float>> chosen;
    bool big = false;
    std::set<int> used;
    ++sentences_since_big;
    for (const Found& f : found) {
        if (chosen.size() >= budget || used.count(f.index)) continue;
        if (BIG.count(f.gesture)) {
            // Laughing goes with the joke, however recent the last big movement.
            if (big || (sentences_since_big < 3 && f.gesture != "laugh")) continue;
            big = true;
        }
        used.insert(f.index);
        chosen.emplace_back(std::max(0, starts[static_cast<size_t>(f.index)] - lead_for(f.gesture, strokes)), f.gesture,
                            static_cast<float>(f.strength));
    }
    if (big) sentences_since_big = 0;
    std::sort(chosen.begin(), chosen.end());
    return chosen;
}

}  // namespace lite::core
