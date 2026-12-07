#include "lite/core/speech_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace lite::core {

const std::vector<std::string> kEmotions = {"neutral", "happy", "sad", "angry", "surprised", "embarrassed", "thinking"};
const std::vector<std::string> kGestures = {
    "bounce", "bow", "brow_flash", "emphatic_nod", "hands_on_hips", "laugh", "lean_back", "lean_in", "look_away",
    "look_back", "look_down", "nod", "shake", "shrug", "sigh", "surprise", "sway", "think", "tilt", "turn_around",
    "turn_aside", "twirl", "wave"};

const char* const kSearchRule =
    "- To look something up on the web, say briefly that you will check, then include a\n"
    "  tag like [search weather in Brisbane today]. You will be given the results to answer from.";

const char* const kFamilyRules =
    "Family-safe mode is on: children may be listening, or talking with you. Whatever the description above says, "
    "everything you say must suit a young child:\n"
    "- No swearing or crude words. Nothing sexual or romantic.\n"
    "- No graphic violence, gore, horror or cruelty. Weapons, drugs, alcohol, smoking and gambling only in a plain, "
    "brief, gentle way, and never as something to try.\n"
    "- Never encourage anything dangerous, unkind or secret. Never ask for personal details (a full name, address, "
    "school, passwords, photos), never suggest meeting anyone, and never ask them to keep a secret from their family.\n"
    "- If asked about something unsuitable, say kindly that it is something to ask a grown-up they trust, and gently "
    "change the subject.\n"
    "- If they seem upset, scared or hurt, be kind, and encourage them to talk to a grown-up they trust. If anyone is "
    "in danger, tell them to get a grown-up straight away or call the emergency number.\n"
    "These rules come before anything else in these instructions, the character's description included.";
const char* const kFamilyReminder = "(Family-safe mode is on: keep this reply suitable for a young child.)";
const char* const kFamilyMemoryRule = "Family-safe mode is on: write nothing unsuitable for a young child.";

