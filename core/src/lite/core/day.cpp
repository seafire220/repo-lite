#include "lite/core/day.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <cstdio>
#include <ctime>

#include "lite/core/speech_text.hpp"

namespace lite::core::day {

namespace {

using json::Value;

const char* const kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                               "July",    "August",   "September", "October", "November", "December"};
const char* const kHourWords[] = {"twelve", "one", "two",   "three",  "four",   "five",
                                  "six",    "seven", "eight", "nine", "ten", "eleven"};

std::string format(const char* f, auto... args) {
    char buffer[512];
    std::snprintf(buffer, sizeof buffer, f, args...);
    return buffer;
}

std::tm local_of(double t) {
    const std::time_t whole = static_cast<std::time_t>(std::floor(t));
    std::tm tm{};
    localtime_r(&whole, &tm);
    return tm;
}

// Python's int() on a few characters of a date or a time: digits, a sign, spaces around. False when it would refuse.
bool py_int(std::string_view text, int& out) {
    const std::string t = py_strip(text);
    size_t at = 0;
    bool negative = false;
    if (at < t.size() && (t[at] == '+' || t[at] == '-')) negative = t[at++] == '-';
    if (at == t.size() || t.size() - at > 9) return false;
    int value = 0;
    for (; at < t.size(); ++at) {
        if (t[at] < '0' || t[at] > '9') return false;
        value = value * 10 + (t[at] - '0');
    }
    out = negative ? -value : value;
    return true;
}

bool leap(int year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }

// Whether a yearly date ("MM-DD", or the month and day of "YYYY-MM-DD") falls on `day` (29 February falls on
// 28 February in other years); nullopt where Python's int() would refuse it.
std::optional<bool> yearly(std::string_view text, const Date& day) {
    const std::u32string t = to_u32(text);
    if (t.size() < 5) return std::nullopt;
    int month = 0, date = 0;
    if (!py_int(to_utf8(t.substr(t.size() - 5, 2)), month) || !py_int(to_utf8(t.substr(t.size() - 2)), date))
        return std::nullopt;
    if (month == 2 && date == 29 && !leap(day.year)) return day.month == 2 && day.day == 28;
    return day.month == month && day.day == date;
}

std::string ordinal(int n) {
    static const char* const words[] = {"", "first", "second", "third", "fourth", "fifth",
                                        "sixth", "seventh", "eighth", "ninth", "tenth"};
    if (n >= 1 && n <= 10) return words[n];
    const char* suffix = (n % 100 >= 10 && n % 100 <= 20) ? "th"
                         : n % 10 == 1                    ? "st"
                         : n % 10 == 2                    ? "nd"
                         : n % 10 == 3                    ? "rd"
                                                          : "th";
    return std::to_string(n) + suffix;
}

// Python's str() of a setting's value, for the few places Standard writes one out.
std::string py_str(const Value& v) {
    if (v.is_string()) return v.string();
    if (v.is_null()) return "None";
    if (v.is_bool()) return v.boolean() ? "True" : "False";
    return json::dump(v);
}

bool plain_label(std::string_view label) {
    std::string l = py_strip(label);
    for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return l.empty() || l == "timer" || l == "alarm" || l == "wake up" || l == "wake-up";
}

const Value& group(const Value& settings, const char* name) {
    static const Value empty = Value::make_object();
    const Value* g = settings.is_object() ? settings.find(name) : nullptr;
    return g && g->is_object() ? *g : empty;
}

// A wake-up's time ("07:30"): false where Standard skips it (not two numbers, or not a time of day).
bool clock_time(const Value& w, int& hour, int& minute) {
    const Value* t = w.find("time");
    const std::string text = t ? py_str(*t) : "";
    const size_t colon = text.find(':');
    if (colon == std::string::npos || text.find(':', colon + 1) != std::string::npos) return false;
    if (!py_int(std::string_view(text).substr(0, colon), hour) || !py_int(std::string_view(text).substr(colon + 1), minute))
        return false;
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

// Whether a wake-up rings on a weekday (0 Monday): its days, or every day when it lists none.
bool on_day(const Value& w, int weekday) {
    const Value* days = w.find("days");
    if (!truthy(days, false)) return true;
    if (!days->is_array()) return false;
    for (const auto& d : days->items())
        if (d.is_number() && !d.is_bool() && d.number() == weekday) return true;
    return false;
}

int weekday_of(const std::tm& tm) { return (tm.tm_wday + 6) % 7; }

}  // namespace

bool truthy(const json::Value* v, bool missing) {
    if (!v) return missing;
    if (v->is_null()) return false;
    if (v->is_bool()) return v->boolean();
    if (v->is_number()) return v->number() != 0;
    if (v->is_string()) return !v->string().empty();
    return v->size() > 0;
}

Date easter(int year) {
    const int a = year % 19, b = year / 100, c = year % 100;
    const int d = b / 4, e = b % 4;
    const int g = (8 * b + 13) / 25;
    const int h = (19 * a + b - d - g + 15) % 30;
    const int i = c / 4, k = c % 4;
    const int l = (32 + 2 * e + 2 * i - h - k) % 7;
    const int m = (a + 11 * h + 19 * l) / 433;
    const int month = (h + l - 7 * m + 90) / 25;
    return Date{year, month, (h + l - 7 * m + 33 * month + 19) % 32};
}

std::vector<Special> specials(const Date& day, const json::Value& settings, std::optional<Date> arrived) {
    std::vector<Special> out;
    const Value& opts = group(settings, "special_days");
    if (!truthy(opts.find("on"), true)) return out;
    const Value& owner = group(settings, "owner");
    const Value* b = owner.find("birthday");
    const std::string birthday = b && truthy(b, false) && b->is_string() ? b->string() : "";
    if (!birthday.empty() && yearly(birthday, day).value_or(false)) {
        std::string age;
        int born = 0;
        if (to_u32(birthday).size() == 10 && py_int(birthday.substr(0, 4), born) && day.year > born)
            age = format(" (they are %d today)", day.year - born);
        out.push_back({"birthday", "their birthday",
                       "Today is their birthday" + age +
                           ". Wish them a happy birthday the first time you talk today, warmly and in your own way, "
                           "perhaps with a cheerful gesture.",
                       "party"});
    }
    if (arrived) {
        const int64_t days = day.serial() - arrived->serial();
        const std::string when = std::to_string(arrived->day) + " " + kMonths[arrived->month - 1] + " " +
                                 std::to_string(arrived->year);
        if (days > 0 && yearly(arrived->iso(), day).value_or(false) && day.year > arrived->year) {
            const int years = day.year - arrived->year;
            out.push_back({"arrival", "the day you arrived",
                           "Today it is " + (years == 1 ? std::string("a year") : std::to_string(years) + " years") +
                               " since you came to live with them (you arrived on " + when +
                               "). You may mention it, fondly, once today.",
                           "party"});
        } else if (days + 1 == 100 || days + 1 == 1000) {
            const std::string nth = ordinal(static_cast<int>(days + 1));
            out.push_back({"arrival", "your " + nth + " day together",
                           "Today is your " + nth + " day together (you arrived on " + when +
                               "). You may mention it, fondly, once today.",
                           "party"});
        }
    }
    if (const Value* dates = opts.find("dates"); dates && dates->is_array()) {
        for (const auto& entry : dates->items()) {
            if (!entry.is_object()) continue;
            const Value* d = entry.find("date");
            const Value* w = entry.find("what");
            const std::string text = d && truthy(d, false) ? py_str(*d) : "";
            const std::string what = py_words(w && truthy(w, false) ? py_str(*w) : "");
            const size_t length = to_u32(text).size();
            if (what.empty() || (length != 5 && length != 10)) continue;
            const Value* once_v = entry.find("once");
            const bool once = length == 10 && once_v && once_v->is_bool() && once_v->boolean();
            bool hit = false;
            if (once) {
                hit = text == day.iso();
            } else {
                const auto y = yearly(text, day);
                if (!y) continue;   // Python's ValueError: the entry is skipped
                hit = *y;
            }
            if (!hit) continue;
            int years = 0;
            if (length == 10 && !once) {
                int from = 0;
                if (!py_int(text.substr(0, 4), from)) continue;
                years = day.year - from;
            }
            out.push_back({"theirs", what,
                           "Today is a day they asked you to remember: " + what +
                               (years > 0 ? format(" (%d years since %s)", years, text.substr(0, 4).c_str()) : "") +
                               ". Mention it kindly the first time you talk today.",
                           "party"});
        }
    }
    if (truthy(opts.find("holidays"), true)) {
        struct Holiday {
            int month, day;
            const char *name, *background;
        };
        static const Holiday fixed[] = {{1, 1, "New Year's Day", "fireworks"},   {2, 14, "Valentine's Day", "hearts"},
                                        {10, 31, "Halloween", "spooky"},         {12, 24, "Christmas Eve", "snowy"},
                                        {12, 25, "Christmas Day", "snowy"},       {12, 31, "New Year's Eve", "fireworks"}};
        const char *name = nullptr, *background = nullptr;
        if (day == easter(day.year)) {
            name = "Easter Sunday";
            background = "spring";
        } else {
            for (const auto& h : fixed)
                if (h.month == day.month && h.day == day.day) name = h.name, background = h.background;
        }
        if (name)
            out.push_back({"holiday", name,
                           std::string("Today is ") + name + ". You may wish them a happy " + name + ", once, if it fits.",
                           background});
    }
    return out;
}

std::string festive(const std::vector<Special>& specials, const json::Value& settings) {
    if (!truthy(group(settings, "special_days").find("festive"), true)) return "";
    for (const auto& s : specials)
        if (!s.background.empty()) return s.background;
    return "";
}

std::string time_in_words(double t) {
    const std::tm local = local_of(t);
    const char* hour = kHourWords[local.tm_hour % 12];
    const char* after = kHourWords[(local.tm_hour + 1) % 12];
    const int minute = local.tm_min;
    if (minute == 0) return std::string(hour) + " o'clock";
    if (minute == 15) return std::string("quarter past ") + hour;
    if (minute == 30) return std::string("half past ") + hour;
    if (minute == 45) return std::string("quarter to ") + after;
    if (minute % 5 == 0) {
        auto fives = [](int m) { return m == 5 ? "five" : m == 10 ? "ten" : m == 20 ? "twenty" : "twenty-five"; };
        return minute < 30 ? std::string(fives(minute)) + " past " + hour : std::string(fives(60 - minute)) + " to " + after;
    }
    if (minute < 30) return format("%d minute%s past %s", minute, minute == 1 ? "" : "s", hour);
    return format("%d minute%s to %s", 60 - minute, minute == 59 ? "" : "s", after);
}

std::string ring_line(std::string_view kind, std::string_view label, double when, std::string_view name, int attempt,
                      std::string_view weather_line) {
    const std::string t = time_in_words(when);
    const std::string call = name.empty() ? "" : std::string(name) + "! ";
    const std::string comma = name.empty() ? "" : ", " + std::string(name);
    const bool plain = plain_label(label);
    if (kind == "wake") {
        if (attempt == 0)
            return "Good morning" + comma + "! It's " + t + ", time to get up." +
                   (weather_line.empty() ? "" : " " + std::string(weather_line));
        const std::string again[] = {call + "Time to get up, it's " + t + ".", "Wakey wakey" + comma + "! It's " + t + ".",
                                     call + "Are you awake? It's already " + t + ".", "Rise and shine" + comma + "! It's " + t + "."};
        return again[((attempt - 1) % 4 + 4) % 4];
    }
    if (kind == "timer") {
        const std::string what = plain ? "Your timer" : "Your " + std::string(label) + " timer";
        return call + what + (attempt == 0 ? " is done." : " has finished!");
    }
    return call + "It's " + t + (plain ? "" : ": time for " + std::string(label)) + ".";
}

std::string ring_hint(std::string_view label, std::string_view kind) {
    const char* what = kind == "wake" ? "Wake-up" : kind == "timer" ? "Timer" : "Alarm";
    return std::string(what) + (plain_label(label) ? "" : ": " + std::string(label)) + ". Press the button to stop it.";
}

std::string ring_prompt(std::string_view kind, std::string_view time, std::string_view label) {
    const std::string t(time), l(label);
    if (kind == "wake")
        return "(The wake-up alarm they set for " + t +
               " has just gone off, and they may still be asleep. Wake them gently but clearly, in your own way, in two "
               "or three short sentences: good morning, the time, the weather today, and their first plan if they have "
               "one. If they ask for a few more minutes, set a timer for it.)";
    if (kind == "timer")
        return "(The \"" + l + "\" timer they asked you to set has just finished. Tell them, briefly, in one short sentence.)";
    return "(The alarm they asked you to set for " + t + ", \"" + l +
           "\", has just gone off. Tell them, briefly, in one or two short sentences.)";
}

std::string clock_words(double t) {
    const std::tm local = local_of(t);
    const int hour = (local.tm_hour + 11) % 12 + 1;
    return std::to_string(hour) + (local.tm_min ? format(":%02d", local.tm_min) : "") + (local.tm_hour < 12 ? " am" : " pm");
}

bool within_hours(double now, int start, int end) {
    const int hour = local_of(now).tm_hour;
    return start > end ? (start <= hour || hour < end) : (start <= hour && hour < end);
}

std::vector<std::string> wake_ups_due(const json::Value& settings, double now, json::Value& rung) {
    std::vector<std::string> out;
    if (!rung.is_object()) rung = Value::make_object();
    const Value* list = group(settings, "alarms").find("wake_ups");
    if (!list || !list->is_array()) return out;
    const std::tm local = local_of(now);
    const double of_day = local.tm_hour * 3600.0 + local.tm_min * 60.0 + local.tm_sec + (now - std::floor(now));
    const std::string today = Date{local.tm_year + 1900, local.tm_mon + 1, local.tm_mday}.iso();
    for (const auto& w : list->items()) {
        if (!w.is_object()) continue;
        int hour = 0, minute = 0;
        if (!clock_time(w, hour, minute)) continue;
        const Value* id = w.find("id");
        const Value* time = w.find("time");
        const std::string key = id && truthy(id, false) ? py_str(*id) : time ? py_str(*time) : "None";
        if (!truthy(w.find("on"), true) || !on_day(w, weekday_of(local))) continue;
        if (const Value* last = rung.find(key); last && last->is_string() && last->string() == today) continue;
        const double due = hour * 3600.0 + minute * 60.0;
        if (due <= of_day && of_day < due + kWakeLate) {
            rung.set(key, Value::make_string(today));
            const Value* label = w.find("label");
            out.push_back(label && truthy(label, false) ? py_str(*label) : "wake-up at " + (time ? py_str(*time) : "None"));
        }
    }
    return out;
}

std::optional<Next> next_wake_up(const json::Value& settings, double now) {
    std::optional<Next> best;
    const Value* list = group(settings, "alarms").find("wake_ups");
    if (!list || !list->is_array()) return best;
    const std::tm local = local_of(now);
    const double of_day = local.tm_hour * 3600.0 + local.tm_min * 60.0 + local.tm_sec + (now - std::floor(now));
    for (const auto& w : list->items()) {
        if (!w.is_object() || !truthy(w.find("on"), true)) continue;
        int hour = 0, minute = 0;
        if (!clock_time(w, hour, minute)) continue;
        for (int ahead = 0; ahead < 8; ++ahead) {
            const bool later = ahead > 0 || hour * 3600.0 + minute * 60.0 > of_day;
            if (!later || !on_day(w, (weekday_of(local) + ahead) % 7)) continue;
            std::tm at = local;
            at.tm_mday += ahead;
            at.tm_hour = hour;
            at.tm_min = minute;
            at.tm_sec = 0;
            at.tm_isdst = -1;
            const double when = static_cast<double>(std::mktime(&at));
            if (!best || when < best->at) {
                const Value* label = w.find("label");
                best = Next{label && truthy(label, false) ? py_str(*label) : "wake-up", when};
            }
            break;
        }
    }
    return best;
}

// ----- speaking first (Standard's device.py: GREETING_PROMPT, MORNING_PROMPT, greet)

namespace {

const char* const kGreetingPrompt =
    "(Nothing has been said yet. You hear someone nearby, most likely them, after %s without talking. Speak first: "
    "greet them warmly and briefly, one or two short sentences, in your own way. If a plan of theirs has had its day, "
    "you may ask how it went.)";
const char* const kMorningPrompt =
    "(Nothing has been said yet. It is morning, and you hear someone nearby, most likely them, for the first time "
    "today. Speak first: wish them good morning, warmly and in your own way, in two or three short sentences. Mention "
    "the weather simply, as a friend would, and one of their plans for today if they have any. If today is a special "
    "day for them, wish them well for it.)";

// Python's round() to a whole number, as %d prints it (halves to even).
long long py_round(double x) { return static_cast<long long>(std::nearbyint(x)); }

}  // namespace

Greeting greeting(const json::Value& settings, double t, double last_turn, double last_greeting) {
    Greeting g;
    const Value& opts = group(settings, "speak_first");
    if (!truthy(opts.find("on"), false)) return g;
    // Quiet hours, compared as the setting is (it may have a fraction, as Python compares it).
    auto setting = [&](const char* name, double missing) {
        const Value* v = opts.find(name);
        return v && v->is_number() ? v->number() : missing;
    };
    const int hour = local_of(t).tm_hour;
    const double from = setting("quiet_from", 22), to = setting("quiet_to", 8);
    if (from <= to ? (from <= hour && hour < to) : (hour >= from || hour < to)) return g;
    const double last = std::max(last_turn, last_greeting);
    volatile double apart = t - last;   // stored at each step, as Python's doubles are (a 32-bit x87 build keeps more)
    g.apart = apart;
    g.morning = truthy(opts.find("morning"), true) && kMorningFrom <= hour && hour < kMorningTo &&
                (last == 0 || memory::talk_day(last) != memory::talk_day(t));
    if (!g.morning && g.apart < setting("after_hours", 3) * 3600) return g;
    g.greet = true;
    if (g.morning) {
        g.prompt = kMorningPrompt;
        return g;
    }
    volatile double days = g.apart / 86400;
    volatile double hours = g.apart / 3600;
    std::string gap;
    if (days >= 1.5) gap = "about " + std::to_string(py_round(days)) + " days";
    else if (g.apart < 30 * 86400) gap = "about " + std::to_string(std::max(1LL, py_round(hours))) + " hours";
    else gap = "a long time";
    g.prompt = kGreetingPrompt;
    g.prompt.replace(g.prompt.find("%s"), 2, gap);
    return g;
}

}  // namespace lite::core::day

namespace lite::core {

namespace {

struct ZoneRule {
    std::string_view zone, rule;
};

constexpr ZoneRule kZoneRules[] = {
#include "lite/core/posix_zones.inc"
};

}  // namespace

std::string_view posix_zone(std::string_view zone) {
    const auto* end = std::end(kZoneRules);
    const auto* at = std::lower_bound(std::begin(kZoneRules), end, zone,
                                      [](const ZoneRule& r, std::string_view z) { return r.zone < z; });
    return at != end && at->zone == zone ? at->rule : std::string_view("UTC0");
}

}  // namespace lite::core
