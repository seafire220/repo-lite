#include "lite/core/memory.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>

#include "lite/core/files.hpp"
#include "lite/core/speech_text.hpp"

namespace lite::core {

// ----- days

namespace {

int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

std::tm local(double t) {
    const std::time_t s = static_cast<std::time_t>(std::floor(t));
    std::tm tm{};
    localtime_r(&s, &tm);
    return tm;
}

const char* const kDays[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
const char* const kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                               "July",    "August",   "September", "October", "November", "December"};

// Python's round(): halves to even.
int64_t round_even(double x) { return static_cast<int64_t>(std::nearbyint(x)); }

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char buffer[512];
    va_list args;
    va_start(args, f);
    const int n = std::vsnprintf(buffer, sizeof buffer, f, args);
    va_end(args);
    if (n < static_cast<int>(sizeof buffer)) return std::string(buffer, static_cast<size_t>(std::max(0, n)));
    std::string big(static_cast<size_t>(n) + 1, '\0');
    va_start(args, f);
    std::vsnprintf(big.data(), big.size(), f, args);
    va_end(args);
    big.pop_back();
    return big;
}

}  // namespace

Date Date::of(double t) {
    const std::tm tm = local(t);
    return {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday};
}

int64_t Date::serial() const {
    return days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
}

Date Date::from_serial(int64_t z) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t y = static_cast<int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    return {static_cast<int>(y + (m <= 2)), static_cast<int>(m), static_cast<int>(d)};
}

std::optional<Date> Date::parse(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return std::nullopt;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (s[i] < '0' || s[i] > '9') return std::nullopt;
    auto num = [&](size_t at, size_t n) {
        int v = 0;
        for (size_t i = 0; i < n; ++i) v = v * 10 + (s[at + i] - '0');
        return v;
    };
    Date d{num(0, 4), num(5, 2), num(8, 2)};
    if (d.year < 1 || d.month < 1 || d.month > 12 || d.day < 1) return std::nullopt;
    if (from_serial(d.serial()) != d) return std::nullopt;   // 30 February and the like
    return d;
}

std::string Date::iso() const { return fmt("%04d-%02d-%02d", year, month, day); }

int Date::weekday() const {
    // 1970-01-01 was a Thursday (3, counting Monday as 0).
    return static_cast<int>(((serial() % 7) + 7 + 3) % 7);
}

double Date::midnight() const {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_isdst = -1;
    return static_cast<double>(std::mktime(&tm));
}

