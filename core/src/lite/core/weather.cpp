#include "lite/core/weather.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <set>

#include "lite/core/crypto.hpp"
#include "lite/core/files.hpp"
#include "lite/core/speech_text.hpp"

#include "miniz/miniz.h"

namespace lite::core::weather {

namespace {

#include "lite/core/fold_table.inc"

using json::Value;

std::string format(const char* f, auto... args) {
    char buffer[512];
    std::snprintf(buffer, sizeof buffer, f, args...);
    return buffer;
}

// Python's round(x, 2): correctly rounded, through the shortest decimal that is (printf rounds the exact value).
double round2(double x) {
    char text[64];
    std::snprintf(text, sizeof text, "%.2f", x);
    return std::strtod(text, nullptr);
}


std::tm local_of(double t) {
    const std::time_t whole = static_cast<std::time_t>(std::floor(t));
    std::tm tm{};
    localtime_r(&whole, &tm);
    return tm;
}

// "7 am", "3:30 pm" (weather.clock_words).
std::string clock_words(double t) {
    const std::tm local = local_of(t);
    const int hour = (local.tm_hour + 11) % 12 + 1;
    return std::to_string(hour) + (local.tm_min ? format(":%02d", local.tm_min) : "") + (local.tm_hour < 12 ? " am" : " pm");
}

struct Base {
    const char *code, *words, *icon;
    double weight;
};
const Base kBase[] = {{"clearsky", "clear", "clear", 0.0},     {"fair", "mostly clear", "fair", 0.3},
                      {"partlycloudy", "partly cloudy", "partly", 0.6}, {"cloudy", "cloudy", "cloud", 1.0},
                      {"overcast", "overcast", "cloud", 1.1},  {"haze", "hazy", "fog", 1.2},
                      {"mist", "misty", "fog", 1.3},           {"smoke", "smoky", "fog", 1.4},
                      {"dust", "dusty", "fog", 1.4},           {"fog", "foggy", "fog", 1.5}};

const std::map<int, const char*>& openweather_codes() {
    static const std::map<int, const char*> codes = {
        {200, "lightrainandthunder"}, {201, "rainandthunder"}, {202, "heavyrainandthunder"}, {210, "lightrainandthunder"},
        {211, "rainandthunder"}, {212, "heavyrainandthunder"}, {221, "rainandthunder"}, {230, "lightrainandthunder"},
        {231, "lightrainandthunder"}, {232, "rainandthunder"},
        {300, "lightrain"}, {301, "lightrain"}, {302, "rain"}, {310, "lightrain"}, {311, "lightrain"}, {312, "rain"},
        {313, "lightrainshowers"}, {314, "rainshowers"}, {321, "lightrainshowers"},
        {500, "lightrain"}, {501, "rain"}, {502, "heavyrain"}, {503, "heavyrain"}, {504, "heavyrain"}, {511, "sleet"},
        {520, "lightrainshowers"}, {521, "rainshowers"}, {522, "heavyrainshowers"}, {531, "rainshowers"},
        {600, "lightsnow"}, {601, "snow"}, {602, "heavysnow"}, {611, "sleet"}, {612, "lightsleetshowers"},
        {613, "sleetshowers"}, {615, "lightsleet"}, {616, "sleet"}, {620, "lightsnowshowers"}, {621, "snowshowers"},
        {622, "heavysnowshowers"},
        {701, "mist"}, {711, "smoke"}, {721, "haze"}, {731, "dust"}, {741, "fog"}, {751, "dust"}, {761, "dust"},
        {762, "dust"}, {771, "cloudy"}, {781, "heavyrainandthunder"},
        {800, "clearsky"}, {801, "fair"}, {802, "partlycloudy"}, {803, "cloudy"}, {804, "overcast"}};
    return codes;
}

const std::map<int, const char*>& weatherapi_codes() {
    static const std::map<int, const char*> codes = {
        {1000, "clearsky"}, {1003, "partlycloudy"}, {1006, "cloudy"}, {1009, "overcast"}, {1012, "haze"}, {1015, "dust"},
        {1018, "dust"}, {1021, "dust"}, {1024, "dust"}, {1027, "dust"}, {1030, "mist"}, {1033, "smoke"}, {1036, "smoke"},
        {1039, "haze"}, {1042, "haze"}, {1045, "dust"}, {1048, "dust"},
        {1063, "lightrainshowers"}, {1066, "lightsnowshowers"}, {1069, "lightsleetshowers"}, {1072, "lightsleet"},
        {1087, "rainandthunder"}, {1114, "snow"}, {1117, "heavysnow"}, {1135, "fog"}, {1147, "fog"},
        {1150, "lightrain"}, {1153, "lightrain"}, {1168, "lightsleet"}, {1171, "sleet"}, {1180, "lightrain"},
        {1183, "lightrain"}, {1186, "rain"}, {1189, "rain"}, {1192, "heavyrain"}, {1195, "heavyrain"},
        {1198, "lightsleet"}, {1201, "sleet"}, {1204, "lightsleet"}, {1207, "sleet"}, {1210, "lightsnow"},
        {1213, "lightsnow"}, {1216, "snow"}, {1219, "snow"}, {1222, "heavysnow"}, {1225, "heavysnow"}, {1237, "sleet"},
        {1240, "lightrainshowers"}, {1243, "rainshowers"}, {1246, "heavyrainshowers"}, {1249, "lightsleetshowers"},
        {1252, "sleetshowers"}, {1255, "lightsnowshowers"}, {1258, "snowshowers"}, {1261, "lightsleetshowers"},
        {1264, "sleetshowers"}, {1273, "lightrainandthunder"}, {1276, "heavyrainandthunder"},
        {1279, "lightsnowandthunder"}, {1282, "heavysnowandthunder"}};
    return codes;
}

std::string timed(const std::string& code, bool day) {
    if (code == "clearsky" || code == "fair" || code == "partlycloudy") return code + (day ? "_day" : "_night");
    return code;
}

// Python's truthiness of a value from JSON.
bool truthy(const Value& v) {
    if (v.is_null()) return false;
    if (v.is_bool()) return v.boolean();
    if (v.is_number()) return v.number() != 0;
    if (v.is_string()) return !v.string().empty();
    return v.size() > 0;
}

// Python's int() of a JSON value; false where it would raise.
bool py_int(const Value& v, long long& out) {
    if (v.is_bool()) return out = v.boolean() ? 1 : 0, true;
    if (v.is_number()) {
        if (!std::isfinite(v.number())) return false;
        return out = static_cast<long long>(std::trunc(v.number())), true;
    }
    if (v.is_string()) {
        const std::string t = py_strip(v.string());
        if (t.empty()) return false;
        size_t at = t[0] == '+' || t[0] == '-' ? 1 : 0;
        if (at == t.size()) return false;
        for (size_t i = at; i < t.size(); ++i)
            if ((t[i] < '0' || t[i] > '9') && t[i] != '_') return false;
        out = std::strtoll(t.c_str(), nullptr, 10);
        return true;
    }
    return false;
}

// Python's _number: a float, or none (booleans are not numbers here).
std::optional<double> number(const Value& v) {
    if (v.is_number() && !v.is_bool()) return v.number();
    return std::nullopt;
}

// `(d.get(k) or {})`: an object, or an empty one when it is missing or empty. False when it is something else
// truthy, where Python's next .get() would fail.
bool object_or_empty(const Value* v, const Value*& out) {
    static const Value empty = Value::make_object();
    if (!v || !truthy(*v)) return out = &empty, true;
    if (!v->is_object()) return false;
    out = v;
    return true;
}

const Value& field(const Value& obj, const char* name) {
    static const Value none;
    const Value* f = obj.is_object() ? obj.find(name) : nullptr;
    return f ? *f : none;
}

// urllib.parse.quote(text, safe=""): every byte but the unreserved ones, percent-encoded.
std::string quote(std::string_view text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
            c == '-' || c == '~')
            out += static_cast<char>(c);
        else
            out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    return out;
}

// An ISO 6709 coordinate from the zone tables (±DDMM[SS], ±DDDMM[SS]) in degrees; none where Python would raise.
std::optional<double> degrees(std::string_view text, size_t whole) {
    if (text.empty()) return std::nullopt;
    const double sign = text[0] == '-' ? -1.0 : 1.0;
    const std::string digits(text.substr(1));
    if (digits.size() < whole + 2) return std::nullopt;
    const std::string rest = digits.substr(whole + 2);
    const double seconds = rest.empty() ? 0 : std::atoi(rest.c_str());
    // Each step rounded to a double, as Python's are (a 32-bit x86 build would otherwise keep 80 bits between them,
    // and a coordinate could round the other way at two decimals).
    volatile double sum = std::atoi(digits.substr(0, whole).c_str());
    volatile double part = std::atoi(digits.substr(whole, 2).c_str()) / 60.0;
    sum = sum + part;
    part = seconds / 3600.0;
    sum = sum + part;
    return sign * sum;
}

// °C, or °F worked out as Python works it out (each step a double), then to the nearest whole degree.
long long degree(double celsius, std::string_view units) {
    if (units != "fahrenheit") return static_cast<long long>(std::nearbyint(celsius));
    volatile double f = celsius * 9;
    f = f / 5;
    f = f + 32;
    return static_cast<long long>(std::nearbyint(f));
}

bool digits_only(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

std::vector<std::string> split(std::string_view text, char by) {
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t d = text.find(by, at);
        out.emplace_back(text.substr(at, d == std::string_view::npos ? std::string_view::npos : d - at));
        if (d == std::string_view::npos) break;
        at = d + 1;
    }
    return out;
}

const char* provider_name(std::string_view p) { return p == "openweather" ? "OpenWeather" : "WeatherAPI.com"; }

// A day's stretch of hours summed up (Standard's _day): {"high", "low", "words", "icon", "wet_from"}, or null.
Value day_of(const std::vector<Hour>& hours, std::string_view units) {
    std::vector<double> temps;
    for (const auto& h : hours)
        if (h.temp) temps.push_back(*h.temp);
    std::vector<const Hour*> marks;
    for (const auto& h : hours)
        if (!h.sym.empty()) marks.push_back(&h);
    if (temps.empty() || marks.empty()) return Value();
    std::vector<std::pair<std::string, int>> counts;   // in the order first seen, as Python's dict
    auto base_of = [](const std::string& s) { return s.substr(0, s.find('_')); };
    for (const Hour* h : marks) {
        const std::string b = base_of(h->sym);
        auto it = std::find_if(counts.begin(), counts.end(), [&](const auto& c) { return c.first == b; });
        if (it == counts.end()) counts.emplace_back(b, h->span);
        else it->second += h->span;
    }
    int total = 0;
    for (const auto& c : counts) total += c.second;
    const double enough = std::max(2.0, total / 6.0);
    std::string main;
    double best = -1e300;
    for (const auto& c : counts)
        if (c.second >= enough && symbol(c.first).weight > best) best = symbol(c.first).weight, main = c.first;
    if (main.empty()) {
        int most = -1;
        for (const auto& c : counts)
            if (c.second > most) most = c.second, main = c.first;
    }
    std::string shown;
    for (const Hour* h : marks)
        if (base_of(h->sym) == main) {
            shown = h->sym;
            break;
        }
    const Symbol s = symbol(shown);
    std::vector<const Hour*> wet;
    for (const auto& h : hours)
        if (h.wet >= kWet) wet.push_back(&h);
    Value wet_from;
    if (!wet.empty() && static_cast<double>(wet.size()) < 0.8 * static_cast<double>(hours.size()) && symbol(main).weight < 2) wet_from = Value::make_string(clock_words(wet[0]->t));
    auto deg = [&](double c) { return static_cast<double>(degree(c, units)); };
    Value out = Value::make_object();
    out.set("high", Value::make_number(deg(*std::max_element(temps.begin(), temps.end()))));
    out.set("low", Value::make_number(deg(*std::min_element(temps.begin(), temps.end()))));
    out.set("words", Value::make_string(s.words));
    out.set("icon", Value::make_string(s.icon));
    out.set("wet_from", wet_from);
    return out;
}

std::string span_of(const Value& day) {
    const long long low = static_cast<long long>(day["low"].number()), high = static_cast<long long>(day["high"].number());
    return low != high ? format("%lld to %lld", low, high) : format("around %lld", high);
}

std::string say_number(long long n) { return n < 0 ? format("minus %lld", -n) : format("%lld", n); }

const std::set<std::string>& fahrenheit() {
    static const std::set<std::string> c = {"US", "LR", "BS", "BZ", "KY", "PW", "FM", "MH"};
    return c;
}
const std::set<std::string>& twelve_hour() {
    static const std::set<std::string> c = {"US", "CA", "AU", "NZ", "IN", "PH", "PK", "BD",
                                            "EG", "SA", "MY", "CO", "HN", "SV", "NI", "JO"};
    return c;
}

}  // namespace

