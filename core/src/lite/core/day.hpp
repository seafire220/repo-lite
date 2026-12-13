// The owner's day, as Standard keeps it (docs/28-user-guide.md in the main project, "Your day"): what is special
// about a day (the owner's birthday, the day a character arrived, days the owner added, some holidays), the time
// said aloud, what the character says when a timer, an alarm or a daily wake-up rings without the language model,
// and which daily wake-ups are due. From the main project's core/companion/special_days.py and device.py, checked
// against a recording of Standard's own (fixtures/day.json).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/memory.hpp"
#include "lite/json.hpp"

namespace lite::core::day {

constexpr double kWakeLate = 5 * 60;   // a daily wake-up still rings this long after its time (a restart just then)

// Alarms and timers, said by the character itself: how many times it calls, how long it listens for an answer
// before calling again (and after the last call), how much louder each call, and how long it waits for a reply in
// progress to end before speaking over it.
struct Ringing {
    int times_wake = 5, times_alarm = 5, times_timer = 3;
    double again_wake = 60, again_alarm = 60, again_timer = 30;
    double answer = 30;   // after the last call
    double louder = 0.1;
    double wait_quiet = 20;
    int times(std::string_view kind) const { return kind == "timer" ? times_timer : kind == "wake" ? times_wake : times_alarm; }
    double again(std::string_view kind) const { return kind == "timer" ? again_timer : kind == "wake" ? again_wake : again_alarm; }
};
// What the model is told when one rings (`time` as clock_words says it).
std::string ring_prompt(std::string_view kind, std::string_view time, std::string_view label);
// A time as people say it, short: "7 am", "3:30 pm" (local time).
std::string clock_words(double t);

}  // namespace lite::core::day

namespace lite::core {

// A time zone's rule as a POSIX TZ string ("AEST-10AEDT,M10.1.0,M4.1.0/3"), for a C library that knows no zone by
// name (the board's): from tzdata, for every zone in Lite's tables (posix_zones.inc, tools/make_posix_zones.py).
// "UTC0" for UTC, for no zone, and for one it does not know.
std::string_view posix_zone(std::string_view zone);

}  // namespace lite::core

namespace lite::core::day {

// Easter Sunday in the Gregorian calendar.
Date easter(int year);

// Something special about a day, the most personal first.
struct Special {
    std::string kind;         // "birthday", "arrival", "theirs" or "holiday"
    std::string what;         // "their birthday", "Christmas Day" ...
    std::string line;         // what the character is told, for its instructions
    std::string background;   // the festive picture that goes with it
};
// What is special about `day` with these settings; `arrived`, the day the character on the screen arrived.
std::vector<Special> specials(const Date& day, const json::Value& settings, std::optional<Date> arrived);
// The festive picture for the day ("" for none, or when the owner turned them off).
std::string festive(const std::vector<Special>& specials, const json::Value& settings);

// A time as people say it aloud, in local time: "seven o'clock", "quarter past seven", "3 minutes past seven".
std::string time_in_words(double t);
// What the character says when an alarm rings without the language model, and when it calls again.
std::string ring_line(std::string_view kind, std::string_view label, double when, std::string_view name, int attempt,
                      std::string_view weather_line);
// The hint on the screen while it rings.
std::string ring_hint(std::string_view label, std::string_view kind);
// Whether the local hour at `now` is from `start` until `end` o'clock (which may pass midnight; equal hours: never).
bool within_hours(double now, int start, int end);

// The daily wake-ups (settings "alarms.wake_ups") that ring at `now`: on their days, once a day, within five minutes
// of their time. `rung` (each wake-up's last day rung, kept on the card) is updated. Their labels.
std::vector<std::string> wake_ups_due(const json::Value& settings, double now, json::Value& rung);
// The next daily wake-up after `now`: its label and when.
struct Next {
    std::string label;
    double at = 0;
};
std::optional<Next> next_wake_up(const json::Value& settings, double now);

// Python's truthiness, for a setting that may be missing (the default then).
bool truthy(const json::Value* v, bool missing);

// Speaking first (settings "speak_first"; Standard's Device.greet): when someone seems to be back after a while, or
// is heard for the first time in the morning, the character greets them without being asked, then listens a while
// for an answer. Someone "is heard" when the microphone hears speech-like sound for this long while nobody is
// talking with it (only its loudness: nothing is recorded or sent).
constexpr double kPresenceSeconds = 0.8;
constexpr int kMorningFrom = 5, kMorningTo = 12;   // the morning's hours, for the morning hello
struct Greeting {
    bool greet = false;
    bool morning = false;   // the morning hello (the weather and today's plans), not the greeting after a while
    double apart = 0;       // seconds since the last thing said, or since it last spoke first
    std::string prompt;     // what the model is told
};
// Standard's rules, in its order, for someone heard at `t`: `last_turn`, when the last thing was said (0: never),
// `last_greeting`, when it last spoke first. The device's own state (the microphone off, a conversation going, no
// character, an alarm ringing) is the device's to check first.
Greeting greeting(const json::Value& settings, double t, double last_turn, double last_greeting);

}  // namespace lite::core::day