namespace memory {

const std::vector<std::string> kCategories = {"about them",          "their people",     "likes and dislikes",
                                              "work and study",      "plans and events", "health and wellbeing",
                                              "our relationship",    "about me",         "other"};

namespace {

using U = std::u32string;

const std::set<std::string>& stopwords() {
    static const std::set<std::string> all = [] {
        const char* text =
            "a about after again all also am an and any are as at be because been before being but by can "
            "could did do does doing don't for from had has have having he her here hers him his how i i'm if in into is it it's "
            "its just know like me more most my no not now of off oh ok okay on once only or other our out over really said say "
            "she so some such than that that's the their them then there these they this those through to too up us very was we "
            "were what when where which while who why will with would yeah yes you you're your yours "
            "remember remembered tell told talk talks talked talking think thought thing things something anything want wanted "
            "going gonna got get make made let well sure maybe mean right good great nice much many lot little bit kind sort way "
            "day time last first back still even ever never always sometimes person character conversation "
            "hello hi hey hiya bye goodbye thanks thank please sorry guess morning mornings afternoon evening night tonight "
            "today tomorrow yesterday weekend week love loves loved loving hate hates hated enjoy enjoys enjoyed favourite "
            "favorite prefer prefers preferred";
        std::set<std::string> out;
        std::string w;
        for (const char* p = text;; ++p) {
            if (*p == ' ' || *p == '\0') {
                if (!w.empty()) out.insert(w);
                w.clear();
                if (!*p) break;
            } else {
                w += *p;
            }
        }
        return out;
    }();
    return all;
}

size_t length(std::string_view s) { return to_u32(s).size(); }

std::string prefix(std::string_view s, size_t n) {
    const U u = to_u32(s);
    return u.size() <= n ? std::string(s) : to_utf8(std::u32string_view(u).substr(0, n));
}

U lowered(std::string_view s) {
    U u = to_u32(s);
    for (auto& c : u) c = py_lower(c);
    return u;
}

bool word_char(char32_t c) { return py_is_letter(c) || (c >= '0' && c <= '9') || c == '_'; }

// str.strip(chars)
std::string strip_chars(std::string_view s, std::u32string_view chars) {
    U u = to_u32(s);
    size_t a = 0, b = u.size();
    while (a < b && chars.find(u[a]) != U::npos) ++a;
    while (b > a && chars.find(u[b - 1]) != U::npos) --b;
    return to_utf8(std::u32string_view(u).substr(a, b - a));
}

std::string lower_text(std::string_view s) { return to_utf8(lowered(s)); }

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

}  // namespace

std::vector<std::string> words(std::string_view text) {
    U u = lowered(text);
    for (auto& c : u)
        if (c == U'’') c = U'\'';
    std::vector<std::string> out;
    for (size_t i = 0; i < u.size();) {
        // [^\W\d_] then ([^\W\d_]|')*
        if (!py_is_letter(u[i])) {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < u.size() && (py_is_letter(u[j]) || u[j] == U'\'')) ++j;
        U w = u.substr(i, j - i);
        i = j;
        while (!w.empty() && w.front() == U'\'') w.erase(w.begin());
        while (!w.empty() && w.back() == U'\'') w.pop_back();
        if (w.size() >= 2 && w.substr(w.size() - 2) == U"'s") w.resize(w.size() - 2);
        const std::string s = to_utf8(w);
        if (stopwords().count(s) || w.size() < 3) continue;
        out.push_back(stem(s));
    }
    return out;
}

std::string stem(std::string_view word) {
    U w = to_u32(word);
    static const std::pair<const char32_t*, const char32_t*> kSuffixes[] = {
        {U"ies", U"y"}, {U"ing", U""}, {U"ed", U""}, {U"es", U""}, {U"s", U""}};
    auto ends = [&](const U& s, std::u32string_view p) {
        return s.size() >= p.size() && std::u32string_view(s).substr(s.size() - p.size()) == p;
    };
    for (const auto& [suffix_p, keep_p] : kSuffixes) {
        const std::u32string_view suffix(suffix_p), keep(keep_p);
        if (!(ends(w, suffix) && w.size() >= suffix.size() + 3)) continue;
        if (suffix == U"es") {
            const U base = w.substr(0, w.size() - 2);
            if (!(ends(base, U"s") || ends(base, U"x") || ends(base, U"z") || ends(base, U"ch") || ends(base, U"sh")))
                continue;   // "bakes": only the "s" goes
        }
        if (suffix == U"s" && ends(w, U"ss")) break;
        w = w.substr(0, w.size() - suffix.size()) + U(keep);
        if ((suffix == U"ing" || suffix == U"ed") && w.size() > 3 && w.back() == w[w.size() - 2] &&
            std::u32string_view(U"lsz").find(w.back()) == std::u32string_view::npos)
            w.pop_back();   // "running" -> "run", but "falling" -> "fall"
        break;
    }
    if (ends(w, U"y") && w.size() > 3) w.back() = U'i';
    else if (ends(w, U"e") && w.size() > 3) w.pop_back();
    return to_utf8(w);
}

std::string when(double t, double now) {
    const Date day = Date::of(t);
    const int64_t days = Date::of(now).serial() - day.serial();
    if (days <= 0) return "today";
    if (days == 1) return "yesterday";
    if (days < 7) return fmt("%lld days ago", static_cast<long long>(days));
    return fmt("%d %s %d", day.day, kMonths[day.month - 1], day.year);
}

std::string part_of_day(double t) {
    const int h = local(t).tm_hour;
    return 5 <= h && h < 12 ? "morning" : 12 <= h && h < 17 ? "afternoon" : 17 <= h && h < 22 ? "evening" : "night";
}

Date talk_day(double t) {
    const std::tm tm = local(t);
    const Date day{tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday};
    return tm.tm_hour < kNewDayHour ? day.plus(-1) : day;
}

std::string ago(double seconds) {
    seconds = std::max(0.0, seconds);
    if (seconds < 90) return "just now";
    if (seconds < 3600) return fmt("%lld minutes ago", static_cast<long long>(round_even(seconds / 60)));
    if (seconds < 2 * 86400) {
        const int64_t hours = round_even(seconds / 3600);
        return fmt("%lld hour%s ago", static_cast<long long>(hours), hours == 1 ? "" : "s");
    }
    return fmt("%lld days ago", static_cast<long long>(round_even(seconds / 86400)));
}

std::string said_when(double t, double now) {
    const double gap = std::max(0.0, now - t);
    if (gap < 3600) return ago(gap);
    const std::string part = part_of_day(t);
    const int64_t days = talk_day(now).serial() - talk_day(t).serial();
    if (days <= 0) return (part == "night" ? std::string("earlier tonight") : "this " + part) + " (" + ago(gap) + ")";
    if (days == 1) return part == "night" ? std::string("last night") : "yesterday " + part;
    const Date stamp = Date::of(t);
    if (days < 7)
        return fmt("on %s %s (%lld days ago)", kDays[stamp.weekday()], part.c_str(), static_cast<long long>(days));
    std::string ago_text;
    if (days < 60) {
        const int64_t weeks = round_even(static_cast<double>(days) / 7);
        ago_text = fmt("%lld week%s ago", static_cast<long long>(weeks), weeks == 1 ? "" : "s");
    } else if (days < 365) {
        ago_text = fmt("%lld months ago", static_cast<long long>(round_even(static_cast<double>(days) / 30.4)));
    } else {
        ago_text = days < 730 ? "over a year ago" : fmt("%lld years ago", static_cast<long long>(days / 365));
    }
    return fmt("on %d %s %d (%s)", stamp.day, kMonths[stamp.month - 1], stamp.year, ago_text.c_str());
}

std::string date_words(std::string_view iso, double now) {
    const auto day = Date::parse(iso);
    if (!day) return "";
    const int64_t days = day->serial() - Date::of(now).serial();
    std::string near;
    if (days == 0) near = "today";
    else if (days == 1) near = "tomorrow";
    else if (days == -1) near = "yesterday";
    else if (0 < days && days < 14) near = fmt("in %lld days", static_cast<long long>(days));
    else if (-14 < days && days < 0) near = fmt("%lld days ago", static_cast<long long>(-days));
    return fmt("%s %d %s %d%s", kDays[day->weekday()], day->day, kMonths[day->month - 1], day->year,
               near.empty() ? "" : (", " + near).c_str());
}

std::string clean(std::string_view text, size_t limit) { return prefix(py_words(text), limit); }

std::string fit(std::vector<std::pair<std::string, std::string>> parts, int room) {
    auto joined = [&] {
        std::string text;
        for (const auto& [name, body] : parts) {
            if (body.empty()) continue;
            if (!text.empty()) text += "\n\n";
            text += body;
        }
        return text;
    };
    std::string text = joined();
    const size_t limit = static_cast<size_t>(std::max(room, 0));
    for (const char* kind : {"older", "follow", "memories", "last", "now", "notes"}) {
        if (length(text) <= limit) break;
        if (std::string_view(kind) == "memories") {
            // Shorten the memories (the earliest learnt go first) rather than drop them all.
            for (auto& [name, body] : parts) {
                if (name != "memories") continue;
                std::vector<std::string> lines;
                for (size_t at = 0;;) {
                    const size_t nl = body.find('\n', at);
                    lines.push_back(body.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
                    if (nl == std::string::npos) break;
                    at = nl + 1;
                }
                while (length(text) > limit && lines.size() > 2) {
                    lines.erase(lines.begin() + 1);
                    std::string b;
                    for (size_t i = 0; i < lines.size(); ++i) b += (i ? "\n" : "") + lines[i];
                    body = b;
                    text = joined();
                }
            }
            continue;
        }
        std::erase_if(parts, [&](const auto& p) { return p.first == kind; });
        text = joined();
    }
    return length(text) > limit ? prefix(text, limit) : text;
}

std::string strip_label(std::string_view raw) {
    // re.sub(r"^\s*(\*\*|#+\s*)?(summary|diary entry|entry|updated summary)\s*[:*]*\s*", "", text, flags=re.I)
    U u = to_u32(py_strip(raw));
    const U low = lowered(to_utf8(u));
    size_t i = 0;
    while (i < u.size() && is_space(u[i])) ++i;
    size_t j = i;
    if (low.compare(j, 2, U"**") == 0) {
        j += 2;
    } else if (j < low.size() && low[j] == U'#') {
        while (j < low.size() && low[j] == U'#') ++j;
        while (j < low.size() && is_space(low[j])) ++j;
    }
    // The longest label that matches at j (Python tries them in order: "summary", "diary entry", "entry", "updated
    // summary"; none is a prefix of another that comes later, so order does not change which matches).
    size_t label = 0;
    for (std::u32string_view l : {U"summary", U"diary entry", U"entry", U"updated summary"}) {
        if (low.compare(j, l.size(), l) == 0) {
            label = l.size();
            break;
        }
    }
    if (label == 0 && j != i) {
        // The optional group cannot be taken without a label after it: try with nothing before the label.
        j = i;
        for (std::u32string_view l : {U"summary", U"diary entry", U"entry", U"updated summary"}) {
            if (low.compare(j, l.size(), l) == 0) {
                label = l.size();
                break;
            }
        }
    }
    if (label > 0) {
        size_t k = j + label;
        while (k < u.size() && is_space(u[k])) ++k;
        while (k < u.size() && (u[k] == U':' || u[k] == U'*')) ++k;
        while (k < u.size() && is_space(u[k])) ++k;
        u = u.substr(k);
    }
    std::string text = py_strip(to_utf8(u));
    text = strip_chars(text, U"*");
    return py_strip(text);
}

bool is_goodbye(std::string_view text) {
    static const std::vector<std::u32string> kPhrases = [] {
        std::vector<std::u32string> out = {U"goodbye", U"good bye", U"bye", U"goodnight", U"good night",
                                           U"night night", U"see you", U"see ya", U"catch you later", U"gotta go",
                                           U"got to go", U"i'm off", U"i am off", U"i have to go", U"i need to go",
                                           U"sleep well", U"sweet dreams"};
        for (const char32_t* when_ : {U"later", U"soon", U"tomorrow"}) {
            out.push_back(U"talk " + std::u32string(when_));
            out.push_back(U"talk to you " + std::u32string(when_));
        }
        return out;
    }();
    const U low = lowered(text);
    for (const auto& phrase : kPhrases) {
        for (size_t at = low.find(phrase); at != U::npos; at = low.find(phrase, at + 1)) {
            const bool before = at == 0 || !word_char(low[at - 1]);
            const size_t end = at + phrase.size();
            const bool after = end == low.size() || !word_char(low[end]);
            if (before && after) return true;
        }
    }
    return false;
}

Index::Index(const std::vector<std::string>& texts) {
    for (const auto& t : texts) {
        const auto w = words(t);
        docs_.emplace_back(w.begin(), w.end());
        for (const auto& word : docs_.back()) ++counts_[word];
    }
}

std::vector<std::pair<double, size_t>> Index::scores(std::string_view question) const {
    const auto q = words(question);
    const std::set<std::string> asked(q.begin(), q.end());
    const double n = static_cast<double>(docs_.size());
    std::vector<std::pair<double, size_t>> out;
    for (size_t i = 0; i < docs_.size(); ++i) {
        double score = 0;
        bool shared = false;
        for (const auto& w : asked) {
            if (!docs_[i].count(w)) continue;
            shared = true;
            score += std::log(1 + n / counts_.at(w));
        }
        if (shared) out.emplace_back(score, i);
    }
    return out;
}

// ----- reading the model's answer about a conversation

namespace {

const std::u32string kSeparators = U" |:-–—";

bool valid_date(std::string_view text) { return Date::parse(text).has_value(); }

bool is_iso_shape(std::string_view s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

// The words of a text, lower-cased (\w runs), with where they are.
struct Token {
    std::string text;
    size_t start, end;   // code points
};
std::vector<Token> tokens(const U& low) {
    std::vector<Token> out;
    for (size_t i = 0; i < low.size();) {
        if (!word_char(low[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < low.size() && word_char(low[j])) ++j;
        out.push_back({to_utf8(std::u32string_view(low).substr(i, j - i)), i, j});
        i = j;
    }
    return out;
}

bool any_word(const std::vector<Token>& ts, const std::function<bool(const std::string&)>& match) {
    return std::any_of(ts.begin(), ts.end(), [&](const Token& t) { return match(t.text); });
}

bool two_words(const U& low, const std::vector<Token>& ts, std::string_view a, std::string_view b) {
    for (size_t k = 0; k + 1 < ts.size(); ++k)
        if (ts[k].text == a && ts[k + 1].text == b && ts[k + 1].start == ts[k].end + 1 && low[ts[k].end] == U' ')
            return true;
    return false;
}

bool one_of(const std::string& w, std::initializer_list<const char*> list) {
    for (const char* x : list)
        if (w == x) return true;
    return false;
}

bool prefixed(const std::string& w, std::string_view p, bool more) {
    return starts_with(w, p) && (!more || w.size() > p.size());
}

// GUESSES, as Python's regular expressions match them.
bool guess_matches(size_t which, const std::string& text_low) {
    const U low = to_u32(text_low);
    const auto ts = tokens(low);
    switch (which) {
        case 0: {   // ^(i|i'm|i am|my)\b
            if (ts.empty() || ts[0].start != 0) return false;
            return ts[0].text == "i" || ts[0].text == "my";
        }
        case 1:   // their people
            return any_word(ts, [](const std::string& w) {
                return one_of(w, {"sister", "brother", "mum", "mom", "mother", "dad", "father", "parent", "parents",
                                  "wife", "husband", "partner", "girlfriend", "boyfriend", "friend", "friends", "son",
                                  "daughter", "kids", "children", "cousin", "aunt", "uncle", "boss", "colleague",
                                  "family", "neighbor", "neighbour"}) ||
                       prefixed(w, "grand", true);
            });
        case 2:   // about them
            return any_word(ts, [](const std::string& w) {
                       return one_of(w, {"name", "called", "birthday", "born", "live", "lives", "lived", "from", "age"});
                   }) ||
                   two_words(low, ts, "years", "old");
        case 3:   // work and study
            return any_word(ts, [](const std::string& w) {
                return one_of(w, {"job", "school", "college", "exam", "course", "office", "career", "degree"}) ||
                       prefixed(w, "work", false) || prefixed(w, "study", false) || prefixed(w, "universit", true);
            });
        case 4:   // health and wellbeing
            return any_word(ts, [](const std::string& w) {
                return one_of(w, {"sick", "ill", "doctor", "anxious", "anxiety", "diet", "vegetarian", "vegan",
                                  "exercise", "nervous", "tired"}) ||
                       prefixed(w, "health", false) || prefixed(w, "sleep", false) || prefixed(w, "stress", false) ||
                       prefixed(w, "allerg", true);
            });
        default:   // likes and dislikes
            return any_word(ts, [](const std::string& w) {
                       return one_of(w, {"like", "likes", "liked", "love", "loves", "loved", "favorite", "favourite",
                                         "hate", "hates", "hated", "dislike", "dislikes", "disliked"}) ||
                              prefixed(w, "enjoy", false) || prefixed(w, "prefer", false);
                   }) ||
                   two_words(low, ts, "fan", "of");
    }
}

const char* const kGuessCategories[] = {"about me",       "their people",         "about them",
                                        "work and study", "health and wellbeing", "likes and dislikes"};

std::optional<std::string> category_of(std::string_view field) {
    const std::string low = strip_chars(lower_text(field), U" []().:");
    for (const auto& c : kCategories)
        if (low == c) return c;
    static const std::map<std::string, std::string> kWords = {
        {"likes", "likes and dislikes"}, {"dislikes", "likes and dislikes"}, {"people", "their people"},
        {"plans", "plans and events"},   {"events", "plans and events"},     {"health", "health and wellbeing"},
        {"wellbeing", "health and wellbeing"}, {"work", "work and study"},   {"study", "work and study"},
        {"relationship", "our relationship"},  {"me", "about me"},           {"them", "about them"}};
    if (auto it = kWords.find(low); it != kWords.end()) return it->second;
    size_t count = 0;
    for (size_t i = 0; i < low.size();) {   // len(low.split()) <= 4
        while (i < low.size() && low[i] == ' ') ++i;
        if (i >= low.size()) break;
        ++count;
        while (i < low.size() && low[i] != ' ') ++i;
    }
    if (count <= 4 && length(low) >= 4) {
        for (const auto& c : kCategories)
            if (c.find(low) != std::string::npos || low.find(c) != std::string::npos) return c;
    }
    return std::nullopt;
}

std::string drop_category(const std::string& text) {
    const std::string low = lower_text(text);
    std::vector<std::string> sorted = kCategories;
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
    for (const auto& c : sorted) {
        if (starts_with(low, "[" + c + "]")) return strip_chars(text.substr(c.size() + 2), kSeparators);
        if (starts_with(low, c) && low.size() > c.size() && (low[c.size()] == '|' || low[c.size()] == ':' || low[c.size()] == ']'))
            return strip_chars(text.substr(c.size() + 1), kSeparators);
    }
    return text;
}

// A memory's text without a date or dash put after it, and that date.
std::pair<std::string, std::string> tail(std::string text) {
    text = py_strip(text);
    const U u = to_u32(text);
    const U low = lowered(text);
    auto cut = [&](size_t at, std::string day) {
        return std::pair<std::string, std::string>{py_strip(to_utf8(std::u32string_view(u).substr(0, at))), day};
    };
    // \s*\|\s*(date|-|none|n/?a)\s*$  (case-insensitive): the leftmost place it matches to the end
    {
        size_t end = low.size();
        while (end > 0 && is_space(low[end - 1])) --end;
        const std::u32string_view body(low.data(), end);
        for (std::u32string_view v : {U"-", U"none", U"n/a", U"na"}) {
            if (body.size() >= v.size() && body.substr(body.size() - v.size()) == v) {
                size_t k = body.size() - v.size();
                while (k > 0 && is_space(body[k - 1])) --k;
                if (k > 0 && body[k - 1] == U'|') {
                    size_t start = k - 1;
                    while (start > 0 && is_space(body[start - 1])) --start;
                    return cut(start, "");
                }
            }
        }
        if (body.size() >= 10) {
            const std::string day = to_utf8(body.substr(body.size() - 10));
            if (is_iso_shape(day)) {
                size_t k = body.size() - 10;
                while (k > 0 && is_space(body[k - 1])) --k;
                if (k > 0 && body[k - 1] == U'|') {
                    size_t start = k - 1;
                    while (start > 0 && is_space(body[start - 1])) --start;
                    return cut(start, valid_date(day) ? day : "");
                }
            }
        }
    }
    // \s*\((date)\)\s*$
    {
        size_t end = u.size();
        while (end > 0 && is_space(u[end - 1])) --end;
        if (end >= 12 && u[end - 1] == U')' && u[end - 12] == U'(') {
            const std::string day = to_utf8(std::u32string_view(u).substr(end - 11, 10));
            if (is_iso_shape(day)) {
                size_t start = end - 12;
                while (start > 0 && is_space(u[start - 1])) --start;
                return cut(start, valid_date(day) ? day : "");
            }
        }
    }
    // \s+-$
    if (u.size() >= 2 && u.back() == U'-' && is_space(u[u.size() - 2])) {
        size_t start = u.size() - 1;
        while (start > 0 && is_space(u[start - 1])) --start;
        return cut(start, "");
    }
    return {text, ""};
}

std::optional<Op> parse_add(const std::string& rest) {
    std::optional<std::string> category, when;
    std::optional<int> importance;
    std::vector<std::string> texts;
    for (size_t at = 0;;) {
        const size_t bar = rest.find('|', at);
        const std::string field = py_strip(rest.substr(at, bar == std::string::npos ? std::string::npos : bar - at));
        at = bar == std::string::npos ? std::string::npos : bar + 1;
        const std::string low = strip_chars(lower_text(field), U" .[]()");
        const bool skip = low.empty() || low == "-" || low == "none" || low == "n/a" || low == "na" || low == "category";
        if (!skip) {
            // (?:importance\s*:?\s*)?([1-5])(?:\s*/\s*5)?
            std::optional<int> number;
            {
                std::string_view s = low;
                if (starts_with(s, "importance")) {
                    s.remove_prefix(10);
                    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
                    if (!s.empty() && s.front() == ':') s.remove_prefix(1);
                    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
                }
                if (!s.empty() && s.front() >= '1' && s.front() <= '5') {
                    const int digit = s.front() - '0';
                    std::string_view r = s.substr(1);
                    if (r.empty()) {
                        number = digit;
                    } else {
                        while (!r.empty() && std::isspace(static_cast<unsigned char>(r.front()))) r.remove_prefix(1);
                        if (!r.empty() && r.front() == '/') {
                            r.remove_prefix(1);
                            while (!r.empty() && std::isspace(static_cast<unsigned char>(r.front()))) r.remove_prefix(1);
                            if (r == "5") number = digit;
                        }
                    }
                }
            }
            if (number) {
                if (!importance) importance = number;
            } else if (is_iso_shape(low)) {
                if (!when && valid_date(low)) when = low;
            } else {
                // (.*?)\s+([1-5]) as a whole: something, then spaces, then one digit at the end
                std::optional<std::pair<std::string, int>> glued;
                if (low.size() >= 3 && low.back() >= '1' && low.back() <= '5' &&
                    std::isspace(static_cast<unsigned char>(low[low.size() - 2]))) {
                    size_t k = low.size() - 1;
                    while (k > 0 && std::isspace(static_cast<unsigned char>(low[k - 1]))) --k;
                    // the lazy (.*?) takes as little as it can: it stops before the first of the spaces
                    glued = std::pair<std::string, int>{low.substr(0, k), low.back() - '0'};
                }
                const auto named = category_of(glued ? glued->first : low);
                if (named && !category) {
                    category = named;
                    if (glued && !importance) importance = glued->second;
                } else {
                    texts.push_back(field);
                }
            }
        }
        if (at == std::string::npos) break;
    }
    std::string longest;
    for (const auto& t : texts)
        if (length(t) > length(longest)) longest = t;
    auto [text, day] = tail(longest);
    const std::string stripped = drop_category(text);
    if (stripped != text) {
        if (!category) category = category_of(prefix(text, length(text) - length(stripped)));
        text = stripped;
    }
    if (!meaningful(text)) return std::nullopt;
    if (!when && !day.empty()) when = day;
    Op op;
    op.op = "add";
    op.category = category ? *category : guess_category(text, when ? *when : "");
    op.importance = importance ? *importance : 3;
    op.text = text;
    if (when) op.when = *when;
    return op;
}

// The line, as parse_sum_up first tidies it.
std::string tidy(std::string_view raw) {
    U u = to_u32(raw);
    size_t a = 0;
    while (a < u.size() && (is_space(u[a]) || u[a] == U'>' || u[a] == U'*' || u[a] == U'#' || u[a] == U'_' ||
                            u[a] == U'-' || u[a] == U'•'))
        ++a;
    std::string s = to_utf8(std::u32string_view(u).substr(a));
    for (const char* mark : {"**", "__"}) {
        for (size_t at; (at = s.find(mark)) != std::string::npos;) s.erase(at, 2);
    }
    // \b[Yy]{4}-[Mm]{2}-[Dd]{2}\b
    for (size_t at = 0; at + 10 <= s.size();) {
        auto is = [&](size_t i, char c) { return s[i] == c || s[i] == static_cast<char>(c - 32); };
        const bool shape = is(at, 'y') && is(at + 1, 'y') && is(at + 2, 'y') && is(at + 3, 'y') && s[at + 4] == '-' &&
                           is(at + 5, 'm') && is(at + 6, 'm') && s[at + 7] == '-' && is(at + 8, 'd') && is(at + 9, 'd');
        const bool before = at == 0 || (!std::isalnum(static_cast<unsigned char>(s[at - 1])) && s[at - 1] != '_');
        const bool after = at + 10 == s.size() || (!std::isalnum(static_cast<unsigned char>(s[at + 10])) && s[at + 10] != '_');
        if (shape && before && after) s.erase(at, 10);
        else ++at;
    }
    s = py_strip(s);
    // (?i)^add\s*\|\s*  ->  "ADD "
    const std::string low = lower_text(s);
    if (starts_with(low, "add")) {
        size_t k = 3;
        while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
        if (k < s.size() && s[k] == '|') {
            ++k;
            while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
            s = "ADD " + s.substr(k);
        }
    }
    return s;
}

// "keyword" at the start, case-insensitively, followed by a non-word character or the end (\b).
bool keyword(const std::string& line, std::string_view word, size_t& after) {
    const std::string low = lower_text(line);
    if (!starts_with(low, word)) return false;
    const U rest = to_u32(std::string_view(line).substr(word.size()));
    if (!rest.empty() && word_char(rest[0])) return false;
    after = word.size();
    return true;
}

// [\s:]*#?\s*(\d+)\b then the rest
bool numbered(const std::string& line, size_t at, int64_t& id, std::string& rest) {
    size_t k = at;
    while (k < line.size() && (std::isspace(static_cast<unsigned char>(line[k])) || line[k] == ':')) ++k;
    if (k < line.size() && line[k] == '#') ++k;
    while (k < line.size() && std::isspace(static_cast<unsigned char>(line[k]))) ++k;
    const size_t digits = k;
    while (k < line.size() && line[k] >= '0' && line[k] <= '9') ++k;
    if (k == digits || k - digits > 15) return false;
    const U next = to_u32(std::string_view(line).substr(k));
    if (!next.empty() && word_char(next[0])) return false;
    id = std::stoll(line.substr(digits, k - digits));
    rest = line.substr(k);
    return true;
}

}  // namespace

std::string guess_category(std::string_view text, std::string_view when) {
    const std::string low = lower_text(text);
    for (size_t i : {0, 1})
        if (guess_matches(i, low)) return kGuessCategories[i];
    if (!when.empty()) return "plans and events";
    for (size_t i : {2, 3, 4, 5})
        if (guess_matches(i, low)) return kGuessCategories[i];
    return "other";
}

bool meaningful(std::string_view text) {
    static const std::set<std::string> kTemplate = {"the memory", "the memory as it is now", "the memory, one short sentence",
                                                    "why", "what to ask", "one short sentence", "-", "none", "n/a"};
    const std::string plain = lower_text(strip_chars(text, U" ."));
    size_t count = 0;
    {
        const U u = to_u32(plain);
        for (size_t i = 0; i < u.size();) {
            while (i < u.size() && is_space(u[i])) ++i;
            if (i >= u.size()) break;
            ++count;
            while (i < u.size() && !is_space(u[i])) ++i;
        }
    }
    if (count < 2 || length(plain) < 8 || kTemplate.count(plain)) return false;
    for (const auto& c : kCategories)
        if (plain == c) return false;
    return !starts_with(plain, "category |") && !starts_with(plain, "importance");
}

SumUp parse_sum_up(std::string_view text) {
    SumUp out;
    std::string all(text);
    for (size_t at = 0; at <= all.size();) {
        // str.splitlines(): \n, \r\n, \r and the other line ends Python knows
        size_t end = at;
        while (end < all.size() && all[end] != '\n' && all[end] != '\r') ++end;
        std::string raw = all.substr(at, end - at);
        at = end + (end < all.size() && all[end] == '\r' && end + 1 < all.size() && all[end + 1] == '\n' ? 2 : 1);
        const std::string line = tidy(raw);
        if (line.empty()) {
            if (end >= all.size()) break;
            continue;
        }
        const std::string low = lower_text(line);
        // (?i)^(title|summary|mood)\s*:\s*(.*)$
        bool field = false;
        for (const char* name : {"title", "summary", "mood"}) {
            if (!starts_with(low, name)) continue;
            size_t k = std::string_view(name).size();
            while (k < line.size() && std::isspace(static_cast<unsigned char>(line[k]))) ++k;
            if (k < line.size() && line[k] == ':') {
                const std::string value = py_strip(line.substr(k + 1));
                (std::string_view(name) == "title" ? out.title : std::string_view(name) == "summary" ? out.summary : out.mood) = value;
                field = true;
            }
            break;
        }
        if (!field) {
            size_t after = 0;
            int64_t id = 0;
            std::string rest;
            if (keyword(line, "add", after)) {
                size_t k = after;
                while (k < line.size() && (std::isspace(static_cast<unsigned char>(line[k])) || line[k] == ':')) ++k;
                if (k < line.size()) {   // (.+)
                    if (auto op = parse_add(line.substr(k))) out.ops.push_back(*op);
                }
            } else if (keyword(line, "update", after) && numbered(line, after, id, rest)) {
                rest = py_strip(rest);
                auto [t, day] = tail(drop_category(strip_chars(rest, kSeparators)));
                if (meaningful(t)) {
                    Op op;
                    op.op = "update";
                    op.id = id;
                    op.text = t;
                    op.when = day;
                    out.ops.push_back(op);
                }
            } else if ((keyword(line, "forget", after) || keyword(line, "remove", after) || keyword(line, "retire", after)) &&
                       numbered(line, after, id, rest)) {
                Op op;
                op.op = "forget";
                op.id = id;
                op.why = strip_chars(rest, kSeparators);
                out.ops.push_back(op);
            } else if (starts_with(low, "follow")) {
                // follow[\s-]*up\b(.*)
                size_t k = 6;
                while (k < line.size() && (std::isspace(static_cast<unsigned char>(line[k])) || line[k] == '-')) ++k;
                if (lower_text(line.substr(k, 2)) == "up") {
                    const U next = to_u32(std::string_view(line).substr(k + 2));
                    if (next.empty() || !word_char(next[0])) {
                        const std::string r = line.substr(k + 2);
                        // the first date in it, anywhere
                        size_t found = std::string::npos;
                        for (size_t i = 0; i + 10 <= r.size(); ++i)
                            if (is_iso_shape(r.substr(i, 10))) {
                                found = i;
                                break;
                            }
                        const std::string joined =
                            found != std::string::npos ? r.substr(0, found) + " | " + r.substr(found + 10) : r;
                        std::string t;
                        for (size_t p = 0;;) {
                            const size_t bar = joined.find('|', p);
                            const std::string part =
                                strip_chars(joined.substr(p, bar == std::string::npos ? std::string::npos : bar - p), kSeparators);
                            if (!part.empty()) t += (t.empty() ? "" : " ") + part;
                            if (bar == std::string::npos) break;
                            p = bar + 1;
                        }
                        if (meaningful(t)) {
                            Op op;
                            op.op = "follow";
                            op.text = t;
                            if (found != std::string::npos && valid_date(r.substr(found, 10))) op.when = r.substr(found, 10);
                            out.ops.push_back(op);
                        }
                    }
                }
            }
        }
        if (end >= all.size()) break;
    }
    return out;
}

}  // namespace memory

// ----- the memory itself

namespace {

using json::Value;
using namespace memory;

int64_t num(const Value& v, std::string_view key, int64_t fallback = 0) {
    const Value* f = v.find(key);
    return f && f->is_number() ? static_cast<int64_t>(f->number()) : fallback;
}
double real(const Value& v, std::string_view key, double fallback = 0) {
    const Value* f = v.find(key);
    return f && f->is_number() ? f->number() : fallback;
}
std::string text(const Value& v, std::string_view key) {
    const Value* f = v.find(key);
    return f && f->is_string() ? f->string() : "";
}
// Python's truthiness of d.get(key).
bool truthy(const Value& v, std::string_view key) {
    const Value* f = v.find(key);
    if (!f) return false;
    switch (f->kind()) {
        case Value::Kind::Null: return false;
        case Value::Kind::Bool: return f->boolean();
        case Value::Kind::Number: return f->number() != 0;
        case Value::Kind::String: return !f->string().empty();
        default: return f->size() > 0;
    }
}
Value number(double v) { return Value::make_number(v); }
Value string(std::string s) { return Value::make_string(std::move(s)); }

std::vector<Value> read_jsonl(const std::string& path) {
    std::vector<Value> out;
    std::string data;
    if (!files::read(path, data)) return out;
    for (size_t at = 0; at < data.size();) {
        size_t end = data.find('\n', at);
        if (end == std::string::npos) end = data.size();
        const std::string line = py_strip(data.substr(at, end - at));
        at = end + 1;
        if (line.empty()) continue;
        Value item;
        if (json::parse(line, item) && item.is_object()) out.push_back(std::move(item));
    }
    return out;
}

void write_jsonl(const std::string& path, const std::vector<Value>& items) {
    std::string data;
    for (const auto& i : items) data += json::dump(i) + "\n";
    files::write(path, data);
}

std::string lines_of(const std::vector<Value>& turns) {
    std::string out;
    for (const auto& t : turns) {
        if (truthy(t, "user")) out += (out.empty() ? "" : "\n") + std::string("Person: ") + text(t, "user");
        if (truthy(t, "reply")) out += (out.empty() ? "" : "\n") + std::string("Character: ") + text(t, "reply");
    }
    return out;
}

std::string replace_all(std::string s, std::string_view from, std::string_view to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
    return s;
}

int64_t days_since(std::string_view day, double now) {
    const auto d = Date::parse(day);
    return d ? talk_day(now).serial() - d->serial() : 1000000;
}

std::string strftime_at(double t, const char* f) {
    const std::tm tm = local(t);
    char out[128];
    std::strftime(out, sizeof out, f, &tm);
    return out;
}

// strftime("%A %d %B %Y") in English, whatever the locale.
std::string long_date(double t) {
    const std::tm tm = local(t);
    const Date d{tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday};
    return fmt("%s %02d %s %d", kDays[d.weekday()], d.day, kMonths[d.month - 1], d.year);
}
std::string long_date(const Date& d) { return fmt("%s %02d %s %d", kDays[d.weekday()], d.day, kMonths[d.month - 1], d.year); }

bool same_value_id(const Value& a, const Value& b) { return num(a, "id") == num(b, "id"); }

const char* const kRollPrompt =
    "A conversation is going on. Here is what you have summed up of its early part so far:\n"
    "{earlier}\n"
    "\n"
    "And the turns since, which are to be added to that summary:\n"
    "{conversation}\n"
    "\n"
    "Write the updated summary of the conversation so far, in two to five plain sentences, keeping names,\n"
    "facts, plans and how the person felt. Reply with the summary only.";

const char* const kSumUpPrompt =
    "You keep the long-term memory of {name}, a character, about the person they talk with.\n"
    "\n"
    "What {name} remembers about them so far (those that may matter here):\n"
    "{known}\n"
    "{passed}\n"
    "The conversation ({date}, {start} to {end}; today is {today}):\n"
    "{conversation}\n"
    "\n"
    "Reply in exactly this form and nothing else:\n"
    "TITLE: a few words naming what it was about\n"
    "SUMMARY: one to three sentences, as the character would remember it: what was talked about, anything that "
    "happened or was planned, how the person felt\n"
    "MOOD: one or two words for how the person seemed\n"
    "Then the changes to the memories, one per line. Look carefully: most conversations teach something new\n"
    "or show that something remembered has changed.\n"
    "ADD category | importance 1-5 | the memory | the date of the plan or event (YYYY-MM-DD), or - if it is not one\n"
    "UPDATE #number | the memory as it is now\n"
    "FORGET #number | why (no longer true, or they asked you to forget)\n"
    "FOLLOW UP YYYY-MM-DD | what to ask them about after that date\n"
    "\n"
    "Each memory is one short sentence: about them, starting with They or Their; about {name} (category\n"
    "\"about me\", what {name} said about themself, to stay consistent), starting with I. Give dates, not\n"
    "words like today or last week, which go out of date.\n"
    "Categories: {categories}.\n"
    "Importance: 5 who they are (name, family), 4 what matters a lot to them, 3 useful, 2 minor, 1 trivial.\n"
    "Keep only lasting things (names, relationships, likes, plans and events with their dates, how they want\n"
    "to be treated, promises made). Not small talk. Never invent anything. Check each memory above against\n"
    "what was said: if this conversation shows it is out of date (someone moved, a plan happened or was\n"
    "called off), UPDATE or FORGET it rather than adding another.";

const char* const kDiaryPrompt =
    "{persona}\n"
    "\n"
    "You are {name}. Write your diary entry for {day}, in your own voice (first person, as yourself, in\n"
    "your own way of speaking), about your day with the person you talk with (about them, not to them:\n"
    "they never read it): what happened, what it meant\n"
    "to you, how you feel about it, anything you look forward to. 80 to 160 words. Plain text, no heading,\n"
    "no date. Only what was said in these conversations: you hear them but cannot see them, so say nothing\n"
    "about how they looked, and invent nothing.\n"
    "\n"
    "{gap}Today's conversations:\n"
    "{conversations}\n"
    "\n"
    "New things you learnt about them today:\n"
    "{learnt}\n"
    "\n"
    "{previous}";

// str.format with named fields, as the prompts use it.
std::string format(std::string pattern, std::initializer_list<std::pair<const char*, std::string>> fields) {
    std::string out;
    for (size_t i = 0; i < pattern.size();) {
        if (pattern[i] == '{') {
            const size_t close = pattern.find('}', i);
            const std::string name = pattern.substr(i + 1, close - i - 1);
            for (const auto& [key, value] : fields)
                if (name == key) out += value;
            i = close + 1;
        } else {
            out += pattern[i++];
        }
    }
    return out;
}

std::string json_list(const std::vector<std::string>& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + v[i];
    return out;
}

}  // namespace

CharacterMemory::CharacterMemory(std::string folder) : folder_(std::move(folder)) {
    files::make_dirs(folder_);
    history_path_ = files::join(folder_, "history.jsonl");
    notes_path_ = files::join(folder_, "notes.md");
    sessions_path_ = files::join(folder_, "sessions.jsonl");
    memories_path_ = files::join(folder_, "memories.jsonl");
    diary_path_ = files::join(folder_, "diary.jsonl");
    state_path_ = files::join(folder_, "state.json");
    archive_dir_ = files::join(folder_, "archive");
    // As Standard's first start: a new memory's state (its next conversation is number 2, as Standard's is).
    std::lock_guard lock(lock_);
    if (num(state(), "version", 1) < 2) {
        Value s = Value::make_object();
        s.set("version", number(2));
        s.set("open", Value());
        s.set("next", number(static_cast<double>(sessions().size() + 2)));
        s.set("diary_from", string(""));
        save_state(s);
    }
}

// ----- files

Value CharacterMemory::state() {
    std::string data;
    Value s;
    if (files::read(state_path_, data) && json::parse(data, s) && s.is_object()) return s;
    return Value::make_object();
}

void CharacterMemory::save_state(const Value& s) { files::write(state_path_, json::dump(s)); }

std::vector<std::string> CharacterMemory::history_lines() {
    std::vector<std::string> out;
    std::string data;
    if (!files::read(history_path_, data)) return out;
    for (size_t at = 0; at < data.size();) {
        size_t end = data.find('\n', at);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!py_strip(line).empty()) out.push_back(line);
        at = end + 1;
    }
    return out;
}

std::vector<Value> CharacterMemory::history() { return read_jsonl(history_path_); }

double CharacterMemory::last_turn_time() {
    const auto h = history();
    return h.empty() ? 0 : real(h.back(), "t");
}

void CharacterMemory::archive(const std::vector<Value>& turns) {
    files::make_dirs(archive_dir_);
    std::map<std::string, std::string> by_month;
    for (const auto& t : turns) {
        const Date d = Date::of(real(t, "t"));
        by_month[fmt("%04d-%02d", d.year, d.month)] += json::dump(t) + "\n";
    }
    for (const auto& [month, data] : by_month) files::append(files::join(archive_dir_, month + ".jsonl"), data);
}

std::string CharacterMemory::notes() {
    std::string data;
    return files::read(notes_path_, data) ? data : "";
}

void CharacterMemory::set_notes(std::string_view t) {
    std::string s = replace_all(std::string(t), "\r\n", "\n");
    std::lock_guard lock(lock_);
    files::write(notes_path_, prefix(s, kNotesLimit));
    Value st = state();
    st.set("owner_notes", Value::make_bool(true));
    save_state(st);
}

// ----- conversations

std::vector<Value> CharacterMemory::sessions() { return read_jsonl(sessions_path_); }

std::optional<Value> CharacterMemory::open_session() {
    const Value s = state();
    const Value* o = s.find("open");
    if (!o || !o->is_object()) return std::nullopt;
    return *o;
}

std::optional<std::string> CharacterMemory::ends(const Value* session, double now) {
    if (!session || !session->is_object()) return std::nullopt;
    const double end = real(*session, "end");
    if (truthy(*session, "goodbye") && now - real(*session, "goodbye") > kGoodbyeGrace) return "goodbye";
    if (now - end > kQuietGap) return "quiet";
    if (now - end > kNewDayPause && talk_day(now) != talk_day(end)) return "new day";
    return std::nullopt;
}

std::optional<Value> CharacterMemory::close(Value& st, const std::string& why) {
    const Value* session = st.find("open");
    if (!session || !session->is_object()) return std::nullopt;
    Value closed = Value::make_object();
    for (const char* k : {"id", "start", "end", "first", "last", "turns"}) {
        const Value* v = session->find(k);
        closed.set(k, v ? *v : Value());
    }
    closed.set("why", string(why));
    closed.set("title", string(""));
    closed.set("summary", string(""));
    closed.set("mood", string(""));
    closed.set("done", Value::make_bool(false));
    closed.set("rolling", string(text(*session, "rolling")));
    files::append(sessions_path_, json::dump(closed) + "\n");
    auto all = sessions();
    if (static_cast<int>(all.size()) > kKeepSessions)
        write_jsonl(sessions_path_, std::vector<Value>(all.end() - kKeepSessions, all.end()));
    st.set("open", Value());
    return closed;
}

std::optional<Value> CharacterMemory::close_stale(double now) {
    std::lock_guard lock(lock_);
    Value st = state();
    const auto why = ends(st.find("open"), now);
    if (!why) return std::nullopt;
    auto closed = close(st, *why);
    save_state(st);
    return closed;
}

std::optional<Value> CharacterMemory::new_conversation() {
    std::lock_guard lock(lock_);
    Value st = state();
    auto closed = close(st, "started afresh");
    save_state(st);
    return closed;
}

void CharacterMemory::add_turn(std::string_view heard, std::string_view said, bool interrupted) {
    add_turn_at(heard, said, interrupted, clock ? clock() : static_cast<double>(std::time(nullptr)));
}

int64_t CharacterMemory::add_turn_at(std::string_view user, std::string_view reply, bool interrupted, double at) {
    // Turns are numbered, not only timed: a device without a clock battery can start with the wrong time.
    const double now = std::floor(at);
    std::lock_guard lock(lock_);
    Value st = state();
    if (const auto why = ends(st.find("open"), now)) close(st, *why);
    const auto h = history();
    const int64_t n = (h.empty() ? 0 : num(h.back(), "n")) + 1;
    Value session = st["open"].is_object() ? st["open"] : Value();
    if (!session.is_object()) {
        int64_t highest = 0;
        for (const auto& s : sessions()) highest = std::max(highest, num(s, "id"));
        const int64_t sid = std::max(num(st, "next", 1), highest + 1);
        session = Value::make_object();
        session.set("id", number(static_cast<double>(sid)));
        session.set("start", number(now));
        session.set("first", number(static_cast<double>(n)));
        session.set("turns", number(0));
        session.set("rolling", string(""));
        session.set("rolled", number(static_cast<double>(n - 1)));
        st.set("next", number(static_cast<double>(sid + 1)));
    }
    Value turn = Value::make_object();
    turn.set("n", number(static_cast<double>(n)));
    turn.set("t", number(now));
    turn.set("s", number(static_cast<double>(num(session, "id"))));
    turn.set("user", string(std::string(user)));
    turn.set("reply", string(std::string(reply)));
    if (interrupted) turn.set("interrupted", Value::make_bool(true));
    session.set("end", number(now));
    session.set("last", number(static_cast<double>(n)));
    session.set("turns", number(static_cast<double>(num(session, "turns") + 1)));
    if (!user.empty() && is_goodbye(user)) session.set("goodbye", number(now));
    else session.erase("goodbye");
    const int64_t sid = num(session, "id");
    st.set("open", std::move(session));
    auto lines = history_lines();
    lines.push_back(json::dump(turn));
    std::string data;
    for (size_t i = lines.size() > static_cast<size_t>(kKeepTurns) ? lines.size() - kKeepTurns : 0; i < lines.size(); ++i)
        data += lines[i] + "\n";
    files::write(history_path_, data);
    archive({turn});
    save_state(st);
    return sid;
}

std::vector<Value> CharacterMemory::transcript(int64_t sid) {
    std::vector<Value> out;
    for (const auto& month : files::list(archive_dir_))
        for (auto& t : read_jsonl(files::join(archive_dir_, month)))
            if (num(t, "s") == sid && t["s"].is_number()) out.push_back(std::move(t));
    std::stable_sort(out.begin(), out.end(), [](const Value& a, const Value& b) { return num(a, "n") < num(b, "n"); });
    return out;
}

std::vector<Value> CharacterMemory::session_turns(int64_t sid) {
    std::vector<Value> out;
    for (auto& t : history())
        if (t["s"].is_number() && num(t, "s") == sid) out.push_back(std::move(t));
    return out;
}

bool CharacterMemory::edit_session(int64_t sid, std::optional<std::string> title, std::optional<std::string> summary) {
    std::lock_guard lock(lock_);
    auto all = sessions();
    bool found = false;
    for (auto& s : all) {
        if (num(s, "id") != sid) continue;
        found = true;
        if (title) s.set("title", string(clean(*title, kTitleLimit)));
        if (summary) s.set("summary", string(clean(*summary, kSummaryLimit)));
        s.set("done", Value::make_bool(true));   // the owner's words stand
    }
    if (found) write_jsonl(sessions_path_, all);
    return found;
}

bool CharacterMemory::forget_session(int64_t sid) {
    std::lock_guard lock(lock_);
    auto all = sessions();
    Value st = state();
    const bool is_open = st["open"].is_object() && num(st["open"], "id") == sid;
    if (!is_open && std::none_of(all.begin(), all.end(), [&](const Value& s) { return num(s, "id") == sid; }))
        return false;
    std::erase_if(all, [&](const Value& s) { return num(s, "id") == sid; });
    write_jsonl(sessions_path_, all);
    if (is_open) {
        st.set("open", Value());
        save_state(st);
    }
    auto h = history();
    std::erase_if(h, [&](const Value& t) { return t["s"].is_number() && num(t, "s") == sid; });
    write_jsonl(history_path_, h);
    for (const auto& month : files::list(archive_dir_)) {
        const std::string path = files::join(archive_dir_, month);
        auto turns = read_jsonl(path);
        const size_t before = turns.size();
        std::erase_if(turns, [&](const Value& t) { return t["s"].is_number() && num(t, "s") == sid; });
        if (turns.size() != before) write_jsonl(path, turns);
    }
    return true;
}

// ----- memories

std::vector<Value> CharacterMemory::memories(bool everything) {
    auto items = read_jsonl(memories_path_);
    if (!everything) {
        std::erase_if(items, [](const Value& m) {
            const Value* s = m.find("status");
            return !(s == nullptr || (s->is_string() && s->string() == "active"));
        });
    }
    return items;
}

void CharacterMemory::save_memories(const std::vector<Value>& items) { write_jsonl(memories_path_, items); }

namespace {
bool active(const Value& m) {
    const Value* s = m.find("status");
    return s == nullptr || (s->is_string() && s->string() == "active");
}
}  // namespace

std::optional<Value> CharacterMemory::add_memory(std::string_view t, std::string_view category, int importance,
                                                 std::string_view when_date, bool follow_up, Value source, bool pinned,
                                                 double at) {
    const std::string body = clean(t, kMemoryLimit);
    if (length(body) < 3) return std::nullopt;
    const double now = std::floor(at);
    const std::string cat =
        std::find(kCategories.begin(), kCategories.end(), category) != kCategories.end() ? std::string(category) : "other";
    std::lock_guard lock(lock_);
    auto items = memories(true);
    const auto w = words(body);
    const std::set<std::string> mine(w.begin(), w.end());
    for (auto& m : items) {
        if (!active(m)) continue;
        const auto tw = words(text(m, "text"));
        const std::set<std::string> theirs(tw.begin(), tw.end());
        if (mine.empty() || theirs.empty()) continue;
        size_t both = 0;
        for (const auto& x : mine) both += theirs.count(x);
        const size_t either = mine.size() + theirs.size() - both;
        if (static_cast<double>(both) / static_cast<double>(either) >= 0.75) {
            m.set("text", string(body));
            m.set("updated", number(now));
            m.set("importance", number(static_cast<double>(std::max<int64_t>(num(m, "importance", 3), importance))));
            if (!when_date.empty()) m.set("when", string(std::string(when_date)));
            save_memories(items);
            return m;
        }
    }
    int64_t highest = 0;
    for (const auto& m : items) highest = std::max(highest, num(m, "id"));
    Value entry = Value::make_object();
    entry.set("id", number(static_cast<double>(highest + 1)));
    entry.set("text", string(body));
    entry.set("category", string(cat));
    entry.set("importance", number(std::max(1, std::min(5, importance))));
    entry.set("created", number(now));
    entry.set("updated", number(now));
    entry.set("source", std::move(source));
    if (!when_date.empty()) entry.set("when", string(std::string(when_date)));
    if (follow_up) entry.set("follow_up", Value::make_bool(true));
    if (pinned) entry.set("pinned", Value::make_bool(true));
    items.push_back(entry);
    // Keep the number within reason: the least important, longest unchanged go first; pinned stay.
    std::vector<const Value*> live;
    for (const auto& m : items)
        if (active(m)) live.push_back(&m);
    if (static_cast<int>(live.size()) > kKeepMemories) {
        std::vector<const Value*> spare;
        for (const Value* m : live)
            if (!truthy(*m, "pinned")) spare.push_back(m);
        std::stable_sort(spare.begin(), spare.end(), [](const Value* a, const Value* b) {
            const auto ka = std::make_pair(num(*a, "importance", 3), real(*a, "updated"));
            const auto kb = std::make_pair(num(*b, "importance", 3), real(*b, "updated"));
            return ka < kb;
        });
        std::set<int64_t> drop;
        for (size_t i = 0; i < live.size() - kKeepMemories && i < spare.size(); ++i) drop.insert(num(*spare[i], "id"));
        std::erase_if(items, [&](const Value& m) { return drop.count(num(m, "id")) > 0; });
    }
    save_memories(items);
    return entry;
}

bool CharacterMemory::edit_memory(int64_t mid, double now, const Changes& c) {
    std::lock_guard lock(lock_);
    auto items = memories(true);
    for (auto& m : items) {
        if (num(m, "id") != mid) continue;
        if (c.text) {
            const std::string body = clean(*c.text, kMemoryLimit);
            if (length(body) < 3) return false;
            m.set("text", string(body));
        }
        if (c.category && std::find(kCategories.begin(), kCategories.end(), *c.category) != kCategories.end())
            m.set("category", string(*c.category));
        if (c.importance) m.set("importance", number(std::max(1, std::min(5, *c.importance))));
        if (c.pinned) {
            if (*c.pinned) m.set("pinned", Value::make_bool(true));
            else m.erase("pinned");
        }
        if (c.follow_up) {
            if (*c.follow_up) m.set("follow_up", Value::make_bool(true));
            else m.erase("follow_up");
        }
        if (c.when) {
            if (!c.when->empty()) m.set("when", string(*c.when));
            else m.erase("when");
        }
        if (c.status && (*c.status == "active" || *c.status == "retired" || *c.status == "done"))
            m.set("status", string(*c.status));
        m.set("updated", number(std::floor(now)));
        save_memories(items);
        return true;
    }
    return false;
}

bool CharacterMemory::forget_memory(int64_t mid) {
    std::lock_guard lock(lock_);
    auto items = memories(true);
    const size_t before = items.size();
    std::erase_if(items, [&](const Value& m) { return num(m, "id") == mid; });
    if (items.size() == before) return false;
    save_memories(items);
    return true;
}

std::vector<Value> CharacterMemory::follow_ups(double now) {
    const Date today = Date::of(now);
    std::vector<Value> out;
    for (auto& m : memories()) {
        if (num(m, "asked") >= 2) continue;
        const auto due = Date::parse(text(m, "when"));
        if (!due) continue;
        if (today > due->plus(14)) continue;
        if (truthy(m, "follow_up")) {
            if (*due <= today) out.push_back(std::move(m));
        } else if (text(m, "category") == "plans and events" && *due < today) {
            if (real(m, "updated") < due->plus(1).midnight()) out.push_back(std::move(m));
        }
    }
    return out;
}

std::vector<std::string> CharacterMemory::plans_on(const Date& day) {
    std::vector<std::string> out;
    for (const auto& m : memories())
        if (text(m, "when") == day.iso() && text(m, "category") == "plans and events" && !truthy(m, "follow_up"))
            out.push_back(text(m, "text"));
    return out;
}

void CharacterMemory::mark_asked(const std::set<int64_t>& ids) {
    if (ids.empty()) return;
    std::lock_guard lock(lock_);
    auto items = memories(true);
    for (auto& m : items)
        if (ids.count(num(m, "id"))) m.set("asked", number(static_cast<double>(num(m, "asked") + 1)));
    save_memories(items);
}

// ----- the diary

std::vector<Value> CharacterMemory::diary() { return read_jsonl(diary_path_); }

bool CharacterMemory::set_diary(std::string_view day, std::string_view t) {
    std::lock_guard lock(lock_);
    auto entries = diary();
    const bool found = std::any_of(entries.begin(), entries.end(), [&](const Value& e) { return text(e, "day") == day; });
    if (found) {
        const std::string body = prefix(py_strip(t), kDiaryLimit);
        std::vector<Value> kept;
        for (auto& e : entries) {
            if (text(e, "day") == day) {
                if (body.empty()) continue;
                e.set("text", string(body));
            }
            kept.push_back(std::move(e));
        }
        write_jsonl(diary_path_, kept);
    }
    return found;
}

void CharacterMemory::clear() {
    std::lock_guard lock(lock_);
    for (const auto& path : {history_path_, notes_path_, sessions_path_, memories_path_, diary_path_, state_path_})
        files::remove(path);
    for (const auto& name : files::list(archive_dir_)) files::remove(files::join(archive_dir_, name));
    Value s = Value::make_object();
    s.set("version", number(2));
    s.set("open", Value());
    s.set("next", number(1));
    save_state(s);
}

// ----- what the model is given

Memory::Context CharacterMemory::context(std::string_view heard, int room, int verbatim) {
    return context_at(heard, clock ? clock() : static_cast<double>(std::time(nullptr)), room, verbatim);
}

Memory::Context CharacterMemory::context_at(std::string_view heard_view, double now, int room, int verbatim) {
    const std::string heard(heard_view);
    std::unique_lock lock(lock_);
    Value st = state();
    std::optional<Value> session;
    if (st["open"].is_object()) session = st["open"];
    const auto all = sessions();
    std::optional<Value> last;
    bool last_in_sessions = false;
    if (!all.empty()) {
        last = all.back();
        last_in_sessions = true;
    }
    if (session && ends(&*session, now)) {   // it is over: the next word begins a new conversation
        last = session;
        last_in_sessions = false;
        session.reset();
    }
    const auto h = history();
    std::vector<std::pair<std::string, std::string>> parts;
    const std::string n = py_strip(notes());
    if (!n.empty()) parts.emplace_back("notes", "What they asked you always to remember:\n" + prefix(n, 3000));

    // Memories: the pinned, the most important, and those that match what was just said.
    std::vector<Value> due;
    if (!session) {
        due = follow_ups(now);
        if (due.size() > 3) due.resize(3);
    }
    std::set<int64_t> due_ids;
    for (const auto& m : due) due_ids.insert(num(m, "id"));
    std::vector<Value> mems;
    for (auto& m : memories())
        if (!truthy(m, "follow_up") && !due_ids.count(num(m, "id"))) mems.push_back(std::move(m));
    if (!mems.empty()) {
        std::string question = heard + " ";
        const int64_t sid = session ? num(*session, "id") : -1;
        std::vector<std::string> recent;
        for (size_t i = h.size() >= 2 ? h.size() - 2 : 0; i < h.size(); ++i)
            if (session && h[i]["s"].is_number() && num(h[i], "s") == sid) recent.push_back(text(h[i], "user"));
        for (size_t i = 0; i < recent.size(); ++i) question += (i ? " " : "") + recent[i];
        std::vector<std::string> texts;
        for (const auto& m : mems) texts.push_back(text(m, "text") + " " + text(m, "category"));
        auto scored = Index(texts).scores(question);
        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a > b; });
        std::vector<size_t> matched;
        for (size_t i = 0; i < scored.size() && i < static_cast<size_t>(kRecallMemories); ++i) matched.push_back(scored[i].second);
        std::vector<size_t> core(mems.size());
        for (size_t i = 0; i < core.size(); ++i) core[i] = i;
        std::stable_sort(core.begin(), core.end(), [&](size_t a, size_t b) {
            const auto ka = std::make_pair(-num(mems[a], "importance", 3), -real(mems[a], "updated"));
            const auto kb = std::make_pair(-num(mems[b], "importance", 3), -real(mems[b], "updated"));
            return ka < kb;
        });
        std::vector<size_t> chosen;
        for (size_t i = 0; i < mems.size(); ++i)
            if (truthy(mems[i], "pinned")) chosen.push_back(i);
        std::vector<size_t> important;
        for (size_t i : core)
            if (num(mems[i], "importance", 3) >= 4 && std::find(chosen.begin(), chosen.end(), i) == chosen.end())
                important.push_back(i);
        if (important.size() > 10) important.resize(10);
        chosen.insert(chosen.end(), important.begin(), important.end());
        for (size_t i : matched)
            if (std::find(chosen.begin(), chosen.end(), i) == chosen.end()) chosen.push_back(i);
        std::stable_sort(chosen.begin(), chosen.end(),
                         [&](size_t a, size_t b) { return real(mems[a], "created") < real(mems[b], "created"); });
        std::string body;
        for (size_t i : chosen) {
            const auto& m = mems[i];
            const std::string dated = date_words(text(m, "when"), now);
            const std::string cat = m.find("category") ? text(m, "category") : "other";
            body += (body.empty() ? "" : "\n") + std::string("- [") + cat + "] " + text(m, "text") +
                    (dated.empty() ? "" : " (" + dated + ")");
        }
        if (!body.empty())
            parts.emplace_back("memories", "What you remember about them (bring things up only when they fit):\n" + body);
    }

    // Plans to ask about, on a conversation's first reply.
    std::set<int64_t> asked;
    for (const auto& m : due) asked.insert(num(m, "id"));
    if (!due.empty()) {
        std::string body;
        for (size_t i = 0; i < due.size(); ++i) {
            const auto& m = due[i];
            body += (i ? "\n" : "") + (truthy(m, "follow_up") ? "- " + text(m, "text")
                                                              : "- " + text(m, "text") + " — " +
                                                                    date_words(text(m, "when"), now));
        }
        parts.emplace_back("follow", "Plans whose day has come; ask how they went, once, early in this conversation:\n" + body);
    }

    // How long since they last talked, and about what; the day's first conversation.
    std::vector<Value> carried;
    if (!session && (last || !h.empty())) {
        double end = last ? real(*last, "end") : 0;
        if (end == 0) end = h.empty() ? 0 : real(h.back(), "t");
        std::vector<std::string> lines;
        if (last) {
            std::vector<Value> of_last;
            const int64_t lid = num(*last, "id");
            for (const auto& t : h)
                if (t["s"].is_number() && num(t, "s") == lid) of_last.push_back(t);
            if (now - end < kCarryOver) {
                const size_t from = of_last.size() > static_cast<size_t>(kCarryTurns) ? of_last.size() - kCarryTurns : 0;
                carried.assign(of_last.begin() + static_cast<std::ptrdiff_t>(from), of_last.end());
            }
            const std::string title = truthy(*last, "title") ? ", “" + text(*last, "title") + "”" : "";
            std::string summary = truthy(*last, "summary") ? text(*last, "summary") : text(*last, "rolling");
            if (summary.empty() && carried.empty()) {
                // Not summed up yet (the device was busy or off): how it ended, at least.
                const size_t from = of_last.size() >= 2 ? of_last.size() - 2 : 0;
                const std::vector<Value> ending(of_last.begin() + static_cast<std::ptrdiff_t>(from), of_last.end());
                summary = ending.empty() ? "" : "it ended with:\n" + replace_all(lines_of(ending), "Character:", "You:");
            }
            lines.push_back("Your last conversation with them was " + said_when(end, now) + title +
                            (summary.empty() ? "." : ": " + summary));
            if (!carried.empty()) lines.push_back("Its last few words are below, before what they say now.");
        }
        if (talk_day(now) != talk_day(end)) {
            lines.push_back("This is the first time you have talked today.");
            const auto entries = diary();
            const std::string today_iso = talk_day(now).iso();
            for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
                if (text(*it, "day") == today_iso) continue;
                if (truthy(*it, "text") && days_since(text(*it, "day"), now) <= 7)
                    lines.push_back("From your diary (" + text(*it, "day") + "): " + clean(text(*it, "text"), 600));
                break;
            }
        }
        std::string body;
        for (size_t i = 0; i < lines.size(); ++i) body += (i ? "\n" : "") + lines[i];
        parts.emplace_back("last", body);
    } else if (session) {
        std::string body = "This conversation began " + ago(now - real(*session, "start", now)) + ".";
        if (truthy(*session, "rolling")) body += "\nEarlier in it: " + text(*session, "rolling");
        parts.emplace_back("now", body);
    }