std::string fold(std::string_view text) {
    std::string out;
    for (char32_t c : to_u32(text)) {
        if (c < 0x80) {
            const char a = static_cast<char>(c);
            out += std::isalnum(static_cast<unsigned char>(a)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(a))) : ' ';
            continue;
        }
        const auto* end = kFoldTable + sizeof kFoldTable / sizeof kFoldTable[0];
        const auto* hit = std::lower_bound(kFoldTable, end, c, [](const FoldEntry& e, char32_t v) { return e.from < v; });
        if (hit != end && hit->from == c) out += hit->to;
        else out += to_utf8(std::u32string(1, c));
    }
    return py_words(out);
}

Symbol symbol(std::string_view code_in) {
    const std::string code(code_in);
    const size_t us = code.find('_');
    const std::string base = code.substr(0, us);
    const std::string when = us == std::string::npos ? "" : code.substr(us + 1);
    for (const auto& b : kBase) {
        if (base != b.code) continue;
        Symbol s{b.words, b.icon, b.weight};
        const std::string icon = b.icon;
        if (when == "night" && (icon == "clear" || icon == "fair" || icon == "partly")) s.icon += "-night";
        else if (base == "clearsky") s.words = "sunny";
        else if (base == "fair") s.words = "mostly sunny";
        return s;
    }
    std::string rest = base, strength;
    for (const char* st : {"light", "heavy"}) {
        if (rest.rfind(st, 0) == 0) {
            strength = st;
            rest = rest.substr(std::string_view(st).size());
        }
    }
    auto ends = [&](std::string_view tail) { return rest.size() >= tail.size() && rest.compare(rest.size() - tail.size(), tail.size(), tail) == 0; };
    const bool thunder = ends("andthunder");
    if (thunder) rest.resize(rest.size() - 10);
    const bool showers = ends("showers");
    if (showers) rest.resize(rest.size() - 7);
    if (rest != "rain" && rest != "sleet" && rest != "snow") return {"", "cloud", 1.0};
    std::string words;
    for (const std::string& w : {strength, rest, std::string(showers ? "showers" : "")})
        if (!w.empty()) words += (words.empty() ? "" : " ") + w;
    if (thunder) words += " and thunder";
    const double weight = (rest == "rain" ? 3.0 : rest == "sleet" ? 3.5 : 4.0) +
                          (strength == "light" ? -0.7 : strength == "heavy" ? 1.0 : 0.0) - (showers ? 0.4 : 0.0) +
                          (thunder ? 3.0 : 0.0);
    return {words, thunder ? "thunder" : (rest == "snow" || rest == "sleet") ? "snow" : "rain", weight};
}

