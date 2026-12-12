// The weather where the owner lives, as Standard keeps it (the main project's core/companion/weather.py): for the
// character's instructions, a wake-up, and the clock on the screen. From a service the owner chooses (OpenWeather
// or WeatherAPI.com) with their own key, kept with the other keys. Only the place's latitude and longitude, rounded to
// two decimals, and the key go to the service; the forecast is kept on the card and asked for again at most every
// half an hour, used for six hours if the internet is down; a refused key is not tried again for an hour unless the
// owner saves a new one. The place is chosen from Standard's list of towns, searched on the device.
//
// Checked against a recording of Standard's own (fixtures/weather.json).
#pragma once

#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "lite/core/net.hpp"
#include "lite/json.hpp"

namespace lite::core::weather {

constexpr double kRefresh = 30 * 60, kRetry = 10 * 60, kKeyRetry = 3600, kKeep = 6 * 3600, kAhead = 3 * 86400;
constexpr size_t kLargest = 2 << 20;   // bytes; a forecast is about 40 KB
constexpr double kWet = 0.3;           // millimetres in an hour that count as a wet hour

// Text for matching names: no accents, no capitals, letters and digits only, single spaces (Standard's fold).
std::string fold(std::string_view text);

// The weather in the device's own names (MET Norway's symbols): words, a picture, how much it matters in a summary.
struct Symbol {
    std::string words, icon;
    double weight = 0;
};
Symbol symbol(std::string_view code);
std::string openweather_symbol(const json::Value& condition, std::string_view icon);
std::string weatherapi_symbol(const json::Value& condition, const json::Value& is_day);

// An hour of the forecast: when, °C (none when the service gave none), the weather, millimetres an hour, hours it
// holds for, and whether it is the observation of now.
struct Hour {
    double t = 0;
    std::optional<double> temp;
    std::string sym;
    double wet = 0;
    int span = 1;
    bool now = false;
};
// Each service's replies read into hours; false when they are not what the service sends.
bool parse_openweather(const json::Value& current, const json::Value& forecast, double now, std::vector<Hour>& out);
bool parse_weatherapi(const json::Value& doc, double now, std::vector<Hour>& out);
json::Value hours_json(const std::vector<Hour>& hours);
bool hours_from_json(const json::Value& v, std::vector<Hour>& out);

// The weather summed up: now, the rest of today, tomorrow (Standard's summary, as JSON the page shows); null when
// there is nothing current enough.
json::Value summary(const std::vector<Hour>& hours, std::string_view place, double now, std::string_view units);
std::string describe(const json::Value& s);   // the sentence for the character's instructions
std::string spoken(const json::Value& s);     // a short line to say aloud

// Why a service said no, in the device's own words; `key_refused` when it was the key.
std::string refused(std::string_view provider, int status, std::string_view body, bool& key_refused);

// A time zone's main city and its countries, from the zone tables' text (zone1970.tab, then zone.tab).
struct ZoneInfo {
    std::string name;
    double latitude = 0, longitude = 0;
    std::vector<std::string> countries;
};
std::optional<ZoneInfo> zone_info(std::string_view zone, const std::vector<std::string_view>& tables);
std::string guess_units(std::string_view zone, const std::vector<std::string_view>& tables);
bool guess_12_hour(std::string_view zone, const std::vector<std::string_view>& tables);

// The towns kept on the device (Standard's list, GeoNames, gzipped), to find the owner's by name.
class Places {
public:
    explicit Places(std::span<const uint8_t> gz) : gz_(gz) {}
    // Towns whose name starts with what was typed, best first (Standard's order); "Perth, Scotland" narrows.
    std::vector<json::Value> search(std::string_view query, std::string_view zone, const std::vector<std::string_view>& tables,
                                    size_t limit = 8);
    size_t countries();
    // Every town's name and its folded form, in the list's order (for checks).
    void each(const std::function<void(const std::string& name, const std::string& folded)>& f);

private:
    struct Row {
        std::string name, region, country, zone, folded;
        double latitude, longitude;
        int64_t people;
    };
    std::span<const uint8_t> gz_;
    std::mutex mutex_;
    bool loaded_ = false;
    std::vector<Row> rows_;
    std::map<std::string, std::string> countries_;
    void load();
    json::Value place(const Row& row);
};

// The forecast for the owner's place, from the service they chose, asked for when due and kept in DATA/weather.json.
class Weather {
public:
    using Secret = std::function<std::string(const std::string& name)>;
    Weather(std::string data_dir, Net& net, Secret secret, std::vector<std::string_view> tables, std::string version)
        : path_(data_dir + "/weather.json"), net_(net), secret_(std::move(secret)), tables_(std::move(tables)),
          version_(std::move(version)) {}

    static std::string provider(const json::Value& settings);   // "" when none is chosen
    bool on(const json::Value& settings);                        // a service chosen, and its key saved
    json::Value place(const json::Value& settings, std::string_view zone);   // {"name", "label", ...} or null
    std::string units(const json::Value& settings, std::string_view zone);
    // The forecast kept, while fresh enough and for what is chosen now (asks nothing); null otherwise.
    json::Value cached(const json::Value& settings, std::string_view zone, double now);
    bool due(const json::Value& settings, std::string_view zone, double now);
    std::string problem(const json::Value& settings, std::string_view zone);   // why the last ask failed, or ""
    // Ask for the forecast if it is due; the forecast to use now (null when none).
    json::Value refresh(const json::Value& settings, std::string_view zone, double now, const std::atomic<bool>& stop);
    // The weather summed up from the kept forecast, or null.
    json::Value now(const json::Value& settings, std::string_view zone, double now);
    int asks = 0;   // how many times a service was asked (tests)

private:
    std::string path_;
    Net& net_;
    Secret secret_;
    std::vector<std::string_view> tables_;
    std::string version_;
    std::mutex lock_;
    std::string kept_for(const json::Value& settings, std::string_view zone);
    json::Value saved();
};

}  // namespace lite::core::weather