    // Older conversations that match.
    std::vector<Value> older(all.begin(), all.end() - (last_in_sessions ? 1 : 0));
    if (!older.empty()) {
        auto best = match_sessions(older, heard, kRecallSessions);
        if (!best.empty()) {
            std::sort(best.begin(), best.end());
            std::string body = "Earlier conversations that may matter now:";
            for (size_t i : best) {
                const auto& s = older[i];
                const std::string title = truthy(s, "title") ? ", “" + text(s, "title") + "”" : "";
                const double at = truthy(s, "end") ? real(s, "end") : real(s, "start");
                body += "\n- " + said_when(at, now) + title + ": " + text(s, "summary");
            }
            parts.emplace_back("older", body);
        }
    }

    // The latest last, nearest what is said now; within the room, older conversations go first, then plans to
    // ask about, then the less important memories.
    static const std::vector<std::string> kShowOrder = {"notes", "memories", "older", "follow", "last", "now"};
    std::stable_sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) {
        return std::find(kShowOrder.begin(), kShowOrder.end(), a.first) <
               std::find(kShowOrder.begin(), kShowOrder.end(), b.first);
    });
    Context out;
    out.remembered = fit(parts, room / 3);

    // This conversation word for word since its early part was summed up, and the carried-over last words.
    std::vector<Value> turns;
    if (session) {
        const int64_t sid = num(*session, "id"), rolled = num(*session, "rolled");
        for (const auto& t : h)
            if (t["s"].is_number() && num(t, "s") == sid && num(t, "n") > rolled) turns.push_back(t);
        const size_t keep = static_cast<size_t>(std::max(verbatim, 2) + kRollStep + 6);
        if (turns.size() > keep) turns.erase(turns.begin(), turns.end() - static_cast<std::ptrdiff_t>(keep));
    } else {
        turns = carried;
    }
    std::vector<Message> messages;
    int64_t left = static_cast<int64_t>(room) - static_cast<int64_t>(length(out.remembered));
    for (auto it = turns.rbegin(); it != turns.rend(); ++it) {
        std::vector<Message> pair;
        if (truthy(*it, "user")) pair.push_back({"user", text(*it, "user")});
        if (truthy(*it, "reply")) pair.push_back({"assistant", text(*it, "reply")});
        int64_t size = 0;
        for (const auto& m : pair) size += static_cast<int64_t>(length(m.content));
        if (!messages.empty() && size > left) break;
        messages.insert(messages.begin(), pair.begin(), pair.end());
        left -= size;
    }
    if (!messages.empty() && messages.front().role == "assistant")
        messages.insert(messages.begin(), {"user", "(You spoke first.)"});   // some services need the person first
    out.past = std::move(messages);
    lock.unlock();
    mark_asked(asked);
    return out;
}