std::string openweather_symbol(const Value& condition, std::string_view icon) {
    long long id = 0;
    if (!py_int(condition, id)) id = 0;
    const auto& codes = openweather_codes();
    std::string code;
    if (auto it = codes.find(static_cast<int>(id)); it != codes.end() && id == static_cast<int>(id)) {
        code = it->second;
    } else {
        const long long hundreds = id >= 0 ? id / 100 : -((-id + 99) / 100);   // Python's floor division
        code = hundreds == 2 ? "rainandthunder" : hundreds == 3 ? "lightrain" : hundreds == 5 ? "rain"
             : hundreds == 6 ? "snow" : hundreds == 7 ? "fog" : "cloudy";
    }
    return timed(code, !(icon.size() && icon.back() == 'n'));
}

std::string weatherapi_symbol(const Value& condition, const Value& is_day) {
    long long id = 0;
    std::string code = "cloudy";
    if (py_int(condition, id)) {
        const auto& codes = weatherapi_codes();
        if (auto it = codes.find(static_cast<int>(id)); it != codes.end()) code = it->second;
    }
    return timed(code, truthy(is_day));
}

namespace {

void in_order(std::vector<Hour>& out) {
    std::stable_sort(out.begin(), out.end(), [](const Hour& a, const Hour& b) {
        return a.t != b.t ? a.t < b.t : (a.now ? 1 : 0) < (b.now ? 1 : 0);
    });
}

// `str(value or "")` for an icon.
std::string icon_text(const Value& v) {
    if (!truthy(v)) return "";
    if (v.is_string()) return v.string();
    return json::dump(v);
}

}  // namespace

