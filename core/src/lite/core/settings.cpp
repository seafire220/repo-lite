#include "lite/core/settings.hpp"

#include "lite/core/crypto.hpp"

#include <algorithm>
#include <sys/stat.h>

#include "lite/core/files.hpp"
#include "lite/core/memory.hpp"
#include "lite/core/speech_text.hpp"

namespace lite::core {

using json::Value;

const std::vector<std::string> kSecretNames = {"openai",   "anthropic", "openai_compatible", "elevenlabs",
                                               "cartesia", "fishaudio", "inworld",           "minimax",
                                               "deepgram", "google_tts", "groq",             "openrouter",
                                               "search",   "local_llm", "openweather",       "weatherapi"};

namespace {

// Standard's defaults, for what Lite has. The voice and listening: on the board itself (the board's own voice,
// pico_voice.hpp, and its own listening model).
const char* const kDefaults = R"({
 "llm": {"provider": "", "model": "", "base_url": "", "temperature": 0.8, "max_tokens": 400, "server": "ollama", "context": 0},
 "stt": {"provider": "local", "model": "", "base_url": "", "language": "en"},
 "tts": {"provider": "local", "model": "", "voice": "", "base_url": "", "speed": 1.0},
 "listening": {"mode": "auto", "end_silence": 0.8, "max_turn": 30.0, "voice_interrupt": false},
 "conversation": {"history_turns": 12, "memory": true, "web_search": true, "gestures": true, "random_gestures": true},
 "active_character": "",
 "timezone": "",
 "volume": 0.8,
 "speak_first": {"on": false, "after_hours": 3, "quiet_from": 22, "quiet_to": 8, "morning": true},
 "updates": {"check": true, "auto_install": true},
 "captions": {"on": false, "heard": false, "size": "normal"},
 "microphone": {"muted": false},
 "screen": {"sleep": false, "sleep_from": 23, "sleep_to": 7, "how": "off", "brightness": 100},
 "family_safe": {"on": false},
 "wake_word": {"on": false, "phrase": "", "sensitivity": "normal"},
 "touch": {"character_touch": true, "spoken_reactions": true, "reaction_cooldown": 25, "effects": true, "sounds": true,
           "auto_hide": 8, "rotation": 0},
 "live": {"camera": false, "app": "vts", "app_address": "", "mirror": true, "flip": false},
 "background": {"choice": "auto", "dim": 0.0, "parallax": true, "every": 10},
 "owner": {"name": "", "birthday": ""},
 "weather": {"provider": "", "place": {}, "units": "auto"},
 "alarms": {"wake_ups": [], "repeat": true},
 "special_days": {"on": true, "holidays": true, "festive": true, "dates": []},
 "clock": {"show": "off", "hours": "auto", "weather": true}
})";

constexpr size_t kMaxWakeUps = 10, kMaxDates = 30;

Value merge(const Value& base, const Value& extra) {
    Value out = base;
    for (const auto& [key, value] : extra.members()) {
        Value* mine = out.find(key);
        if (value.is_object() && mine && mine->is_object()) *mine = merge(*mine, value);
        else out.set(key, value);
    }
    return out;
}

bool fail(std::string& why, std::string text) {
    why = std::move(text);
    return false;
}

std::string fmt_number(double v) { return json::number_text(v); }

// str.isprintable(), as near as settings need it.
bool printable(char32_t c) {
    if (c < 0x20 || (c >= 0x7F && c <= 0x9F)) return false;
    if (c == 0x2028 || c == 0x2029 || (c >= 0x200B && c <= 0x200F) || c == 0xFEFF || c == 0x00AD) return false;
    if (c != U' ' && is_space(c)) return false;
    return true;
}

bool short_text(const Value& v, size_t limit) {
    if (!v.is_string()) return false;
    const std::u32string u = to_u32(v.string());
    return u.size() <= limit && std::all_of(u.begin(), u.end(), printable);
}

bool digits(std::string_view s, size_t at, size_t n) {
    for (size_t i = at; i < at + n; ++i)
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
    return true;
}

// "MM-DD" (every year; 02-29 allowed) or "YYYY-MM-DD" (a real date).
bool date_ok(const Value& v, bool year_needed = false) {
    if (!v.is_string()) return false;
    std::string text = v.string();
    if (text.size() == 5 && digits(text, 0, 2) && text[2] == '-' && digits(text, 3, 2) && !year_needed) text = "2000-" + text;
    const auto day = Date::parse(text);
    return day && day->year >= 1900 && day->year <= 2200;
}

bool is_number(const Value& v) { return v.is_number(); }

}  // namespace