std::vector<size_t> CharacterMemory::match_sessions(const std::vector<Value>& all, std::string_view heard, size_t limit) {
    std::vector<std::string> texts;
    for (const auto& s : all) texts.push_back(text(s, "title") + " " + text(s, "summary"));
    std::map<size_t, double> scores;
    for (const auto& [w, i] : Index(texts).scores(heard)) scores[i] = w / (w + 4.0);
    std::vector<std::pair<size_t, double>> ranked(scores.begin(), scores.end());
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first > b.first;
    });
    std::vector<size_t> out;
    for (size_t i = 0; i < ranked.size() && i < limit; ++i) out.push_back(ranked[i].first);
    return out;
}

// ----- keeping it up to date, with the language model

bool CharacterMemory::needs_work(double now, int keep) {
    const Value st = state();
    const Value* open = st.find("open");
    if (ends(open, now)) return true;
    if (open && open->is_object() && num(*open, "last") - num(*open, "rolled") > std::max(keep, 2) + kRollStep) return true;
    for (const auto& s : sessions())
        if (!truthy(s, "done")) return true;
    return diary_due(now).has_value();
}

Outcome CharacterMemory::ask(const Ask& a, const std::string& prompt, std::string& answer, const std::string& system) {
    const std::string sys = rules_.empty() ? system : system + "\n" + rules_;
    return a(sys, prompt, answer);
}