bool parse_openweather(const Value& current, const Value& forecast, double now, std::vector<Hour>& out) {
    out.clear();
    auto weather_of = [](const Value& entry, const Value*& w) {
        static const Value empty = Value::make_object();
        const Value& list = field(entry, "weather");
        if (!truthy(list)) return w = &empty, true;
        if (!list.is_array()) return false;
        w = &list[0];
        return w->is_object();
    };
    if (truthy(current)) {
        if (!current.is_object()) return false;
        const Value* w = nullptr;
        if (!weather_of(current, w)) return false;
        double wet = 0;
        for (const char* k : {"rain", "snow"}) {
            const Value* o = nullptr;
            if (!object_or_empty(current.find(k), o)) return false;
            wet += number(field(*o, "1h")).value_or(0.0);
        }
        long long dt = 0;
        if (!current.find("dt") || !py_int(current["dt"], dt)) return false;
        const Value* main_o = nullptr;
        if (!object_or_empty(current.find("main"), main_o)) return false;
        out.push_back(Hour{static_cast<double>(dt), number(field(*main_o, "temp")),
                           openweather_symbol(field(*w, "id"), icon_text(field(*w, "icon"))), round2(wet), 1, true});
    }
    const Value* f = nullptr;
    if (!object_or_empty(&forecast, f)) return false;
    const Value& list = field(*f, "list");
    if (truthy(list)) {
        if (!list.is_array()) return false;
        for (size_t i = 0; i < list.size(); ++i) {
            const Value& e = list[i];
            if (!e.is_object()) return false;
            long long dt = 0;
            if (!e.find("dt") || !py_int(e["dt"], dt)) return false;
            if (static_cast<double>(dt) > now + kAhead) break;
            const Value* w = nullptr;
            if (!weather_of(e, w)) return false;
            static const Value empty = Value::make_object();
            const Value& after = i + 1 < list.size() ? list[i + 1] : empty;
            if (!after.is_object()) return false;
            double wet = 0;
            for (const char* k : {"rain", "snow"}) {
                const Value* o = nullptr;
                if (!object_or_empty(after.find(k), o)) return false;
                wet += number(field(*o, "3h")).value_or(0.0);
            }
            const Value* main_o = nullptr;
            if (!object_or_empty(e.find("main"), main_o)) return false;
            out.push_back(Hour{static_cast<double>(dt), number(field(*main_o, "temp")),
                               openweather_symbol(field(*w, "id"), icon_text(field(*w, "icon"))), round2(wet / 3), 3, false});
        }
    }
    in_order(out);
    return true;
}