const Value& Settings::defaults() {
    static const Value value = [] {
        Value v;
        json::parse(kDefaults, v);
        return v;
    }();
    return value;
}

Settings::Settings(std::string folder) : path_(files::join(folder, "settings.json")) { files::make_dirs(folder); }

Value Settings::get() {
    std::string text;
    Value saved;
    if (!files::read(path_, text) || !json::parse(text, saved) || !saved.is_object()) saved = Value::make_object();
    return merge(defaults(), saved);
}

bool Settings::update(const Value& changes_in, Value& merged, std::string& why) {
    if (!changes_in.is_object()) return fail(why, "the settings must be an object");
    Value changes = changes_in;
    std::vector<std::string> unknown;
    for (const auto& [key, value] : changes.members())
        if (!defaults().find(key)) unknown.push_back(key);
    if (!unknown.empty()) {
        std::sort(unknown.begin(), unknown.end());
        std::string list;
        for (size_t i = 0; i < unknown.size(); ++i) list += (i ? ", " : "") + unknown[i];
        return fail(why, "unknown settings: " + list);
    }
    for (const auto& [key, value] : changes.members())
        if (defaults()[key].is_object() && !value.is_object()) return fail(why, key + " must be an object");
    // Lite's own: the time zone the page sets from the phone's (the board has no system to keep it), "" for the
    // computer's own. A name as the zone tables write it; the device checks it is one of theirs.
    if (const Value* zone = changes.find("timezone")) {
        bool ok = zone->is_string() && zone->string().size() <= 64;
        if (ok)
            for (char c : zone->string()) ok = ok && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '+' || c == '-' || c == '/');
        if (!ok) return fail(why, "timezone must be a time zone's name, such as Australia/Perth");
    }

    auto group = [&](const char* g) -> const Value& { return changes[g]; };
    auto present = [&](const char* g, const char* n) { return changes[g].find(n) != nullptr; };
    auto number = [&](const char* g, const char* n, double low, double high) {
        const Value* v = changes[g].find(n);
        if (v && !v->is_null() && !(is_number(*v) && low <= v->number() && v->number() <= high))
            return fail(why, std::string(g) + "." + n + " must be a number from " + fmt_number(low) + " to " + fmt_number(high));
        return true;
    };
    auto choice = [&](const char* g, const char* n, std::initializer_list<const char*> allowed) {
        const Value* v = changes[g].find(n);
        if (!v || v->is_null()) return true;
        if (v->is_string())
            for (const char* a : allowed)
                if (v->string() == a) return true;
        std::string list;
        bool first = true;
        for (const char* a : allowed) {
            list += std::string(first ? "" : ", ") + a;
            first = false;
        }
        return fail(why, std::string(g) + "." + n + " must be one of: " + list);
    };
    // speak_first
    {
        const Value* on = group("speak_first").find("on");
        if (on && !on->is_bool()) return fail(why, "speak_first.on must be true or false");
        const std::tuple<const char*, double, double> limits[] = {{"after_hours", 0.5, 168}, {"quiet_from", 0, 23}, {"quiet_to", 0, 23}};
        for (const auto& [n, low, high] : limits) {
            const Value* v = group("speak_first").find(n);
            if (v && !(is_number(*v) && low <= v->number() && v->number() <= high))
                return fail(why, std::string("speak_first.") + n + " must be a number from " + fmt_number(low) + " to " + fmt_number(high));
        }
    }
    // Switches true or false, hours 0 to 23, choices from their lists.
    const std::pair<const char*, const char*> switches[] = {
        {"captions", "on"}, {"captions", "heard"}, {"microphone", "muted"}, {"screen", "sleep"}, {"family_safe", "on"},
        {"wake_word", "on"}, {"live", "camera"}, {"live", "mirror"}, {"live", "flip"}, {"background", "parallax"},
        {"speak_first", "morning"}, {"alarms", "repeat"},
        {"special_days", "on"}, {"special_days", "holidays"}, {"special_days", "festive"}, {"clock", "weather"},
        {"touch", "enabled"}, {"touch", "character_touch"}, {"touch", "spoken_reactions"}, {"touch", "effects"},
        {"touch", "sounds"}};
    for (const auto& [g, n] : switches) {
        const Value* v = changes[g].find(n);
        if (v && !v->is_null() && !v->is_bool()) return fail(why, std::string(g) + "." + n + " must be true or false");
    }
    if (!number("touch", "reaction_cooldown", 5, 600) || !number("touch", "auto_hide", 3, 60)) return false;
    if (const Value* r = group("touch").find("rotation"); r && !r->is_null()) {
        const double v = r->is_number() ? r->number() : -1;
        if (!(v == 0 || v == 90 || v == 180 || v == 270)) return fail(why, "touch.rotation must be 0, 90, 180 or 270");
    }
    if (!number("background", "dim", 0, 0.8) || !number("background", "every", 1, 240)) return false;
    if (!choice("weather", "units", {"auto", "celsius", "fahrenheit"}) || !choice("weather", "provider", {"", "openweather", "weatherapi"}) ||
        !choice("clock", "show", {"off", "idle", "always"}) || !choice("clock", "hours", {"auto", "12", "24"}))
        return false;
    if (const Value* picked = group("background").find("choice"); picked && !picked->is_null()) {
        bool ok = picked->is_string() && !picked->string().empty() && picked->string().size() <= 48;
        if (ok)
            for (char c : picked->string()) ok = ok && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_');
        if (!ok) return fail(why, "background.choice must be the name of a background");
    }
    // Copying a person live: the face-tracking app, and the phone it is on.
    if (!choice("live", "app", {"vts", "ifm"})) return false;
    if (const Value* address = group("live").find("app_address");
        address && !address->is_null() && (!address->is_string() || to_u32(address->string()).size() > 64))
        return fail(why, "live.app_address must be the phone's address");
    if (!choice("captions", "size", {"normal", "large"}) || !choice("screen", "how", {"off", "dim"}) ||
        !choice("wake_word", "sensitivity", {"low", "normal", "high"}) || !number("screen", "sleep_from", 0, 23) ||
        !number("screen", "sleep_to", 0, 23) || !number("screen", "brightness", 10, 100))
        return false;
    if (const Value* phrase = group("wake_word").find("phrase"); phrase && !phrase->is_null()) {
        if (!phrase->is_string() || to_u32(phrase->string()).size() > 40) return fail(why, "wake_word.phrase must be a few words");
        for (char32_t c : to_u32(phrase->string()))
            if (c != U' ' && c != U'\'' && c != U'-' && !py_is_letter(c)) return fail(why, "the wake phrase can only have letters");
    }
    // The owner, the weather's place, wake-ups and special days.
    if (present("owner", "name") && !short_text(group("owner")["name"], 40))
        return fail(why, "owner.name must be a name of up to 40 letters");
    if (present("owner", "birthday")) {
        const Value& b = group("owner")["birthday"];
        if (!(b.is_string() && b.string().empty()) && !date_ok(b)) return fail(why, "owner.birthday must be a date: MM-DD, or YYYY-MM-DD");
    }
    if (const Value* place = group("weather").find("place"); place && !place->is_null() && !(place->is_object() && place->size() == 0)) {
        if (!place->is_object() || !short_text((*place)["name"].is_null() ? Value::make_string("") : (*place)["name"], 80) ||
            !short_text((*place)["label"].is_null() ? Value::make_string("") : (*place)["label"], 160))
            return fail(why, "weather.place must be a town from the list");
        for (const auto& [key, limit] : {std::pair<const char*, double>{"latitude", 90}, {"longitude", 180}}) {
            const Value& v = (*place)[key];
            if (!v.is_number() || v.number() < -limit || v.number() > limit)
                return fail(why, std::string("weather.place.") + key + " must be a number from -" + fmt_number(limit) + " to " + fmt_number(limit));
        }
    }
    if (Value* alarms = changes.find("alarms"); alarms && alarms->find("wake_ups") && !(*alarms)["wake_ups"].is_null()) {
        Value& wake_ups = *alarms->find("wake_ups");
        if (!wake_ups.is_array() || wake_ups.size() > kMaxWakeUps)
            return fail(why, "alarms.wake_ups must be a list of at most " + std::to_string(kMaxWakeUps) + " wake-ups");
        for (auto& w : wake_ups.items()) {
            const std::string time = w.is_object() && w["time"].is_string() ? w["time"].string() : "";
            const bool time_ok = time.size() == 5 && digits(time, 0, 2) && time[2] == ':' && digits(time, 3, 2) &&
                                 std::stoi(time.substr(0, 2)) <= 23 && time[3] <= '5';
            if (!w.is_object() || !time_ok) return fail(why, "each wake-up needs a time, HH:MM");
            if (const Value* days = w.find("days")) {
                bool ok = days->is_array() && days->size() > 0;
                std::vector<int> seen;
                for (const auto& d : days->items()) {
                    const bool whole = d.is_number() && d.number() == static_cast<int>(d.number());
                    ok = ok && whole && d.number() >= 0 && d.number() <= 6 &&
                         std::find(seen.begin(), seen.end(), static_cast<int>(d.number())) == seen.end();
                    if (whole) seen.push_back(static_cast<int>(d.number()));
                }
                if (!ok) return fail(why, "a wake-up's days must be numbers from 0 (Monday) to 6 (Sunday)");
            }
            const Value label = w.find("label") ? w["label"] : Value::make_string("");
            if (!short_text(label, 40) || (w.find("on") && !w["on"].is_bool()))
                return fail(why, "a wake-up's label must be a few words, and on true or false");
            if (const Value* id = w.find("id"); id && !(id->is_null() || (id->is_string() && id->string().empty()))) {
                bool ok = id->is_string() && id->string().size() <= 16;
                if (ok)
                    for (char c : id->string()) ok = ok && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'));
                if (!ok) return fail(why, "a wake-up's id must be a few letters or digits");
            }
            if (!w.find("id") || w["id"].is_null() || (w["id"].is_string() && w["id"].string().empty())) {
                // Eight hex digits, from the board's random generator (std::random_device has none to use there).
                const std::string id = crypto::random_token(4);
                if (!w.find("id")) w.set("id", Value::make_string(id));
            }
            if (!w.find("days")) {
                Value all = Value::make_array();
                for (int d = 0; d < 7; ++d) all.push(Value::make_number(d));
                w.set("days", all);
            }
            if (!w.find("on")) w.set("on", Value::make_bool(true));
            if (!w.find("label")) w.set("label", Value::make_string(""));
        }
    }
    if (const Value* special = changes.find("special_days"); special && special->find("dates") && !(*special)["dates"].is_null()) {
        const Value& dates = (*special)["dates"];
        if (!dates.is_array() || dates.size() > kMaxDates)
            return fail(why, "special_days.dates must be a list of at most " + std::to_string(kMaxDates) + " days");
        for (const auto& d : dates.items()) {
            const Value what = d.is_object() && d.find("what") ? d["what"] : Value::make_string("");
            if (!d.is_object() || !date_ok(d["date"]) || !short_text(what, 60) || py_strip(what.string()).empty())
                return fail(why, "each special day needs a date (MM-DD or YYYY-MM-DD) and what it is");
            const Value* once = d.find("once");
            if ((once && !once->is_bool()) || (once && once->boolean() && !date_ok(d["date"], true)))
                return fail(why, "a day that comes only once needs its year (YYYY-MM-DD)");
        }
    }
    std::lock_guard lock(mutex_);
    merged = merge(get(), changes);
    if (!files::write(path_, json::dump(merged))) return fail(why, "the settings could not be saved to the card");
    return true;
}

