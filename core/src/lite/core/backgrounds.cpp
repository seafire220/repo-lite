#include "lite/core/backgrounds.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "lite/core/crypto.hpp"
#include "lite/core/day.hpp"
#include "lite/core/files.hpp"
#include "lite/core/speech_text.hpp"

namespace lite::core::backgrounds {

using json::Value;

const std::vector<Named> kBuiltin = {{"studio", "Studio"},       {"dawn", "Soft morning"}, {"day", "Clear sky"},
                                     {"sunset", "Sunset"},       {"night", "Starry night"}, {"room", "Cosy room"},
                                     {"blossom", "Blossom"},     {"paper", "Paper"}};
const std::vector<Named> kFestive = {{"party", "Party"},           {"fireworks", "Fireworks"}, {"hearts", "Hearts"},
                                     {"spooky", "Halloween night"}, {"snowy", "Snowy lights"},  {"spring", "Spring"}};
const std::vector<Named> kSpecial = {{"auto", "Changes with the time of day"},
                                     {"none", "None (a plain dark colour)"},
                                     {"photos", "Your pictures, one after another"}};

namespace {

bool in(const std::vector<Named>& list, std::string_view id) {
    return std::any_of(list.begin(), list.end(), [&](const Named& n) { return id == n.id; });
}

// Standard's ID: [a-z0-9_]{1,48}
bool valid_id(std::string_view id) {
    if (id.empty() || id.size() > 48) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

const char* auto_picture(int hour) {
    const std::string_view part = part_of_day(hour);
    return part == "morning" ? "dawn" : part == "afternoon" ? "day" : part == "evening" ? "sunset" : "night";
}

}  // namespace

const char* part_of_day(int hour) {
    return 5 <= hour && hour < 12 ? "morning" : 12 <= hour && hour < 17 ? "afternoon" : 17 <= hour && hour < 21 ? "evening" : "night";
}

bool builtin(std::string_view id) { return in(kBuiltin, id) || in(kFestive, id); }
bool festive(std::string_view id) { return in(kFestive, id); }

bool clean_jpeg(std::string_view data, std::string& out, int& width, int& height, std::string& why) {
    auto u8 = [&](size_t i) { return static_cast<unsigned char>(data[i]); };
    if (data.size() > kMaxBytes)
        return why = "the picture is too large (" + std::to_string(data.size() >> 20) + " MB; at most " + std::to_string(kMaxBytes >> 20) + " MB)", false;
    if (data.size() < 4 || u8(0) != 0xFF || u8(1) != 0xD8)
        return why = "this is not a JPEG picture: the settings page turns other pictures into one", false;
    out.assign(data.substr(0, 2));
    width = height = 0;
    size_t i = 2;
    while (i + 4 <= data.size()) {
        if (u8(i) != 0xFF) return why = "the JPEG picture is damaged", false;
        const unsigned marker = u8(i + 1);
        if (marker == 0xFF) {   // fill
            ++i;
            continue;
        }
        if (marker == 0xD9) break;   // the end, before any picture
        const size_t length = static_cast<size_t>(u8(i + 2)) << 8 | u8(i + 3);
        if (length < 2 || i + 2 + length > data.size()) return why = "the JPEG picture is damaged", false;
        const std::string_view segment = data.substr(i, 2 + length);
        const bool frame = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (frame) {
            // Baseline or progressive Huffman, as the board's decoder (and every camera and browser) makes them.
            if (marker != 0xC0 && marker != 0xC1 && marker != 0xC2)
                return why = "this kind of JPEG picture (lossless or arithmetic-coded) cannot be shown: the settings page turns it into one that can", false;
            if (length < 8) return why = "the JPEG picture is damaged", false;
            height = u8(i + 5) << 8 | u8(i + 6);
            width = u8(i + 7) << 8 | u8(i + 8);
            const int components = u8(i + 9);
            if (components != 1 && components != 3)
                return why = "this JPEG picture's colours (CMYK) cannot be shown: the settings page turns it into one that can", false;
        }
        // What a camera or an editor stores with the picture is left out (only JFIF's and Adobe's markers stay).
        const bool metadata = (marker >= 0xE1 && marker <= 0xEF && marker != 0xEE) || marker == 0xFE;
        if (!metadata) out.append(segment);
        i += 2 + length;
        if (marker == 0xDA) {   // the picture's data, to the end, as it is
            out.append(data.substr(i));
            break;
        }
    }
    if (!width || !height) return why = "the JPEG picture is damaged (it has no picture in it)", false;
    if (static_cast<uint64_t>(width) * static_cast<uint64_t>(height) > 60'000'000ull)
        return why = "the picture has too many pixels (at most 60 million)", false;
    if (std::min(width, height) < kSmallest)
        return why = "the picture is too small (at least " + std::to_string(kSmallest) + " pixels on each side)", false;
    if (std::max(width, height) > kLongest)
        return why = "the picture is larger than the device keeps (" + std::to_string(std::max(width, height)) + " pixels on its longest side; at most " +
                     std::to_string(kLongest) + "): add it from the settings page, which makes it smaller", false;
    return true;
}

Store::Store(std::string folder, std::string builtin_folder)
    : folder_(std::move(folder)), builtin_folder_(std::move(builtin_folder)), index_path_(files::join(folder_, "backgrounds.json")) {}

Value Store::index_locked() {
    Value out = Value::make_object();
    std::string text;
    Value data;
    if (!files::read(index_path_, text) || !json::parse(text, data) || !data.is_object()) return out;
    for (const auto& [id, entry] : data.members())
        if (valid_id(id) && entry.is_object() && files::exists(files::join(folder_, id + ".jpg"))) out.set(id, entry);
    return out;
}

Value Store::index() {
    std::lock_guard lock(mutex_);
    return index_locked();
}

namespace {

// The owner's pictures in the order they were added: for the photo frame, then by id; for the settings page, as
// Standard sorts each (the page's keeps the file's order among pictures added at the same moment).
std::vector<std::pair<std::string, Value>> by_added(const Value& index, bool then_by_id) {
    std::vector<std::pair<std::string, Value>> out;
    for (const auto& [id, entry] : index.members()) out.emplace_back(id, entry);
    std::stable_sort(out.begin(), out.end(), [then_by_id](const auto& a, const auto& b) {
        const double x = a.second["added"].number(0), y = b.second["added"].number(0);
        return x != y ? x < y : then_by_id && a.first < b.first;
    });
    return out;
}

// Python's float floor division (a // b), exactly as Python works it out (float_divmod).
double py_floordiv(double a, double b) {
    double mod = std::fmod(a, b);
    double div = (a - mod) / b;
    if (mod != 0 && ((b < 0) != (mod < 0))) div -= 1.0;
    if (div == 0) return std::copysign(0.0, a / b);
    double floordiv = std::floor(div);
    if (div - floordiv > 0.5) floordiv += 1.0;
    return floordiv;
}

}  // namespace

Value Store::pictures() {
    Value out = Value::make_array();
    auto add = [&](const char* id, const std::string& title, const char* kind) {
        Value one = Value::make_object();
        one.set("id", Value::make_string(id));
        one.set("title", Value::make_string(title));
        one.set("kind", Value::make_string(kind));
        out.push(one);
        return &out;
    };
    for (const auto& n : kSpecial) add(n.id, n.title, "special");
    for (const auto& n : kBuiltin) add(n.id, n.title, "builtin");
    for (const auto& n : kFestive) add(n.id, n.title, "festive");
    for (const auto& [id, entry] : by_added(index(), false)) {
        Value one = Value::make_object();
        one.set("id", Value::make_string(id));
        one.set("title", Value::make_string(entry["title"].is_string() && !entry["title"].string().empty() ? entry["title"].string() : "My picture"));
        one.set("kind", Value::make_string("yours"));
        one.set("added", entry["added"]);
        out.push(one);
    }
    return out;
}

bool Store::known(std::string_view choice) {
    return in(kSpecial, choice) || builtin(choice) || (valid_id(choice) && index().find(std::string(choice)));
}

std::string Store::resolve(std::string_view choice, int hour, double now, double every) {
    if (choice == "photos") {
        const auto mine = by_added(index(), true);
        if (!mine.empty()) {
            const double minutes = std::max(1.0, every > 0 ? every : 10.0);
            const auto step = static_cast<long long>(py_floordiv(now, minutes * 60));
            return mine[static_cast<size_t>(step % static_cast<long long>(mine.size()))].first;
        }
        choice = "auto";
    }
    if (choice == "auto") return auto_picture(hour);
    if (builtin(choice)) return std::string(choice);
    if (valid_id(choice) && index().find(std::string(choice))) return std::string(choice);
    return "";
}

std::string Store::path(std::string_view picture) {
    if (builtin(picture)) {
        const std::string p = files::join(builtin_folder_, std::string(picture) + ".jpg");
        return files::exists(p) ? p : "";
    }
    if (valid_id(picture) && index().find(std::string(picture))) return files::join(folder_, std::string(picture) + ".jpg");
    return "";
}

bool Store::add(std::string_view data, std::string_view title, double now, std::string& id, std::string& why) {
    std::string clean;
    int width = 0, height = 0;
    if (!clean_jpeg(data, clean, width, height, why)) return false;
    std::lock_guard lock(mutex_);
    Value index = index_locked();
    if (static_cast<int>(index.size()) >= kMaxPictures)
        return why = "there can be at most " + std::to_string(kMaxPictures) + " pictures of your own; remove one first", false;
    // Standard's name: the title, lower case, anything but letters and digits an underscore, then four hex digits.
    std::string name;
    for (char c : std::string(title.empty() ? "my picture" : title)) {
        const char l = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        const bool keep = (l >= 'a' && l <= 'z') || (l >= '0' && l <= '9');
        if (keep) name += l;
        else if (name.empty() || name.back() != '_') name += '_';
    }
    while (!name.empty() && name.front() == '_') name.erase(name.begin());
    while (!name.empty() && name.back() == '_') name.pop_back();
    if (name.size() > 30) name.resize(30);
    if (name.empty()) name = "my_picture";
    uint8_t token[2];
    crypto::random_bytes(token);
    char hex[5];
    std::snprintf(hex, sizeof hex, "%02x%02x", token[0], token[1]);
    id = "my_" + name + "_" + hex;
    files::make_dirs(folder_);
    if (!files::write(files::join(folder_, id + ".jpg"), clean)) return why = "the picture could not be kept on the card", false;
    std::u32string kept = to_u32(py_words(title));
    if (kept.size() > 60) kept.resize(60);
    Value entry = Value::make_object();
    entry.set("title", Value::make_string(kept.empty() ? "My picture" : to_utf8(kept)));
    entry.set("added", Value::make_number(std::floor(now)));
    index.set(id, entry);
    files::write(index_path_, json::dump(index));
    return true;
}

bool Store::remove(std::string_view picture) {
    std::lock_guard lock(mutex_);
    Value index = index_locked();
    if (!valid_id(picture) || !index.find(std::string(picture))) return false;
    Value kept = Value::make_object();
    for (const auto& [id, entry] : index.members())
        if (id != picture) kept.set(id, entry);
    files::remove(files::join(folder_, std::string(picture) + ".jpg"));
    files::write(index_path_, json::dump(kept));
    return true;
}

Store::Choice Store::choice_for(const Value& settings, const Value& character) {
    const Value& standard = settings["background"];
    const Value& own = character["background"];
    Choice c;
    const bool own_choice = own["choice"].is_string() && own["choice"].string() != "default";
    c.choice = own_choice ? own["choice"].string() : standard["choice"].is_string() ? standard["choice"].string() : "auto";
    if (!known(c.choice)) c.choice = "auto";
    c.dim = own["dim"].is_number() ? own["dim"].number() : standard["dim"].number(0.0);
    c.parallax = day::truthy(standard.find("parallax"), true);
    return c;
}

Value Store::stage_spec(const Value& settings, const Value& character, int hour, std::string_view festive_picture, double now) {
    const Choice c = choice_for(settings, character);
    const double every = settings["background"]["every"].number(10);
    const std::string picture = festive(festive_picture) && c.choice != "none" ? std::string(festive_picture) : resolve(c.choice, hour, now, every);
    if (picture.empty()) return Value();
    const std::string file = path(picture);
    if (file.empty()) return Value();
    Value spec = Value::make_object();
    spec.set("path", Value::make_string(file));
    // round(min(max(dim, 0), 0.8), 2), as Standard sends it
    char rounded[32];
    std::snprintf(rounded, sizeof rounded, "%.2f", std::min(std::max(c.dim, 0.0), 0.8));
    spec.set("dim", Value::make_number(std::strtod(rounded, nullptr)));
    spec.set("parallax", Value::make_number(c.parallax ? 1.0 : 0.0));
    return spec;
}

}  // namespace lite::core::backgrounds