bool parse_weatherapi(const Value& doc, double now, std::vector<Hour>& out) {
    out.clear();
    const Value* d = nullptr;
    if (!object_or_empty(&doc, d)) return false;
    const Value* current = nullptr;
    if (!object_or_empty(d->find("current"), current)) return false;
    if (truthy(*current)) {
        long long t = 0;
        const Value& updated = field(*current, "last_updated_epoch");
        if (truthy(updated)) {
            if (!py_int(updated, t)) return false;
        } else {
            t = static_cast<long long>(std::trunc(now));
        }
        const Value* condition = nullptr;
        if (!object_or_empty(current->find("condition"), condition)) return false;
        const Value* is_day = current->find("is_day");
        out.push_back(Hour{static_cast<double>(t), number(field(*current, "temp_c")),
                           weatherapi_symbol(field(*condition, "code"), is_day ? *is_day : Value::make_number(1)),
                           round2(number(field(*current, "precip_mm")).value_or(0.0)), 1, true});
    }
    const Value* f = nullptr;
    if (!object_or_empty(d->find("forecast"), f)) return false;
    const Value& days = field(*f, "forecastday");
    if (truthy(days)) {
        if (!days.is_array()) return false;
        for (const auto& day : days.items()) {
            if (!day.is_object()) return false;
            const Value& hours = field(day, "hour");
            if (!truthy(hours)) continue;
            if (!hours.is_array()) return false;
            for (const auto& h : hours.items()) {
                if (!h.is_object()) return false;
                long long t = 0;
                if (!h.find("time_epoch") || !py_int(h["time_epoch"], t)) return false;
                if (static_cast<double>(t) > now + kAhead) continue;
                const Value* condition = nullptr;
                if (!object_or_empty(h.find("condition"), condition)) return false;
                const Value* is_day = h.find("is_day");
                out.push_back(Hour{static_cast<double>(t), number(field(h, "temp_c")),
                                   weatherapi_symbol(field(*condition, "code"), is_day ? *is_day : Value::make_number(1)),
                                   round2(number(field(h, "precip_mm")).value_or(0.0)), 1, false});
            }
        }
    }
    in_order(out);
    return true;
}

json::Value hours_json(const std::vector<Hour>& hours) {
    Value list = Value::make_array();
    for (const auto& h : hours) {
        Value v = Value::make_object();
        v.set("t", Value::make_number(h.t));
        v.set("temp", h.temp ? Value::make_number(*h.temp) : Value());
        v.set("sym", Value::make_string(h.sym));
        v.set("wet", Value::make_number(h.wet));
        v.set("span", Value::make_number(h.span));
        if (h.now) v.set("now", Value::make_bool(true));
        list.push(v);
    }
    return list;
}

bool hours_from_json(const json::Value& v, std::vector<Hour>& out) {
    out.clear();
    if (!v.is_array()) return false;
    for (const auto& h : v.items()) {
        if (!h.is_object() || !h["t"].is_number()) return false;
        out.push_back(Hour{h["t"].number(), number(h["temp"]), h["sym"].is_string() ? h["sym"].string() : "",
                           h["wet"].is_number() ? h["wet"].number() : 0.0,
                           h["span"].is_number() ? static_cast<int>(h["span"].number()) : 1, h["now"].boolean(false)});
    }
    return true;
}

json::Value summary(const std::vector<Hour>& hours, std::string_view place, double now, std::string_view units) {
    const Hour* current = nullptr;
    for (const auto& h : hours)
        if (h.t <= now) current = &h;
    if (!current && !hours.empty()) current = &hours[0];
    if (!current || !current->temp || std::fabs(current->t - now) > 3 * 3600) return Value();
    std::tm next = local_of(now);
    next.tm_mday += 1;
    next.tm_hour = next.tm_min = next.tm_sec = 0;
    next.tm_isdst = -1;
    const double midnight = static_cast<double>(std::mktime(&next));
    std::vector<Hour> rest, tomorrow;
    for (const auto& h : hours) {
        if (current->t <= h.t && h.t < midnight) rest.push_back(h);
        if (midnight + 6 * 3600 <= h.t && h.t < midnight + 22 * 3600) tomorrow.push_back(h);
    }
    const Symbol s = symbol(current->sym);
    auto deg = [&](double c) { return static_cast<double>(degree(c, units)); };
    Value out = Value::make_object(), now_v = Value::make_object();
    out.set("place", Value::make_string(std::string(place)));
    out.set("units", Value::make_string(std::string(units)));
    now_v.set("temp", Value::make_number(deg(*current->temp)));
    now_v.set("words", Value::make_string(s.words));
    now_v.set("icon", Value::make_string(s.icon));
    out.set("now", now_v);
    out.set("today", rest.size() >= 2 ? day_of(rest, units) : Value());
    out.set("tomorrow", day_of(tomorrow, units));
    return out;
}

std::string describe(const json::Value& s) {
    if (!s.is_object()) return "";
    const Value& now_v = s["now"];
    std::vector<std::string> parts = {
        format("%lld and %s now", static_cast<long long>(now_v["temp"].number()),
               now_v["words"].string().empty() ? "dry" : now_v["words"].string().c_str())};
    const Value& t = s["today"];
    if (t.is_object())
        parts.push_back("the rest of today " + t["words"].string() + ", " + span_of(t) +
                        (t["wet_from"].is_string() ? ", rain likely from about " + t["wet_from"].string() : ""));
    const Value& tm = s["tomorrow"];
    if (tm.is_object()) parts.push_back("tomorrow " + tm["words"].string() + ", " + span_of(tm));
    std::string joined;
    for (size_t i = 0; i < parts.size(); ++i) joined += (i ? "; " : "") + parts[i];
    const std::string place = s["place"].is_string() && !s["place"].string().empty() ? s["place"].string() : "their town";
    return "The weather in " + place + " (degrees " + (s["units"].string() == "fahrenheit" ? "Fahrenheit" : "Celsius") +
           "): " + joined + ".";
}