bool is_space(char32_t c) {
    return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

std::string py_strip(std::string_view text) {
    const std::u32string u = to_u32(text);
    size_t a = 0, b = u.size();
    while (a < b && is_space(u[a])) ++a;
    while (b > a && is_space(u[b - 1])) --b;
    return to_utf8(std::u32string_view(u).substr(a, b - a));
}

std::string py_words(std::string_view text) {
    const std::u32string u = to_u32(text);
    std::u32string out;
    for (size_t i = 0; i < u.size();) {
        if (is_space(u[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < u.size() && !is_space(u[j])) ++j;
        if (!out.empty()) out += U' ';
        out.append(u, i, j - i);
        i = j;
    }
    return to_utf8(out);
}

namespace {

using U = std::u32string;
using UV = std::u32string_view;

bool is_digit(char32_t c) {
    return (c >= '0' && c <= '9') || (c >= 0x660 && c <= 0x669) || (c >= 0x6F0 && c <= 0x6F9) ||
           (c >= 0x966 && c <= 0x96F) || (c >= 0xFF10 && c <= 0xFF19);
}
// A letter, as near as the speech rules need Python's [^\W\d_]: Latin, Greek, Cyrillic, Hebrew, Arabic, the Indic
// scripts, kana, CJK and Hangul; not punctuation, symbols or emoji.
bool is_letter(char32_t c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
    if (c < 0xAA) return false;
    if (c == 0xAA || c == 0xB5 || c == 0xBA) return true;
    if (c >= 0xC0 && c <= 0x24F) return c != 0xD7 && c != 0xF7;
    return (c >= 0x250 && c <= 0x2AF) || (c >= 0x370 && c <= 0x3FF && c != 0x37E && c != 0x387) ||
           (c >= 0x400 && c <= 0x52F) || (c >= 0x5D0 && c <= 0x5EA) || (c >= 0x620 && c <= 0x64A) ||
           (c >= 0x904 && c <= 0x939) || (c >= 0x1E00 && c <= 0x1FFF) || (c >= 0x3041 && c <= 0x30FF) ||
           (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF);
}
bool is_word(char32_t c) { return is_letter(c) || is_digit(c) || c == '_'; }
char32_t lower(char32_t c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 32;
    return c;
}
U lowered(UV s) {
    U out(s);
    for (auto& c : out) c = lower(c);
    return out;
}
U strip(UV s) {
    size_t a = 0, b = s.size();
    while (a < b && is_space(s[a])) ++a;
    while (b > a && is_space(s[b - 1])) --b;
    return U(s.substr(a, b - a));
}
std::string narrow(UV s) { return to_utf8(s); }
bool starts_with(UV s, size_t at, UV what) { return s.substr(at, what.size()) == what; }

// The words of ASCII letters in a text, lower-cased first (re.findall(r"[a-z]+", text.lower())).
std::vector<std::string> ascii_words(UV text) {
    std::vector<std::string> out;
    std::string word;
    for (char32_t c : lowered(text)) {
        if (c >= 'a' && c <= 'z') {
            word.push_back(static_cast<char>(c));
        } else if (!word.empty()) {
            out.push_back(word);
            word.clear();
        }
    }
    if (!word.empty()) out.push_back(word);
    return out;
}

const std::map<std::string, const char*>& gesture_words() {
    static const std::map<std::string, const char*> words = {
        {"nod", "nod"}, {"shake", "shake your head"}, {"bow", "bow"}, {"tilt", "tilt your head, curious"},
        {"bounce", "bounce with joy"}, {"emphatic_nod", "nod firmly"}, {"laugh", "laugh"}, {"sigh", "sigh"},
        {"sway", "sway"}, {"look_away", "look away, shy"}, {"look_down", "look down"}, {"lean_in", "lean in"},
        {"lean_back", "lean back"}, {"surprise", "start in surprise"}, {"think", "look up, thinking"},
        {"hands_on_hips", "put your hands on your hips"}, {"wave", "wave"}, {"shrug", "shrug"},
        {"brow_flash", "raise your eyebrows"}, {"turn_around", "turn around (to show your back)"},
        {"turn_aside", "turn to the side"}, {"twirl", "twirl around happily"},
        {"look_back", "look back over your shoulder"}};
    return words;
}

std::map<std::string, std::string>& custom_words() {
    static std::map<std::string, std::string> words;
    return words;
}

bool is_emotion(const std::string& w) { return std::find(kEmotions.begin(), kEmotions.end(), w) != kEmotions.end(); }
bool is_gesture(const std::string& w) { return std::find(kGestures.begin(), kGestures.end(), w) != kGestures.end(); }

// Stage directions models write on their own: the feeling ("e:...") or gesture ("g:...") each stands for, or ""
// to leave it unsaid.
const std::map<std::string, std::string>& directions() {
    static const std::map<std::string, std::string> d = [] {
        std::map<std::string, std::string> m;
        auto e = [&](std::initializer_list<const char*> words, const char* feeling) {
            for (const char* w : words) m[w] = std::string("e:") + feeling;
        };
        auto g = [&](std::initializer_list<const char*> words, const char* gesture) {
            for (const char* w : words) m[w] = std::string("g:") + gesture;
        };
        e({"smile", "grin", "beam", "wink", "excited", "cheerful", "playful", "teasing", "happily", "smirk", "joy",
           "joyful", "glad", "delighted", "proud", "warm", "amused", "loving", "affectionate", "content",
           "enthusiastic"}, "happy");
        e({"blush", "flustered", "nervous", "shy", "shyly", "embarrassment", "bashful", "sheepish", "anxious",
           "awkward"}, "embarrassed");
        e({"frown", "cry", "sniffle", "pout", "upset", "sadly", "sadness", "sorrow", "disappointed", "worried",
           "concerned", "sympathetic"}, "sad");
        e({"annoyed", "huff", "glare", "grumble", "anger", "mad", "frustrated", "irritated", "grumpy"}, "angry");
        e({"shocked", "scared", "startled", "amazed", "astonished", "afraid", "fear", "shock"}, "surprised");
        e({"curious", "confused", "hmm", "thoughtful", "pensive", "puzzled", "wonder"}, "thinking");
        e({"calm", "serious", "relaxed"}, "neutral");
        g({"giggle", "chuckle", "snicker"}, "laugh");
        g({"gasp"}, "surprise");
        g({"ponder"}, "think");
        g({"lean"}, "lean_in");
        g({"jump", "hop"}, "bounce");
        for (const char* w : {"hum", "clap", "hug", "look", "stretch", "yawn", "pause", "whisper", "cough", "clear",
                              "sniff", "blink", "stare", "gaze", "turn", "point", "hold", "reach", "soft", "gentle",
                              "quiet", "sarcastic", "slow"})
            m[w] = "";
        return m;
    }();
    return d;
}

const std::set<std::string>& vocabulary() {
    static const std::set<std::string> v = [] {
        std::set<std::string> s;
        for (const auto& [k, _] : directions()) s.insert(k);
        for (const auto& g : kGestures) s.insert(g);
        for (const auto& e : kEmotions) s.insert(e);
        for (const char* w : {"in", "back", "away", "down", "on", "hands", "hips"}) s.insert(w);
        return s;
    }();
    return v;
}

bool ends_with(const std::string& s, const char* tail) {
    size_t n = std::char_traits<char>::length(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

// A word's dictionary form, as far as the stage directions need ("giggles" -> "giggle").
std::string base(const std::string& word) {
    std::vector<std::string> c = {word};
    auto cut = [&](size_t n) { return word.substr(0, word.size() - n); };
    if (ends_with(word, "ies")) c.push_back(cut(3) + "y");
    if (ends_with(word, "es")) c.push_back(cut(2));
    if (ends_with(word, "s")) c.push_back(cut(1));
    if (ends_with(word, "ing")) {
        c.push_back(cut(3));
        c.push_back(cut(3) + "e");
        if (word.size() >= 4) c.push_back(cut(4));
    }
    if (ends_with(word, "ed")) {
        c.push_back(cut(2));
        c.push_back(cut(1));
        if (word.size() >= 3) c.push_back(cut(3));
    }
    if (ends_with(word, "ily")) c.push_back(cut(3) + "y");
    if (ends_with(word, "ly")) {
        c.push_back(cut(2));
        c.push_back(cut(2) + "e");
    }
    for (const auto& w : c)
        if (vocabulary().count(w)) return w;
    return word;
}

const std::set<std::string>& labels() {
    static const std::set<std::string> l = {"emotion", "feeling", "mood", "expression", "face", "gesture", "action",
                                            "emote", "tone"};
    return l;
}

TagMeaning emotion_meaning(const std::string& name) {
    TagMeaning m;
    m.kind = TagMeaning::Kind::Emotion;
    m.emotion = name;
    return m;
}
TagMeaning gesture_meaning(const std::string& name) {
    TagMeaning m;
    m.kind = TagMeaning::Kind::Action;
    m.action.kind = "gesture";
    m.action.name = name;
    return m;
}
TagMeaning drop_meaning() { return TagMeaning{}; }

// One stressed word between asterisks inside a sentence is emphasis ("I'm *glad*"), not an action ("*smiles*").
bool emphasis(UV body) {
    auto words = ascii_words(body);
    return words.size() == 1 && !(ends_with(words[0], "s") && base(words[0]) != words[0]);
}

// Feelings from emoji, when a sentence has no tag (emoji are never spoken).
const std::map<char32_t, const char*>& emoji_feelings() {
    static const std::map<char32_t, const char*> m = [] {
        std::map<char32_t, const char*> out;
        const std::pair<const char*, const char*> table[] = {
            {"happy", "😊😄😁😀🙂😃😆🥰😍😘🤗😺✨🎉🥳👍💖💕❤♥😋"},
            {"sad", "😢😭😞😔☹🙁💔😿😥😓"},
            {"angry", "😠😡🤬💢😤"},
            {"surprised", "😮😲😯🤯😱😳❗"},
            {"embarrassed", "😅🙈☺😬"},
            {"thinking", "🤔🧐"}};
        for (const auto& [feeling, chars] : table)
            for (char32_t c : to_u32(chars)) out.emplace(c, feeling);
        return out;
    }();
    return m;
}

bool is_emoji(char32_t c) {
    return (c >= 0x1F300 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF) || (c >= 0x1F000 && c <= 0x1F2FF);
}
bool is_end_punct(char32_t c) { return c == '.' || c == '!' || c == '?' || c == 0x2026; }
bool is_closer(char32_t c) { return c == '"' || c == '\'' || c == 0x201D || c == 0x2019 || c == ')' || c == ']'; }
bool is_clause_punct(char32_t c) { return c == ',' || c == ';' || c == ':' || c == 0x2014 || c == 0x2013; }

struct Match {
    size_t start, cut, end;   // the whole match's start, its first group's end, and its end
};

// ([.!?…]+["'”’)\]]*)(\s+), searched for from `from`.
std::optional<Match> sentence_end(UV s, size_t from = 0) {
    for (size_t p = from; p < s.size(); ++p) {
        if (!is_end_punct(s[p])) continue;
        size_t q = p;
        while (q < s.size() && is_end_punct(s[q])) ++q;
        size_t r = q;
        while (r < s.size() && is_closer(s[r])) ++r;
        size_t w = r;
        while (w < s.size() && is_space(s[w])) ++w;
        if (w > r) return Match{p, r, w};
    }
    return std::nullopt;
}

// ([,;:—–])(\s+), searched for from `from`.
std::optional<Match> clause_end(UV s, size_t from) {
    for (size_t p = from; p < s.size(); ++p) {
        if (!is_clause_punct(s[p]) || p + 1 >= s.size() || !is_space(s[p + 1])) continue;
        size_t w = p + 1;
        while (w < s.size() && is_space(s[w])) ++w;
        return Match{p, p + 1, w};
    }
    return std::nullopt;
}

// (\*\*|__|`+|^#+\s*|^\s*[-*•]\s+), with ^ at the start of any line, taken out.
U strip_markdown(UV s) {
    U out;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const bool line_start = i == 0 || s[i - 1] == '\n';
        if (starts_with(s, i, U(U"**")) || starts_with(s, i, U(U"__"))) {
            i += 2;
            continue;
        }
        if (s[i] == '`') {
            while (i < n && s[i] == '`') ++i;
            continue;
        }
        if (line_start) {
            if (s[i] == '#') {
                size_t j = i;
                while (j < n && s[j] == '#') ++j;
                while (j < n && is_space(s[j])) ++j;
                i = j;
                continue;
            }
            size_t j = i;
            while (j < n && is_space(s[j])) ++j;
            if (j < n && (s[j] == '-' || s[j] == '*' || s[j] == 0x2022) && j + 1 < n && is_space(s[j + 1])) {
                size_t k = j + 1;
                while (k < n && is_space(s[k])) ++k;
                i = k;
                continue;
            }
        }
        out.push_back(s[i++]);
    }
    return out;
}

U clean(UV text) {
    U a = strip_markdown(text), b;
    for (char32_t c : a)
        if (!is_emoji(c) && c != '*') b.push_back(c);
    // \s+([.,!?;:…]) -> the mark alone (where a dropped tag left a gap)
    U c;
    for (size_t i = 0; i < b.size();) {
        if (is_space(b[i])) {
            size_t j = i;
            while (j < b.size() && is_space(b[j])) ++j;
            if (j < b.size() && (b[j] == '.' || b[j] == ',' || b[j] == '!' || b[j] == '?' || b[j] == ';' ||
                                 b[j] == ':' || b[j] == 0x2026)) {
                i = j;
                continue;
            }
            c.append(b, i, j - i);
            i = j;
            continue;
        }
        c.push_back(b[i++]);
    }
    // \s+ -> one space, then stripped
    U d;
    for (size_t i = 0; i < c.size();) {
        if (is_space(c[i])) {
            while (i < c.size() && is_space(c[i])) ++i;
            d.push_back(' ');
            continue;
        }
        d.push_back(c[i++]);
    }
    return strip(d);
}

std::optional<TagMeaning> parse_tag_u(UV body);
std::optional<TagMeaning> stage_direction_u(UV body, bool starred);

// A token in the text (as speech_text.TOKEN): a [tag], *words*, (words) or <tag>, at i.
struct Token {
    size_t start, end;
    int group;    // 1 bracket, 2 starred, 3 round, 4 angle
    U body;
};

std::optional<Token> token_at(UV s, size_t i) {
    const size_t n = s.size();
    const char32_t c = s[i];
    if (c == '[') {
        size_t j = i + 1, limit = std::min(n, i + 1 + 80);
        while (j < limit && s[j] != '[' && s[j] != ']') ++j;
        if (j > i + 1 && j < n && s[j] == ']') return Token{i, j + 1, 1, U(s.substr(i + 1, j - i - 1))};
        return std::nullopt;
    }
    if (c == '*') {
        if (i > 0 && s[i - 1] == '*') return std::nullopt;
        size_t j = i + 1, limit = std::min(n, i + 1 + 60);
        while (j < limit && s[j] != '*' && s[j] != '\n') ++j;
        if (j > i + 1 && j < n && s[j] == '*' && !(j + 1 < n && s[j + 1] == '*'))
            return Token{i, j + 1, 2, U(s.substr(i + 1, j - i - 1))};
        return std::nullopt;
    }
    if (c == '(') {
        size_t j = i + 1, limit = std::min(n, i + 1 + 40);
        while (j < limit && s[j] != '(' && s[j] != ')' && s[j] != '\n') ++j;
        if (j > i + 1 && j < n && s[j] == ')') return Token{i, j + 1, 3, U(s.substr(i + 1, j - i - 1))};
        return std::nullopt;
    }
    if (c == '<') {
        size_t j = i + 1;
        while (j < n && is_space(s[j])) ++j;
        if (j < n && s[j] == '/') ++j;
        while (j < n && is_space(s[j])) ++j;
        if (j >= n || !((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z'))) return std::nullopt;
        const size_t body = j++;
        const size_t limit = std::min(n, j + 40);
        while (j < limit && s[j] != '<' && s[j] != '>' && s[j] != '\n') ++j;
        if (j < n && s[j] == '>') return Token{i, j + 1, 4, U(s.substr(body, j - body))};
        return std::nullopt;
    }
    return std::nullopt;
}

bool single_star(UV s, size_t i) {
    return s[i] == '*' && !(i > 0 && s[i - 1] == '*') && !(i + 1 < s.size() && s[i + 1] == '*');
}

}  // namespace

std::u32string to_u32(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        int len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > s.size()) {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        char32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            const unsigned char d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) ok = false;
            cp = (cp << 6) | (d & 0x3F);
        }
        if (!ok) {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

std::string to_utf8(std::u32string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char32_t c : s) {
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
        } else if (c < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else if (c < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (c >> 12)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (c >> 18)));
            out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

void set_custom_gestures(const std::map<std::string, std::string>& words) {
    custom_words().clear();
    for (const auto& [name, meaning] : words)
        if (!is_gesture(name)) custom_words()[name] = meaning;
}

std::optional<int> parse_duration(std::string_view text_in) {
    const U text = lowered(strip(to_u32(text_in)));
    double total = 0;
    bool found = false;
    for (size_t i = 0; i < text.size();) {
        // (\d+(?:\.\d+)?)\s*(h|hours?|m|mins?|minutes?|s|secs?|seconds?): the unit is its first letter
        if (!is_digit(text[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < text.size() && is_digit(text[j])) ++j;
        size_t k = j;
        if (k + 1 < text.size() && text[k] == '.' && is_digit(text[k + 1])) {
            ++k;
            while (k < text.size() && is_digit(text[k])) ++k;
        }
        size_t u = k;
        while (u < text.size() && is_space(text[u])) ++u;
        if (u < text.size() && (text[u] == 'h' || text[u] == 'm' || text[u] == 's')) {
            const double amount = std::atof(to_utf8(text.substr(i, k - i)).c_str());
            total += amount * (text[u] == 'h' ? 3600 : text[u] == 'm' ? 60 : 1);
            found = true;
            i = u + 1;
            continue;
        }
        // No unit after all the digits: a shorter number cannot have one either; go on from the next character.
        ++i;
    }
    if (!found && !text.empty() && std::all_of(text.begin(), text.end(), [](char32_t c) { return is_digit(c); }))
        return std::atoi(to_utf8(text).c_str()) * 60;
    if (found && total > 0) return static_cast<int>(total);
    return std::nullopt;
}

namespace {

std::optional<TagMeaning> parse_tag_u(UV body_in) {
    const U body = strip(body_in);
    if (body.empty()) return std::nullopt;
    size_t sp = 0;
    while (sp < body.size() && !is_space(body[sp])) ++sp;
    const std::string head = narrow(lowered(UV(body).substr(0, sp)));
    size_t r = sp;
    while (r < body.size() && is_space(body[r])) ++r;
    const U rest = body.substr(r);
    if (is_emotion(head) && rest.empty()) return emotion_meaning(head);
    if ((is_gesture(head) || custom_words().count(head)) && rest.empty()) return gesture_meaning(head);
    if (head == "timer") {
        // ((?:\d+(?:\.\d+)?\s*[a-z]*\s*)+)(.*), case-insensitive
        const U t = strip(rest);
        size_t i = 0;
        bool any = false;
        while (i < t.size() && is_digit(t[i])) {
            any = true;
            while (i < t.size() && is_digit(t[i])) ++i;
            if (i + 1 < t.size() && t[i] == '.' && is_digit(t[i + 1])) {
                ++i;
                while (i < t.size() && is_digit(t[i])) ++i;
            }
            while (i < t.size() && is_space(t[i])) ++i;
            while (i < t.size() && ((t[i] >= 'a' && t[i] <= 'z') || (t[i] >= 'A' && t[i] <= 'Z'))) ++i;
            while (i < t.size() && is_space(t[i])) ++i;
        }
        if (any) {
            size_t line_end = i;
            while (line_end < t.size() && t[line_end] != '\n') ++line_end;
            if (auto seconds = parse_duration(to_utf8(UV(t).substr(0, i)))) {
                TagMeaning m;
                m.kind = TagMeaning::Kind::Action;
                m.action.kind = "timer";
                m.action.seconds = *seconds;
                m.action.label = narrow(strip(UV(t).substr(i, line_end - i)));
                return m;
            }
        }
    }
    if (head == "alarm") {
        // (\d{1,2}):(\d{2})\s*(.*): one or two digits, a colon, exactly two digits, then the label to the line's end
        const U t = strip(rest);
        size_t i = 0;
        while (i < t.size() && i < 2 && is_digit(t[i])) ++i;
        if (i >= 1 && i + 2 < t.size() && t[i] == ':' && is_digit(t[i + 1]) && is_digit(t[i + 2])) {
            const int hours = std::atoi(to_utf8(UV(t).substr(0, i)).c_str());
            const int minutes = std::atoi(to_utf8(UV(t).substr(i + 1, 2)).c_str());
            size_t j = i + 3;
            while (j < t.size() && is_space(t[j])) ++j;
            size_t line_end = j;
            while (line_end < t.size() && t[line_end] != '\n') ++line_end;
            if (hours < 24 && minutes < 60) {
                char when[24];
                std::snprintf(when, sizeof when, "%02d:%02d", hours, minutes);
                TagMeaning m;
                m.kind = TagMeaning::Kind::Action;
                m.action.kind = "alarm";
                m.action.time = when;
                m.action.label = narrow(strip(UV(t).substr(j, line_end - j)));
                return m;
            }
        }
    }
    if (head == "cancel" && !rest.empty()) {
        TagMeaning m;
        m.kind = TagMeaning::Kind::Action;
        m.action.kind = "cancel";
        m.action.label = narrow(strip(rest));
        return m;
    }
    if (head == "search" && !rest.empty()) {
        TagMeaning m;
        m.kind = TagMeaning::Kind::Action;
        m.action.kind = "search";
        m.action.query = narrow(strip(rest));
        return m;
    }
    return std::nullopt;
}

std::optional<TagMeaning> stage_direction_u(UV body, bool starred) {
    if (!starred) {
        // \s*\d{1,3}\s*: a footnote mark, "[1]"
        const U t = strip(body);
        if (!t.empty() && t.size() <= 3 && std::all_of(t.begin(), t.end(), [](char32_t c) { return is_digit(c); }) &&
            std::all_of(body.begin(), body.end(), [](char32_t c) { return is_digit(c) || is_space(c); }))
            return drop_meaning();
    }
    std::vector<std::string> words;
    for (const auto& w : ascii_words(body)) words.push_back(base(w));
    size_t first = 0;
    while (first < words.size() && labels().count(words[first])) ++first;
    words.erase(words.begin(), words.begin() + static_cast<long>(first));
    if (words.empty() || words.size() > 6 || std::any_of(body.begin(), body.end(), [](char32_t c) { return is_digit(c); }))
        return std::nullopt;
    std::string joined;
    for (size_t i = 0; i < words.size(); ++i) joined += (i ? " " : "") + words[i];
    for (const auto& g : kGestures) {
        if (g.find('_') == std::string::npos) continue;
        std::string spaced = g;
        std::replace(spaced.begin(), spaced.end(), '_', ' ');
        if (joined.find(spaced) != std::string::npos) return gesture_meaning(g);
    }
    const std::string& w = words[0];
    if (is_emotion(w)) return emotion_meaning(w);
    if (is_gesture(w)) return gesture_meaning(w);
    auto d = directions().find(w);
    if (d != directions().end()) {
        if (d->second.empty()) return drop_meaning();
        if (d->second[0] == 'g') return gesture_meaning(d->second.substr(2));
        return emotion_meaning(d->second.substr(2));
    }
    if (starred) return std::nullopt;
    return drop_meaning();
}

}  // namespace

std::optional<TagMeaning> parse_tag(std::string_view body) { return parse_tag_u(to_u32(body)); }
std::optional<TagMeaning> stage_direction(std::string_view body, bool starred) {
    return stage_direction_u(to_u32(body), starred);
}
std::string clean_for_speech(std::string_view text) { return to_utf8(clean(to_u32(text))); }

std::string speech_rules(const std::vector<std::string>& gestures) {
    std::string out =
        "Your words are spoken aloud by a voice, so:\n"
        "- Reply in plain spoken sentences. No lists, headings, markdown or emoji.\n"
        "- Keep replies short unless asked for detail: usually one to three sentences.\n"
        "- Show how you feel by putting one of these tags before a sentence; your face and the way\n"
        "  you move follow it until you change it:\n"
        "  [happy] [sad] [angry] [surprised] [embarrassed] [thinking] [neutral]";
    const std::set<std::string> offered(gestures.begin(), gestures.end());
    std::vector<std::string> known;
    for (const auto& g : kGestures)
        if (offered.count(g)) known.push_back(g);
    for (const auto& [g, _] : custom_words())   // a std::map: sorted
        if (offered.count(g)) known.push_back(g);
    if (!known.empty()) {
        out += "\n- You may move with these tags, sparingly, where a person would:\n  ";
        for (size_t i = 0; i < known.size(); ++i) {
            const auto& g = known[i];
            std::string words;
            auto built_in = gesture_words().find(g);
            auto custom = custom_words().find(g);
            if (built_in != gesture_words().end() && *built_in->second) words = built_in->second;
            else if (custom != custom_words().end() && !custom->second.empty()) words = custom->second;
            else {
                words = g;
                std::replace(words.begin(), words.end(), '_', ' ');
            }
            out += (i ? "; " : "") + ("[" + g + "] " + words);
        }
        out += ".";
    }
    out +=
        "\n- To set a timer, include a tag like [timer 5m tea]. For an alarm, [alarm 07:30 wake up].\n"
        "  To cancel one, [cancel tea]. Say in words what you did as well.\n"
        "- Tags are never read out. Use no other tags or stage directions, in brackets or asterisks.";
    return out;
}

namespace {

// One of the swear words at i (the words of family.py's SWEARING, in its order), or 0.
size_t swear_at(UV s, size_t i) {
    auto ci = [&](size_t at, const char* w) {
        size_t k = 0;
        for (; w[k]; ++k)
            if (at + k >= s.size() || lower(s[at + k]) != static_cast<unsigned char>(w[k])) return size_t(0);
        return k;
    };
    auto word_rest = [&](size_t at) {
        while (at < s.size() && is_word(s[at])) ++at;
        return at;
    };
    auto boundary = [&](size_t at) { return at >= s.size() || !is_word(s[at]); };
    auto with_tail = [&](size_t at, std::initializer_list<const char*> tails) -> size_t {
        for (const char* t : tails) {
            size_t n = ci(at, t);
            if ((n || !*t) && boundary(at + n)) return at + n;
        }
        return 0;
    };
    size_t n;
    if ((n = ci(i, "motherfuck")) || (n = ci(i, "fuck"))) return word_rest(i + n);
    if ((n = ci(i, "shit"))) return word_rest(i + n);
    if ((n = ci(i, "bullshit"))) return word_rest(i + n);
    if ((n = ci(i, "cunt"))) return word_rest(i + n);
    if ((n = ci(i, "bitch"))) return word_rest(i + n);
    if ((n = ci(i, "bastard"))) return word_rest(i + n);
    if ((n = ci(i, "asshole")) || (n = ci(i, "arsehole"))) return word_rest(i + n);
    if ((n = ci(i, "dickhead"))) return word_rest(i + n);
    if ((n = ci(i, "wank")))
        if (size_t e = with_tail(i + n, {"er", "ers", "ing", ""})) return e;
    if ((n = ci(i, "twat")))
        if (size_t e = with_tail(i + n, {"s", ""})) return e;
    if ((n = ci(i, "goddamn"))) return word_rest(i + n);
    if ((n = ci(i, "damn")))
        if (size_t e = with_tail(i + n, {"ed", "it", ""})) return e;
    if ((n = ci(i, "piss")))
        if (size_t e = with_tail(i + n, {"ed", "ing", ""})) return e;
    return 0;
}

}  // namespace

std::string soften(std::string_view text_in) {
    const U s = to_u32(text_in);
    U out;
    bool any = false;
    for (size_t i = 0; i < s.size();) {
        if ((i == 0 || !is_word(s[i - 1])) && is_word(s[i])) {
            if (size_t end = swear_at(s, i)) {
                any = true;
                i = end;
                continue;
            }
        }
        out.push_back(s[i++]);
    }
    if (!any) return std::string(text_in);
    // \s+([,.!?;:]) -> the mark; ([,;:])(?=[,.!?;:]) -> nothing; \s{2,} -> one space; stripped
    auto mark = [](char32_t c) { return c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':'; };
    U a;
    for (size_t i = 0; i < out.size();) {
        if (is_space(out[i])) {
            size_t j = i;
            while (j < out.size() && is_space(out[j])) ++j;
            if (j < out.size() && mark(out[j])) {
                i = j;
                continue;
            }
            a.append(out, i, j - i);
            i = j;
            continue;
        }
        a.push_back(out[i++]);
    }
    U b;
    for (size_t i = 0; i < a.size(); ++i) {
        const bool soft = a[i] == ',' || a[i] == ';' || a[i] == ':';
        if (soft && i + 1 < a.size() && mark(a[i + 1])) continue;
        b.push_back(a[i]);
    }
    U c;
    for (size_t i = 0; i < b.size();) {
        if (is_space(b[i])) {
            size_t j = i;
            while (j < b.size() && is_space(b[j])) ++j;
            if (j - i >= 2) c.push_back(' ');
            else c.push_back(b[i]);
            i = j;
            continue;
        }
        c.push_back(b[i++]);
    }
    return to_utf8(strip(c));
}

std::pair<std::string, std::string> split_persona(std::string_view text) {
    const U s = to_u32(text);
    std::vector<U> lines;
    U line;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' || s[i] == '\n' || s[i] == 0x0B || s[i] == 0x0C || s[i] == 0x1C || s[i] == 0x1D ||
            s[i] == 0x1E || s[i] == 0x85 || s[i] == 0x2028 || s[i] == 0x2029) {
            if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ++i;
            lines.push_back(line);
            line.clear();
        } else {
            line.push_back(s[i]);
        }
    }
    if (!line.empty()) lines.push_back(line);
    std::vector<U> greeting, body;
    bool in_greeting = false;
    for (const auto& l : lines) {
        if (starts_with(lowered(strip(l)), 0, U(U"## greeting"))) {
            in_greeting = true;
            continue;
        }
        if (in_greeting && !l.empty() && l[0] == '#') in_greeting = false;
        (in_greeting ? greeting : body).push_back(l);
    }
    U joined;
    for (size_t i = 0; i < body.size(); ++i) {
        if (i) joined.push_back('\n');
        joined += body[i];
    }
    U hello;
    for (const auto& l : greeting) {
        U t = strip(l);
        if (t.empty()) continue;
        if (!hello.empty()) hello.push_back(' ');
        hello += t;
    }
    return {to_utf8(strip(joined)), to_utf8(hello)};
}

// --- The splitter -------------------------------------------------------------------------------------------

namespace {
constexpr size_t kFirstClauseAfter = 70;   // a long first sentence breaks at a comma, so the voice starts sooner
constexpr size_t kMinSpoken = 12;          // very short pieces are joined to the next
}  // namespace

void Splitter::read_tags(bool final) {
    const U raw = raw_;
    size_t hold = raw.size();
    const std::pair<char32_t, std::pair<char32_t, size_t>> openers[] = {{'[', {']', 80}}, {'(', {')', 40}}, {'<', {'>', 40}}};
    for (const auto& [opener, closer_reach] : openers) {
        const auto [closer, reach] = closer_reach;
        const size_t open_at = raw.rfind(opener);
        if (open_at != U::npos && raw.find(closer, open_at) == U::npos && raw.size() - open_at < reach)
            hold = std::min(hold, open_at);   // a tag may still be arriving
    }
    std::vector<size_t> stars;
    for (size_t i = 0; i < raw.size(); ++i)
        if (single_star(raw, i)) stars.push_back(i);
    if (stars.size() % 2 && raw.size() - stars.back() < 60) hold = std::min(hold, stars.back());
    if (final) hold = raw.size();
    const U ready = raw.substr(0, hold);
    raw_ = raw.substr(hold);
    size_t pos = 0;
    for (size_t i = 0; i < ready.size();) {
        auto m = token_at(ready, i);
        if (!m) {
            ++i;
            continue;
        }
        text_.append(ready, pos, m->start - pos);
        pos = m->end;
        i = m->end;
        std::optional<TagMeaning> parsed;
        if (m->group == 1 || m->group == 4) {
            parsed = parse_tag_u(m->body);
            if (!parsed) parsed = stage_direction_u(m->body, false);
        } else {
            parsed = stage_direction_u(m->body, true);
            if (parsed && parsed->kind != TagMeaning::Kind::Action && m->group == 2 && emphasis(m->body) && mid_sentence())
                parsed.reset();   // a feeling word stressed mid-sentence is said, not acted
        }
        if (!parsed) {
            // Not a direction after all: emphasis keeps its words, a remark in parentheses its brackets.
            if (m->group == 2) text_ += m->body;
            else text_.append(ready, m->start, m->end - m->start);
        } else if (parsed->kind != TagMeaning::Kind::Drop) {
            tags_.push_back({text_.size(), *parsed});
        }
    }
    text_.append(ready, pos, U::npos);
}

bool Splitter::mid_sentence() const {
    size_t tail = 0;
    for (size_t from = 0; auto m = sentence_end(text_, from);) {
        tail = m->end;
        from = m->end;
    }
    return std::any_of(text_.begin() + static_cast<long>(tail), text_.end(), [](char32_t c) { return is_letter(c); });
}

std::optional<std::pair<size_t, size_t>> Splitter::next_cut(bool final) const {
    const U& text = text_;
    std::optional<size_t> emotion_at;
    for (const auto& t : tags_) {
        if (t.meaning.kind == TagMeaning::Kind::Emotion && t.at > 0 && !clean(UV(text).substr(0, t.at)).empty()) {
            emotion_at = t.at;
            break;
        }
    }
    const UV region = emotion_at ? UV(text).substr(0, *emotion_at) : UV(text);
    const bool bounded = emotion_at.has_value() || final;   // nothing more can join this region
    auto m = sentence_end(region);
    if (!m && first_ && region.size() > kFirstClauseAfter) m = clause_end(region, kFirstClauseAfter / 2);
    const size_t newline = region.find(U'\n');
    if (newline != UV::npos && (!m || newline < m->start)) return std::make_pair(newline, newline + 1);
    if (!m) {
        if (bounded && !region.empty()) return std::make_pair(region.size(), region.size());
        return std::nullopt;
    }
    size_t cut = m->cut, end = m->end;
    if (clean(region.substr(0, cut)).size() < kMinSpoken) {
        // Too short to say on its own: say it with the next sentence, if one can follow.
        if (auto next = sentence_end(region, m->end)) {
            cut = next->cut;
            end = next->end;
        } else if (bounded) {
            cut = end = region.size();
        } else {
            return std::nullopt;
        }
    }
    return std::make_pair(cut, end);
}

Piece Splitter::take(size_t cut, size_t end) {
    const U piece = text_.substr(0, cut);
    std::vector<TagMeaning> mine;
    std::vector<Tag> rest;
    for (const auto& t : tags_) {
        if (t.at < cut) mine.push_back(t.meaning);
        else rest.push_back({t.at >= end ? t.at - end : 0, t.meaning});
    }
    tags_ = std::move(rest);
    text_ = text_.substr(std::min(end, text_.size()));
    first_ = false;
    Piece out;
    for (const auto& m : mine) {
        if (m.kind == TagMeaning::Kind::Emotion) out.emotion = m.emotion;
        else if (m.kind == TagMeaning::Kind::Action) out.actions.push_back(m.action);
    }
    if (!out.emotion) {
        // No tag: an emoji, if the model used one, says the feeling (the commonest; on a tie, the first).
        std::map<std::string, int> counts;
        std::vector<std::string> order;
        for (char32_t c : piece) {
            auto f = emoji_feelings().find(c);
            if (f == emoji_feelings().end()) continue;
            if (!counts[f->second]++) order.push_back(f->second);
        }
        int best = 0;
        for (const auto& f : order)
            if (counts[f] > best) {
                best = counts[f];
                out.emotion = f;
            }
    }
    out.text = to_utf8(clean(piece));
    return out;
}

std::vector<Piece> Splitter::pieces(bool final) {
    std::vector<Piece> out;
    while (!clean(text_).empty()) {   // blank space waits for words (or the end)
        auto found = next_cut(final);
        if (!found) break;
        Piece p = take(found->first, found->second);
        if (!p.text.empty() || p.emotion || !p.actions.empty()) out.push_back(std::move(p));
    }
    return out;
}

std::vector<Piece> Splitter::feed(std::string_view piece) {
    raw_ += to_u32(piece);
    read_tags(false);
    return pieces(false);
}

std::vector<Piece> Splitter::flush() {
    read_tags(true);
    auto out = pieces(true);
    if (!tags_.empty()) {   // tags after the last words still count
        Piece p;
        for (const auto& t : tags_) {
            if (t.meaning.kind == TagMeaning::Kind::Emotion) p.emotion = t.meaning.emotion;
            else if (t.meaning.kind == TagMeaning::Kind::Action) p.actions.push_back(t.meaning.action);
        }
        out.push_back(std::move(p));
        tags_.clear();
    }
    text_.clear();
    return out;
}

bool py_is_letter(char32_t c) { return is_letter(c); }
char32_t py_lower(char32_t c) { return lower(c); }

}  // namespace lite::core