// ----- keys

std::string FileSecrets::get(std::string_view name) {
    std::lock_guard lock(mutex_);
    std::string text;
    Value all;
    if (!files::read(path_, text) || !json::parse(text, all)) return "";
    const Value& v = all[name];
    return v.is_string() ? v.string() : "";
}

bool FileSecrets::put(std::string_view name, std::string_view value) {
    std::lock_guard lock(mutex_);
    std::string text;
    Value all;
    if (!files::read(path_, text) || !json::parse(text, all) || !all.is_object()) all = Value::make_object();
    if (value.empty()) all.erase(name);
    else all.set(name, Value::make_string(std::string(value)));
    const bool ok = files::write(path_, json::dump(all));
#if !defined(ESP_PLATFORM)
    ::chmod(path_.c_str(), 0600);   // only the device's own user may read it (on a computer; FAT has no owners)
#endif
    return ok;
}

bool set_secret(Secrets& secrets, std::string_view name, std::string_view value_in, std::string& why) {
    if (std::find(kSecretNames.begin(), kSecretNames.end(), name) == kSecretNames.end())
        return fail(why, "unknown key name: " + std::string(name));
    const std::string value = py_strip(value_in);
    if (to_u32(value).size() > 500 || value.find_first_of(std::string("\r\n\0", 3)) != std::string::npos)
        return fail(why, "that does not look like an API key");
    return secrets.put(name, value) || fail(why, "the key could not be kept");
}

Value secret_status(Secrets& secrets) {
    Value out = Value::make_object();
    for (const auto& name : kSecretNames) out.set(name, Value::make_bool(!secrets.get(name).empty()));
    return out;
}

std::string redact(std::string text, Secrets& secrets) {
    if (text.empty()) return text;
    for (const auto& name : kSecretNames) {
        const std::string value = secrets.get(name);
        if (value.size() < 6) continue;
        const std::string mark = "[" + name + " key]";
        for (size_t at = 0; (at = text.find(value, at)) != std::string::npos; at += mark.size()) text.replace(at, value.size(), mark);
    }
    return text;
}

}  // namespace lite::core