std::string spoken(const json::Value& s) {
    if (!s.is_object()) return "";
    const Value& now_v = s["now"];
    const Value& t = s["today"];
    const std::string words = now_v["words"].string();
    std::string line = "It's " + say_number(static_cast<long long>(now_v["temp"].number())) + " degrees and " +
                       (words.empty() ? "dry" : words);
    if (t.is_object()) {
        line += ", with a high of " + say_number(static_cast<long long>(t["high"].number()));
        if (t["wet_from"].is_string()) line += " and rain from about " + t["wet_from"].string();
        else if (t["words"].string() != words) line += ", " + t["words"].string() + " later";
    }
    return line + ".";
}

std::string refused(std::string_view provider, int status, std::string_view body, bool& key_refused) {
    const std::string name = provider_name(provider);
    std::optional<double> code;
    Value doc;
    if (json::parse(body.empty() ? "{}" : body, doc) && doc.is_object()) {
        const Value* e = doc.find("error");
        if (!e || !truthy(*e)) {
        } else if (e->is_object()) {
            const Value* c = e->find("code");
            if (c && c->is_number()) code = c->is_bool() ? (c->boolean() ? 1.0 : 0.0) : c->number();
        }
    }
    key_refused = false;
    if (status == 401 || code == 1002.0 || code == 2006.0) {
        key_refused = true;
        return name + " refused the key" +
               (provider == "openweather" ? " (a new OpenWeather key can take a couple of hours to start working)" : "");
    }
    if (code == 2008.0) {
        key_refused = true;
        return name + " has turned this key off";
    }
    if (code == 2007.0) return "this month's calls at " + name + " are used up";
    if (status == 429) return name + " asked the device to slow down";
    return name + " answered " + std::to_string(status);
}

std::optional<ZoneInfo> zone_info(std::string_view zone, const std::vector<std::string_view>& tables) {
    if (zone.empty()) return std::nullopt;
    for (std::string_view table : tables) {
        for (const auto& line : split(table, '\n')) {
            if (line.rfind('#', 0) == 0) continue;
            const auto parts = split(line, '\t');
            if (parts.size() < 3 || parts[2] != zone) continue;
            const std::string& coords = parts[1];
            const size_t plus = coords.rfind('+'), minus = coords.rfind('-');
            const size_t at = plus == std::string::npos ? minus : minus == std::string::npos ? plus : std::max(plus, minus);
            const auto lat = at == std::string::npos || at == 0 ? std::nullopt : degrees(std::string_view(coords).substr(0, at), 2);
            const auto lon = lat ? degrees(std::string_view(coords).substr(at), 3) : std::nullopt;
            if (!lat || !lon) break;   // a line Python could not read: it gives up on this table, for the next
            ZoneInfo info;
            const size_t slash = zone.rfind('/');
            info.name = std::string(slash == std::string_view::npos ? zone : zone.substr(slash + 1));
            std::replace(info.name.begin(), info.name.end(), '_', ' ');
            info.latitude = round2(*lat);
            info.longitude = round2(*lon);
            info.countries = split(parts[0], ',');
            return info;
        }
    }
    return std::nullopt;
}

std::string guess_units(std::string_view zone, const std::vector<std::string_view>& tables) {
    if (const auto info = zone_info(zone, tables))
        for (const auto& c : info->countries)
            if (fahrenheit().count(c)) return "fahrenheit";
    return "celsius";
}

bool guess_12_hour(std::string_view zone, const std::vector<std::string_view>& tables) {
    if (const auto info = zone_info(zone, tables))
        for (const auto& c : info->countries)
            if (twelve_hour().count(c)) return true;
    return false;
}

// ----- the towns

void Places::load() {
    if (loaded_) return;
    loaded_ = true;
    // A gzip file: its header, then deflate (RFC 1952).
    if (gz_.size() < 18 || gz_[0] != 0x1f || gz_[1] != 0x8b || gz_[2] != 8) return;
    size_t at = 10;
    const uint8_t flags = gz_[3];
    if (flags & 4) at += 2 + (gz_[10] | gz_[11] << 8);
    if (flags & 8)
        while (at < gz_.size() && gz_[at++]) {}
    if (flags & 16)
        while (at < gz_.size() && gz_[at++]) {}
    if (flags & 2) at += 2;
    if (at >= gz_.size()) return;
    size_t size = 0;
    void* raw = tinfl_decompress_mem_to_heap(gz_.data() + at, gz_.size() - at, &size, 0);
    if (!raw) return;
    const std::string text(static_cast<const char*>(raw), size);
    mz_free(raw);
    for (const auto& line : split(text, '\n')) {
        if (line.empty() || line[0] == '#') continue;
        const auto parts = split(line, '\t');
        if (line[0] == '@') {
            if (parts.size() == 2) countries_[parts[0].substr(1)] = parts[1];
            continue;
        }
        if (parts.size() != 7) continue;
        char* end = nullptr;
        const double lat = std::strtod(parts[3].c_str(), &end);
        if (!end || *end) continue;
        const double lon = std::strtod(parts[4].c_str(), &end);
        if (!end || *end || !digits_only(parts[5])) continue;
        rows_.push_back(Row{parts[0], parts[1], parts[2], parts[6], fold(parts[0]), lat, lon, std::strtoll(parts[5].c_str(), nullptr, 10)});
    }
}

size_t Places::countries() {
    std::lock_guard lock(mutex_);
    load();
    return countries_.size();
}