CharacterMemory::Done CharacterMemory::process(const Ask& a, double now, std::string_view name,
                                               std::string_view persona, int limit, int keep, std::string_view rules) {
    rules_ = std::string(rules);
    Done done;
    close_stale(now);
    done.outcome = roll(a, std::max(keep, 2));
    if (!done.outcome.ok) return done;
    std::vector<Value> waiting;
    for (const auto& s : sessions())
        if (!truthy(s, "done")) waiting.push_back(s);
    for (size_t i = 0; i < waiting.size() && i < static_cast<size_t>(limit); ++i) {
        const auto changed = sum_up(a, waiting[i], now, name, done.outcome);
        if (!done.outcome.ok) return done;
        if (!changed) break;   // the memory was forgotten meanwhile
        ++done.summed;
        done.memories += *changed;
    }
    const auto day = diary_due(now);
    const auto all = sessions();
    const bool pending = std::any_of(all.begin(), all.end(), [](const Value& s) { return !truthy(s, "done"); });
    if (day && !pending && write_diary(a, *day, now, name, persona, done.outcome)) done.diary = day->iso();
    return done;
}

Outcome CharacterMemory::roll(const Ask& a, int keep) {
    Value st = state();
    if (!st["open"].is_object()) return {};
    const Value session = st["open"];
    if (num(session, "last") - num(session, "rolled") <= keep + kRollStep) return {};
    std::vector<Value> turns;
    for (const auto& t : history())
        if (t["s"].is_number() && num(t, "s") == num(session, "id") && num(t, "n") > num(session, "rolled")) turns.push_back(t);
    if (turns.size() <= static_cast<size_t>(keep)) return {};
    const std::vector<Value> fold(turns.begin(), turns.end() - keep);
    const std::string earlier = truthy(session, "rolling") ? text(session, "rolling") : "(nothing yet)";
    std::string answer;
    const Outcome o = ask(a, format(kRollPrompt, {{"earlier", earlier}, {"conversation", lines_of(fold)}}), answer);
    if (!o.ok) return o;
    const std::string summary = clean(strip_label(answer), kSummaryLimit);
    if (summary.empty()) return {};
    std::lock_guard lock(lock_);
    Value now_state = state();
    if (!now_state["open"].is_object() || num(now_state["open"], "id") != num(session, "id")) return {};   // it ended
    Value current = now_state["open"];
    current.set("rolling", string(summary));
    current.set("rolled", number(static_cast<double>(num(fold.back(), "n", num(current, "rolled")))));
    now_state.set("open", current);
    save_state(now_state);
    return {};
}