void Places::each(const std::function<void(const std::string& name, const std::string& folded)>& f) {
    std::lock_guard lock(mutex_);
    load();
    for (const auto& row : rows_) f(row.name, row.folded);
}

json::Value Places::place(const Row& row) {
    const auto it = countries_.find(row.country);
    const std::string country = it == countries_.end() ? row.country : it->second;
    std::string label;
    for (const std::string& p : {row.name, row.region, country})
        if (!p.empty()) label += (label.empty() ? "" : ", ") + p;
    Value v = Value::make_object();
    v.set("name", Value::make_string(row.name));
    v.set("region", Value::make_string(row.region));
    v.set("country", Value::make_string(country));
    v.set("latitude", Value::make_number(row.latitude));
    v.set("longitude", Value::make_number(row.longitude));
    v.set("label", Value::make_string(label));
    return v;
}

std::vector<json::Value> Places::search(std::string_view query, std::string_view zone,
                                        const std::vector<std::string_view>& tables, size_t limit) {
    std::u32string q = to_u32(query);
    if (q.size() > 80) q.resize(80);
    const auto pieces = split(to_utf8(q), ',');
    const std::string name = fold(pieces[0]);
    std::vector<std::string> narrow;
    for (size_t i = 1; i < pieces.size(); ++i)
        if (const std::string n = fold(pieces[i]); !n.empty()) narrow.push_back(n);
    if (to_u32(name).size() < 2) return {};
    std::lock_guard lock(mutex_);
    load();
    const auto info = zone_info(zone, tables);
    const std::set<std::string> countries = info ? std::set<std::string>(info->countries.begin(), info->countries.end())
                                                 : std::set<std::string>();
    using Key = std::tuple<bool, bool, bool, int64_t>;
    std::vector<std::pair<Key, const Row*>> found;
    for (const auto& row : rows_) {
        if (row.folded.rfind(name, 0) != 0) continue;
        if (!narrow.empty()) {
            const auto c = countries_.find(row.country);
            std::string code = row.country;
            for (auto& ch : code) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const std::string where = fold(row.region) + " " + fold(c == countries_.end() ? "" : c->second) + " " + code;
            if (!std::all_of(narrow.begin(), narrow.end(), [&](const std::string& n) { return where.find(n) != std::string::npos; }))
                continue;
        }
        found.emplace_back(Key{row.folded == name, !zone.empty() && row.zone == zone, countries.count(row.country) > 0, row.people}, &row);
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<json::Value> out;
    for (size_t i = 0; i < found.size() && i < limit; ++i) out.push_back(place(*found[i].second));
    return out;
}

// ----- the forecast

std::string Weather::provider(const json::Value& settings) {
    const Value& w = field(settings, "weather");
    const Value& chosen = w.is_object() ? field(w, "provider") : Value();
    const std::string p = chosen.is_string() ? chosen.string() : "";
    return p == "openweather" || p == "weatherapi" ? p : "";
}

bool Weather::on(const json::Value& settings) {
    const std::string p = provider(settings);
    return !p.empty() && !secret_(p).empty();
}

json::Value Weather::place(const json::Value& settings, std::string_view zone) {
    const Value& w = field(settings, "weather");
    const Value& chosen = w.is_object() ? field(w, "place") : Value();
    const Value& lat = field(chosen, "latitude");
    const Value& lon = field(chosen, "longitude");
    Value out = Value::make_object();
    if (lat.is_number() && !lat.is_bool() && lon.is_number() && !lon.is_bool()) {
        const Value& n = field(chosen, "name");
        const std::string name = truthy(n) ? (n.is_string() ? n.string() : json::dump(n)) : "your town";
        const Value& l = field(chosen, "label");
        out.set("name", Value::make_string(name));
        out.set("label", Value::make_string(truthy(l) ? (l.is_string() ? l.string() : json::dump(l)) : name));
        out.set("latitude", Value::make_number(lat.number()));
        out.set("longitude", Value::make_number(lon.number()));
        out.set("from", Value::make_string("chosen"));
        return out;
    }
    if (const auto info = zone_info(zone, tables_)) {
        out.set("name", Value::make_string(info->name));
        out.set("label", Value::make_string(info->name + " (the time zone's city)"));
        out.set("latitude", Value::make_number(info->latitude));
        out.set("longitude", Value::make_number(info->longitude));
        out.set("from", Value::make_string("time zone"));
        return out;
    }
    return Value();
}

std::string Weather::units(const json::Value& settings, std::string_view zone) {
    const Value& w = field(settings, "weather");
    const Value& u = w.is_object() ? field(w, "units") : Value();
    if (u.is_string() && (u.string() == "celsius" || u.string() == "fahrenheit")) return u.string();
    return guess_units(zone, tables_);
}

std::string Weather::kept_for(const json::Value& settings, std::string_view zone) {
    const std::string p = provider(settings);
    const std::string key = p.empty() ? "" : secret_(p);
    if (key.empty()) return "";
    const Value pl = place(settings, zone);
    if (!pl.is_object()) return "";
    const std::string print = crypto::hex(crypto::sha256(p + ":" + key)).substr(0, 12);
    return format("%s|%s|%.2f,%.2f", p.c_str(), print.c_str(), pl["latitude"].number(), pl["longitude"].number());
}

json::Value Weather::saved() {
    std::string text;
    Value v;
    if (!files::read(path_, text) || !json::parse(text, v) || !v.is_object()) return Value::make_object();
    return v;
}

json::Value Weather::cached(const json::Value& settings, std::string_view zone, double t) {
    const std::string kept = kept_for(settings, zone);
    const Value data = saved();
    if (kept.empty() || !data["key"].is_string() || data["key"].string() != kept || !truthy(data["hours"]) ||
        t - data["fetched"].number(0) > kKeep)
        return Value();
    return data;
}

bool Weather::due(const json::Value& settings, std::string_view zone, double t) {
    const std::string kept = kept_for(settings, zone);
    if (kept.empty()) return false;
    const Value data = saved();
    if (data["failed_key"].is_string() && data["failed_key"].string() == kept &&
        t < data["failed"].number(0) + (truthy(data["key_refused"]) ? kKeyRetry : kRetry))
        return false;
    return !(data["key"].is_string() && data["key"].string() == kept) || t >= data["fetched"].number(0) + kRefresh;
}

std::string Weather::problem(const json::Value& settings, std::string_view zone) {
    const Value data = saved();
    const std::string kept = kept_for(settings, zone);
    const bool same = data["key"].is_string() && data["key"].string() == kept;
    if (!kept.empty() && data["failed_key"].is_string() && data["failed_key"].string() == kept &&
        data["failed"].number(0) > (same ? data["fetched"].number(0) : 0.0))
        return data["problem"].is_string() ? data["problem"].string() : "";
    return "";
}

json::Value Weather::refresh(const json::Value& settings, std::string_view zone, double t, const std::atomic<bool>& stop) {
    if (kept_for(settings, zone).empty()) return Value();
    std::lock_guard lock(lock_);
    if (!due(settings, zone, t)) return cached(settings, zone, t);
    const std::string p = provider(settings);
    const Value pl = place(settings, zone);
    const std::string kept = kept_for(settings, zone);
    Value data = saved();
    ++asks;
    const std::string name = provider_name(p);
    const std::string key = secret_(p);
    // Each ask: the reply as JSON, or why not (the device's own words: never the address, which holds the key).
    struct Failed {
        std::string problem;
        bool key_refused = false;
    };
    auto ask = [&](const std::string& url, Value& doc) -> std::optional<Failed> {
        Request r;
        r.method = "GET";
        r.url = url;
        r.headers = {{"Accept", "application/json"}, {"User-Agent", "CompanionDevice/" + version_}};
        std::string body;
        const Answer a = fetch(net_, r, body, stop, kLargest + 1);
        if (a.status == 0) return Failed{name + " could not be reached: is the device on the internet?"};
        if (body.size() > kLargest) return Failed{"the forecast is larger than expected"};
        if (a.status != 200) {
            Failed f;
            f.problem = refused(p, a.status, body, f.key_refused);
            return f;
        }
        if (!json::parse(body, doc)) return Failed{name + " sent something unexpected"};
        return std::nullopt;
    };
    std::vector<Hour> hours;
    std::optional<Failed> failed;
    const std::string lat = format("%.2f", pl["latitude"].number()), lon = format("%.2f", pl["longitude"].number());
    if (p == "openweather") {
        const std::string query = "?lat=" + lat + "&lon=" + lon + "&units=metric&appid=" + quote(key);
        Value current, forecast;
        failed = ask("https://api.openweathermap.org/data/2.5/weather" + query, current);
        if (!failed) failed = ask("https://api.openweathermap.org/data/2.5/forecast" + query, forecast);
        if (!failed && !parse_openweather(current, forecast, t, hours)) failed = Failed{name + " sent something unexpected"};
    } else {
        Value doc;
        failed = ask("https://api.weatherapi.com/v1/forecast.json?key=" + quote(key) + "&q=" + lat + "," + lon +
                         "&days=2&aqi=no&alerts=no",
                     doc);
        if (!failed && !parse_weatherapi(doc, t, hours)) failed = Failed{name + " sent something unexpected"};
    }
    if (!failed && std::none_of(hours.begin(), hours.end(), [](const Hour& h) { return h.temp.has_value(); }))
        failed = Failed{name + " sent a forecast with no temperatures"};
    if (failed) {
        data.set("failed", Value::make_number(t));
        data.set("failed_key", Value::make_string(kept));
        data.set("problem", Value::make_string(failed->problem));
        data.set("key_refused", Value::make_bool(failed->key_refused));
    } else {
        data = Value::make_object();
        data.set("key", Value::make_string(kept));
        data.set("place", pl["name"]);
        data.set("provider", Value::make_string(p));
        data.set("fetched", Value::make_number(t));
        data.set("hours", hours_json(hours));
    }
    files::write(path_, json::dump(data));
    return cached(settings, zone, t);
}

json::Value Weather::now(const json::Value& settings, std::string_view zone, double t) {
    const Value forecast = cached(settings, zone, t);
    if (!forecast.is_object()) return Value();
    std::vector<Hour> hours;
    hours_from_json(forecast["hours"], hours);
    return summary(hours, forecast["place"].is_string() ? forecast["place"].string() : "", t, units(settings, zone));
}

}  // namespace lite::core::weather