std::optional<int> CharacterMemory::sum_up(const Ask& a, const Value& session, double now, std::string_view name,
                                           Outcome& outcome) {
    const int64_t sid = num(session, "id");
    auto turns = transcript(sid);
    if (turns.empty()) turns = session_turns(sid);
    const auto mems = memories();
    std::string said;
    for (size_t i = 0; i < turns.size(); ++i)
        said += (i ? " " : "") + text(turns[i], "user") + " " + text(turns[i], "reply");
    std::vector<std::string> texts;
    for (const auto& m : mems) texts.push_back(text(m, "text"));
    auto related = Index(texts).scores(said);
    std::sort(related.begin(), related.end(), [](const auto& x, const auto& y) { return x > y; });
    if (related.size() > 40) related.resize(40);
    std::vector<Value> shown;
    for (const auto& [score, i] : related) shown.push_back(mems[i]);
    auto in_shown = [&](const Value& m) {
        return std::any_of(shown.begin(), shown.end(), [&](const Value& s) { return same_value_id(s, m); });
    };
    // Plans whose day has come (in the month before), whatever words were said: what a conversation settles.
    const Date day = Date::of(real(session, "start", now));
    const std::string month = day.plus(-31).iso();
    std::vector<Value> plans;
    for (const auto& m : mems) {
        const std::string w = text(m, "when");
        if (truthy(m, "when") && month <= w && w <= day.iso() && !in_shown(m) &&
            (truthy(m, "follow_up") || text(m, "category") == "plans and events"))
            plans.push_back(m);
    }
    if (plans.size() > 10) plans.resize(10);
    shown.insert(shown.end(), plans.begin(), plans.end());
    std::vector<Value> important;
    for (const auto& m : mems)
        if (num(m, "importance", 3) >= 4 && !in_shown(m)) important.push_back(m);
    if (important.size() > 15) important.resize(15);
    shown.insert(shown.end(), important.begin(), important.end());
    std::string known;
    for (const auto& m : shown)
        known += (known.empty() ? "" : "\n") + fmt("#%lld", static_cast<long long>(num(m, "id"))) + " [" +
                 (m.find("category") ? text(m, "category") : "other") + "] " + text(m, "text") +
                 (truthy(m, "when") ? " (" + text(m, "when") + ")" : "");
    if (known.empty()) known = "(none yet)";
    const double start_t = real(session, "start", now), end_t = real(session, "end", now);
    const std::string start_day = Date::of(start_t).iso();
    std::vector<std::string> passed;
    for (const auto& m : shown)
        if (text(m, "category") == "plans and events" && truthy(m, "when") && text(m, "when") <= start_day)
            passed.push_back(fmt("#%lld", static_cast<long long>(num(m, "id"))));
    const std::string passed_text =
        passed.empty() ? "" : "\nPlans above whose day has come: " + json_list(passed) +
                                  ". If the conversation says how one went, UPDATE it to say what happened.\n";
    const std::vector<Value> recent(turns.size() > 80 ? turns.end() - 80 : turns.begin(), turns.end());
    std::string conversation = lines_of(recent);
    if (truthy(session, "rolling") && turns.size() > 80)
        conversation = "(Earlier: " + text(session, "rolling") + ")\n" + conversation;
    std::string categories;
    for (size_t i = 0; i < kCategories.size(); ++i) categories += (i ? ", " : "") + kCategories[i];
    const std::string who = name.empty() ? "the character" : std::string(name);
    const std::string prompt = format(kSumUpPrompt, {{"name", who},
                                                     {"known", known},
                                                     {"passed", passed_text},
                                                     {"date", long_date(start_t)},
                                                     {"start", strftime_at(start_t, "%H:%M")},
                                                     {"end", strftime_at(end_t, "%H:%M")},
                                                     {"conversation", conversation.empty() ? "(nothing was said)" : conversation},
                                                     {"categories", categories},
                                                     {"today", Date::of(now).iso()}});
    std::string answer;
    outcome = ask(a, prompt, answer);
    if (!outcome.ok) return std::nullopt;
    SumUp result = parse_sum_up(answer);
    if (result.title.empty() && result.summary.empty() && result.ops.empty()) result.summary = strip_label(answer);
    std::string summary = !result.summary.empty() ? result.summary : text(session, "rolling");
    if (py_strip(summary).empty()) {
        // Nothing from the model: their own first words, so the conversation can still be found.
        std::vector<std::string> first;
        for (const auto& t : turns)
            if (truthy(t, "user") && first.size() < 3) first.push_back(text(t, "user"));
        std::string joined;
        for (size_t i = 0; i < first.size(); ++i) joined += (i ? " / " : "") + first[i];
        summary = first.empty() ? "" : "They said: " + joined;
    }
    {
        std::lock_guard lock(lock_);
        auto all = sessions();
        auto target = std::find_if(all.begin(), all.end(), [&](const Value& s) { return num(s, "id") == sid; });
        if (target == all.end()) return std::nullopt;
        target->set("title", string(clean(result.title, kTitleLimit)));
        target->set("summary", string(clean(summary, kSummaryLimit)));
        target->set("mood", string(clean(result.mood, 40)));
        target->set("done", Value::make_bool(true));
        target->erase("rolling");
        write_jsonl(sessions_path_, all);
    }
    int changed = 0;
    std::set<int64_t> visible;
    for (const auto& m : shown) visible.insert(num(m, "id"));
    std::map<std::string, int> counts;
    const Value source = number(static_cast<double>(sid));
    for (const auto& op : result.ops) {
        const std::string kind = op.op == "add" || op.op == "follow" ? "add" : op.op;
        if (++counts[kind] > kMaxChanges) continue;
        if (op.op == "add") {
            if (add_memory(op.text, op.category, op.importance, op.when, false, source, false, now)) ++changed;
        } else if (op.op == "follow") {
            if (add_memory(op.text, "plans and events", 3, op.when, true, source, false, now)) ++changed;
        } else if (op.op == "update" && visible.count(op.id)) {
            // A question to follow up that the model rewrites has had its answer: no longer to ask.
            Changes c;
            c.text = op.text;
            c.follow_up = false;
            if (!op.when.empty()) c.when = op.when;
            if (edit_memory(op.id, now, c)) ++changed;
        } else if (op.op == "update") {
            // A number it was never shown: a small model's way of saying something new.
            if (add_memory(op.text, guess_category(op.text, op.when), 3, op.when, false, source, false, now)) ++changed;
        } else if (op.op == "forget" && visible.count(op.id)) {
            // Not when its reason is plainly about another memory (a small model mixed the numbers up).
            const auto why_words = words(op.why);
            const std::set<std::string> why(why_words.begin(), why_words.end());
            bool mixed = false;
            if (!why.empty()) {
                auto target = std::find_if(shown.begin(), shown.end(), [&](const Value& m) { return num(m, "id") == op.id; });
                if (target != shown.end()) {
                    const auto tw = words(text(*target, "text"));
                    const bool shares = std::any_of(tw.begin(), tw.end(), [&](const std::string& w) { return why.count(w) > 0; });
                    if (!shares) {
                        for (const auto& m : shown) {
                            if (num(m, "id") == op.id) continue;
                            const auto mw = words(text(m, "text"));
                            const std::set<std::string> theirs(mw.begin(), mw.end());
                            size_t both = 0;
                            for (const auto& w : why) both += theirs.count(w);
                            if (both >= 2) {
                                mixed = true;
                                break;
                            }
                        }
                    }
                }
            }
            Changes c;
            c.status = "retired";
            if (!mixed && edit_memory(op.id, now, c)) ++changed;
        }
    }
    return changed;
}

std::optional<Date> CharacterMemory::diary_due(double now) {
    const Value st = state();
    std::set<std::string> written;
    for (const auto& e : diary()) written.insert(text(e, "day"));
    const Date today = talk_day(now);
    const Value* open = st.find("open");
    const bool quiet = !open || !open->is_object() || now - real(*open, "end", now) > 30 * 60;
    std::set<Date> days;
    for (const auto& s : sessions())
        if (truthy(s, "start")) days.insert(talk_day(real(s, "start")));
    int seen = 0;
    for (auto it = days.rbegin(); it != days.rend() && seen < 3; ++it, ++seen) {
        const Date d = *it;
        if (written.count(d.iso()) || d.iso() <= text(st, "diary_from") || today.serial() - d.serial() > 3) continue;
        if (d < today || (d == today && quiet && local(now).tm_hour >= kDiaryHour)) return d;
    }
    return std::nullopt;
}

bool CharacterMemory::write_diary(const Ask& a, const Date& day, double now, std::string_view name,
                                  std::string_view persona, Outcome& outcome) {
    std::vector<Value> of_day;
    for (const auto& s : sessions())
        if (talk_day(real(s, "start")) == day) of_day.push_back(s);
    if (of_day.empty()) return false;
    std::string conversations;
    for (const auto& s : of_day) {
        const std::string title = truthy(s, "title") ? "“" + text(s, "title") + "”: " : "";
        conversations += (conversations.empty() ? "" : "\n") + std::string("- ") + strftime_at(real(s, "start"), "%H:%M") +
                         " " + title + text(s, "summary");
    }
    std::vector<std::string> learnt;
    for (const auto& m : memories()) {
        const Value* source = m.find("source");
        const bool owners = source && source->is_string() && source->string() == "owner";
        if (talk_day(real(m, "created")) == day && !owners) learnt.push_back(text(m, "text"));
    }
    std::string learnt_text;
    for (size_t i = 0; i < learnt.size() && i < 10; ++i) learnt_text += (i ? "\n" : "") + std::string("- ") + learnt[i];
    if (learnt_text.empty()) learnt_text = "(nothing new)";
    std::optional<Value> previous;
    for (const auto& e : diary())
        if (text(e, "day") < day.iso()) previous = e;
    std::string gap;
    if (previous) {
        if (const auto pd = Date::parse(text(*previous, "day"))) {
            const int64_t days = day.serial() - pd->serial();
            if (days > 1) gap = fmt("Before today you had not talked with them for %lld days.\n", static_cast<long long>(days - 1));
        }
    }
    const std::string prompt = format(
        kDiaryPrompt,
        {{"persona", prefix(py_strip(persona), 1500)},
         {"name", name.empty() ? std::string("the character") : std::string(name)},
         {"day", long_date(day)},
         {"conversations", conversations},
         {"learnt", learnt_text},
         {"previous", previous ? "Your previous entry (" + text(*previous, "day") + "): " + clean(text(*previous, "text"), 700)
                               : std::string("This is your first diary entry.")},
         {"gap", gap}});
    std::string answer;
    outcome = ask(a, prompt, answer, "You write a diary in your own voice.");
    if (!outcome.ok) return false;
    const std::string entry = prefix(py_strip(strip_label(answer)), kDiaryLimit);
    if (length(entry) < 20) return false;
    std::lock_guard lock(lock_);
    auto entries = diary();
    std::erase_if(entries, [&](const Value& e) { return text(e, "day") == day.iso(); });
    Value e = Value::make_object();
    e.set("day", string(day.iso()));
    e.set("t", number(std::floor(now)));
    e.set("text", string(entry));
    entries.push_back(e);
    std::stable_sort(entries.begin(), entries.end(), [](const Value& x, const Value& y) { return text(x, "day") < text(y, "day"); });
    write_jsonl(diary_path_, entries);
    return true;
}

}  // namespace lite::core
