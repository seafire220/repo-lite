#include "lite/director/commands.hpp"

#include "lite/director/motion.hpp"

#include <algorithm>
#include <cmath>

namespace lite {

namespace {

constexpr float DEFAULT_EASE = 0.25f;

bool whole(const json::Value& v, uint64_t& out) {
    double d = v.number(-1.0);
    if (!v.is_number() || d < 0.0 || d != std::floor(d) || d > 1e15) return false;
    out = static_cast<uint64_t>(d);
    return true;
}

bool parse_performance(const json::Value& v, Performance& perf, std::string& error) {
    if (!v["syllables"].is_string()) return error = "\"perform\" needs \"syllables\"", false;
    const std::string& s = v["syllables"].string();
    if (s.size() > 2000 || !std::all_of(s.begin(), s.end(), [](char c) { return std::string_view("aeiou").find(c) != std::string_view::npos; }))
        return error = "\"syllables\" must be letters a, e, i, o and u", false;
    perf.syllables = s;
    perf.events.clear();
    for (const auto& e : v["events"].items()) {
        if (!e.is_array() || e.size() != 3) return error = "each event is [syllable, gesture, strength]", false;
        uint64_t at;
        if (!whole(e[0], at)) return error = "an event's syllable must be a number", false;
        if (!e[1].is_string()) return error = "an event names a gesture", false;
        if (!e[2].is_number()) return error = "an event's strength must be a number", false;
        perf.events.emplace_back(static_cast<size_t>(at), e[1].string(), std::clamp(static_cast<float>(e[2].number()), 0.0f, 1.5f));
    }
    return true;
}

}  // namespace

bool parse_command_line(std::string_view line, std::optional<float>& at, std::vector<Command>& out, std::string& error) {
    json::Value v;
    std::string why;
    at.reset();
    out.clear();
    if (!json::parse(line, v, &why)) return error = "not valid JSON: " + why, false;
    if (!v.is_object()) return error = "a command must be a JSON object", false;
    float ease = DEFAULT_EASE, intensity = 1.0f;
    if (const json::Value* e = v.find("ease")) {
        if (!e->is_number() || e->number() < 0.0) return error = "\"ease\" must be a number of seconds, 0 or more", false;
        ease = static_cast<float>(e->number());
    }
    if (const json::Value* i = v.find("intensity")) {
        if (!i->is_number() || i->number() < 0.0 || i->number() > 1.0) return error = "\"intensity\" must be between 0 and 1", false;
        intensity = static_cast<float>(i->number());
    }
    std::vector<const std::pair<std::string, json::Value>*> members;
    for (const auto& m : v.members()) members.push_back(&m);
    std::stable_sort(members.begin(), members.end(), [](auto* a, auto* b) { return a->first < b->first; });
    for (const auto* member : members) {
        const std::string& key = member->first;
        const json::Value& val = member->second;
        Command c;
        c.ease = ease;
        if (key == "at") {
            if (!val.is_number()) return error = "\"at\" must be a number", false;
            at = static_cast<float>(val.number());
            continue;
        } else if (key == "ease" || key == "intensity") {
            continue;
        } else if (key == "emotion" || key == "gesture") {
            if (!val.is_string()) return error = "\"" + key + "\" must be a name", false;
            c.kind = key == "emotion" ? Command::Kind::Emotion : Command::Kind::Gesture;
            c.name = val.string();
            c.a = intensity;
        } else if (key == "random_gestures") {
            if (!val.is_bool()) return error = "\"random_gestures\" must be true or false", false;
            c.kind = Command::Kind::RandomGestures;
            c.on = val.boolean();
        } else if (key == "set") {
            if (!val.is_object()) return error = "\"set\" must be an object of parameter names and values", false;
            std::vector<const std::pair<std::string, json::Value>*> items;
            for (const auto& m : val.members()) items.push_back(&m);
            std::stable_sort(items.begin(), items.end(), [](auto* a, auto* b) { return a->first < b->first; });
            for (const auto* item : items) {
                Command s;
                s.ease = ease;
                s.name = item->first;
                if (item->second.is_null()) {
                    s.kind = Command::Kind::Unset;
                } else if (item->second.is_number()) {
                    s.kind = Command::Kind::Set;   // as Standard: a number is x, with y at 0
                    s.a = static_cast<float>(item->second.number());
                    s.b = 0.0f;
                } else if (item->second.is_array() && item->second.size() == 2 && item->second[0].is_number() &&
                           item->second[1].is_number()) {
                    s.kind = Command::Kind::Set;   // [x, y]
                    s.a = static_cast<float>(item->second[0].number());
                    s.b = static_cast<float>(item->second[1].number());
                } else {
                    return error = "a \"set\" value must be a number, [x, y] or null", false;
                }
                out.push_back(std::move(s));
            }
            continue;
        } else if (key == "clear" || key == "poke" || key == "blink" || key == "describe" || key == "quit") {
            if (!val.boolean(false)) continue;   // only true asks for it
            c.kind = key == "clear" ? Command::Kind::ClearAll : key == "poke" ? Command::Kind::Poke
                   : key == "blink" ? Command::Kind::Blink : key == "describe" ? Command::Kind::Describe : Command::Kind::Quit;
        } else if (key == "mouth") {
            if (!val.is_number()) return error = "\"mouth\" must be a number", false;
            c.kind = Command::Kind::Mouth;
            c.a = static_cast<float>(val.number());
        } else if (key == "syllable") {
            uint64_t k;
            if (!whole(val, k)) return error = "\"syllable\" must be a number", false;
            c.kind = Command::Kind::Syllable;
            c.index = static_cast<size_t>(k);
        } else if (key == "perform") {
            c.kind = Command::Kind::Perform;
            if (!parse_performance(val, c.perf, error)) return false;
        } else if (key == "clock") {
            if (!val.is_number() || val.number() < 0.0 || val.number() >= 24.0) return error = "\"clock\" must be the hour, 0 to 24", false;
            c.kind = Command::Kind::Clock;
            c.a = static_cast<float>(val.number());
        } else if (key == "heard") {
            if (!val.is_number()) return error = "\"heard\" must be a number", false;
            c.kind = Command::Kind::Heard;
            c.a = static_cast<float>(std::clamp(val.number(), 0.0, 1.0));
        } else if (key == "temperament") {
            if (!val["energy"].is_number()) return error = "\"temperament\" needs \"energy\"", false;
            if (!val["expressiveness"].is_number()) return error = "\"temperament\" needs \"expressiveness\"", false;
            c.kind = Command::Kind::Temperament;
            c.a = static_cast<float>(std::clamp(val["energy"].number(), 0.4, 1.6));
            c.b = static_cast<float>(std::clamp(val["expressiveness"].number(), 0.4, 1.6));
        } else if (key == "live") {
            // As Standard's stage takes it (its control.rs), in its words.
            c.kind = Command::Kind::Live;
            if (!val.is_null()) {
                if (!val.is_object()) return error = "\"live\" must be an object of controls and values, or null", false;
                for (const auto& [name, x] : val.members()) {
                    const int k = key_index(name);
                    if (k < 0) return error = "there is no control called " + name, false;
                    if (!x.is_number() || !std::isfinite(x.number())) return error = "a \"live\" value must be a number", false;
                    c.live.emplace_back(k, static_cast<float>(x.number()));
                }
            }
        } else if (key == "define") {
            if (!val.is_object()) return error = "\"define\" is a library entry with its \"name\"", false;
            c.kind = Command::Kind::Define;
            c.entry = val;
        } else if (key == "undefine") {
            if (!val.is_string()) return error = "\"undefine\" names a gesture", false;
            c.kind = Command::Kind::Undefine;
            c.name = val.string();
        } else if (key == "gestures_off") {
            if (!val.is_array()) return error = "\"gestures_off\" must be a list of names", false;
            c.kind = Command::Kind::GesturesOff;
            for (const auto& n : val.items())
                if (n.is_string() && c.names.size() < 100) c.names.push_back(n.string());
        } else if (key == "state") {
            if (!val.is_string()) return error = "\"state\" must be a string", false;
            auto s = parse_state(val.string());
            if (!s) return error = "unknown state '" + val.string() + "'", false;
            c.kind = Command::Kind::State;
            c.state = *s;
        } else if (key == "look") {
            if (!val.is_array() || val.size() != 2) return error = "\"look\" must be [x, y]", false;
            if (!val[0].is_number() || !val[1].is_number()) return error = "\"look\" must hold numbers", false;
            c.kind = Command::Kind::Look;
            c.a = static_cast<float>(val[0].number());
            c.b = static_cast<float>(val[1].number());
        } else if (key == "shot") {
            static constexpr std::string_view shots[] = {"full", "upper", "bust"};
            const auto* found = val.is_string() ? std::find(std::begin(shots), std::end(shots), val.string()) : std::end(shots);
            if (found == std::end(shots)) return error = "\"shot\" is bust, upper or full", false;
            c.kind = Command::Kind::Shot;
            c.index = static_cast<size_t>(found - std::begin(shots));
            c.name = val.string();
        } else if (key == "background") {
            if (!BackdropSpec::parse(val, c.background, error)) return false;
            c.kind = Command::Kind::Background;
        } else if (key == "overlay") {
            // As Standard's stage takes it (its control.rs), in its words.
            const json::Value* slot = val.is_object() ? val.find("slot") : nullptr;
            if (!slot || !slot->is_string() || !overlay::valid_slot(slot->string()))
                return error = "\"overlay\" needs a \"slot\": lower-case letters, digits and dashes", false;
            c.kind = Command::Kind::Overlay;
            c.name = slot->string();
            if (const json::Value* image = val.find("image"); image && !image->is_null()) {
                if (!image->is_string() || !overlay::valid_name(image->string()))
                    return error = "an overlay's \"image\" is the name of a .png file in the overlay folder", false;
                c.image = image->string();
            }
            if (const json::Value* anchor = val.find("anchor")) {
                const auto a = anchor->is_string() ? overlay::parse_anchor(anchor->string()) : std::nullopt;
                if (!a) return error = "\"anchor\" is top, bottom, center, top_left, top_right, bottom_left or bottom_right", false;
                c.anchor = *a;
            }
            if (const json::Value* layer = val.find("layer")) {
                const bool ok = layer->is_number() && std::floor(layer->number()) == layer->number() && layer->number() >= -100 &&
                                layer->number() <= 100;
                if (!ok) return error = "an overlay's \"layer\" is a whole number from -100 to 100", false;
                c.look.layer = static_cast<int>(layer->number());
            }
            if (const json::Value* slide = val.find("slide")) {
                const auto sl = slide->is_string() ? overlay::parse_slide(slide->string()) : std::nullopt;
                if (!sl) return error = "an overlay's \"slide\" is none, up or down", false;
                c.look.slide = *sl;
            }
            if (const json::Value* scrim = val.find("scrim")) {
                if (!scrim->is_number() || scrim->number() < 0 || scrim->number() > overlay::kMaxScrim + 1e-9)
                    return error = "an overlay's \"scrim\" is from 0 to 0.85", false;
                c.look.scrim = static_cast<float>(scrim->number());
            }
        } else if (key == "screen") {
            const auto mode = val.is_string() ? overlay::parse_screen(val.string()) : std::nullopt;
            if (!mode) return error = "\"screen\" is on, dim or off", false;
            c.kind = Command::Kind::Screen;
            c.screen = *mode;
        } else if (key == "touch_config") {
            // Standard's touch edition (its control.rs, in its words): what touch does; off until this comes.
            if (!val.is_object()) return error = "\"touch_config\" is an object", false;
            TouchConfig config;
            for (auto [name, field] : {std::pair{"enabled", &config.enabled}, std::pair{"character_touch", &config.character_touch},
                                       std::pair{"effects", &config.effects}}) {
                if (const json::Value* item = val.find(name)) {
                    if (!item->is_bool()) return error = std::string("\"touch_config\": \"") + name + "\" is true or false", false;
                    *field = item->boolean();
                }
            }
            if (const json::Value* item = val.find("rotation")) {
                uint64_t d = 0;
                if (!whole(*item, d) || (d != 0 && d != 90 && d != 180 && d != 270))
                    return error = "\"touch_config\": \"rotation\" is 0, 90, 180 or 270", false;
                config.rotation = static_cast<uint16_t>(d);
            }
            c.kind = Command::Kind::TouchConfig;
            c.touch_config = config;
        } else if (key == "touch_capture") {
            if (!val.is_object()) return error = "\"touch_capture\" is an object", false;
            TouchCapture capture;
            for (auto [name, field] : {std::pair{"modal", &capture.modal}, std::pair{"edge_swipe", &capture.edge_swipe}}) {
                if (const json::Value* item = val.find(name)) {
                    if (!item->is_bool()) return error = std::string("\"touch_capture\": \"") + name + "\" is true or false", false;
                    *field = item->boolean();
                }
            }
            for (auto [name, field] : {std::pair{"panel", &capture.panel}, std::pair{"pill", &capture.pill}}) {
                const json::Value* item = val.find(name);
                if (!item || item->is_null()) continue;
                const std::string bad = std::string("\"touch_capture\": \"") + name +
                                        "\" is [left, top, right, bottom] in fractions of the screen, or null";
                if (!item->is_array() || item->size() != 4) return error = bad, false;
                Rect r{};
                for (size_t i = 0; i < 4; ++i) {
                    if (!(*item)[i].is_number() || !std::isfinite((*item)[i].number())) return error = bad, false;
                    r[i] = static_cast<float>((*item)[i].number());
                }
                if (r[2] < r[0] || r[3] < r[1]) return error = bad, false;
                *field = r;
            }
            c.kind = Command::Kind::TouchCapture;
            c.touch_capture = capture;
        } else if (key == "touch_sim") {
            // A finger, as the screen would send it (tests, and the board's own touch screen).
            if (!val.is_object()) return error = "\"touch_sim\" is an object", false;
            const json::Value* phase = val.find("phase");
            if (!phase || !phase->is_string() || !parse_touch_phase(phase->string(), c.sample.phase))
                return error = "\"touch_sim\": \"phase\" is down, move, up or cancel", false;
            for (auto [name, field] : {std::pair{"x", &c.sample.x}, std::pair{"y", &c.sample.y}}) {
                const json::Value* item = val.find(name);
                if (!item || !item->is_number() || !std::isfinite(item->number()))
                    return error = std::string("\"touch_sim\": \"") + name + "\" is a number from 0 to 1", false;
                *field = static_cast<float>(std::min(std::max(item->number(), 0.0), 1.0));
            }
            uint64_t id = 1;
            if (const json::Value* item = val.find("id"); !item || !whole(*item, id)) id = 1;
            c.sample.id = id;
            c.kind = Command::Kind::TouchSim;
        } else if (key == "touch_fx") {
            // An effect at a place (hearts, sparkles, celebrate or ripple).
            if (!val.is_object()) return error = "\"touch_fx\" is an object", false;
            const json::Value* kind = val.find("kind");
            c.name = kind && kind->is_string() ? kind->string() : "celebrate";
            if (c.name != "hearts" && c.name != "sparkles" && c.name != "celebrate" && c.name != "ripple")
                return error = "\"touch_fx\": \"kind\" is hearts, sparkles, celebrate or ripple", false;
            const auto place = [&](const char* name, double fallback) {
                const json::Value* item = val.find(name);
                const double d = item && item->is_number() && std::isfinite(item->number()) ? item->number() : fallback;
                return static_cast<float>(std::min(std::max(d, 0.0), 1.0));
            };
            c.a = place("x", 0.5);
            c.b = place("y", 0.35);
            c.kind = Command::Kind::TouchFx;
        } else {
            return error = "unknown field '" + key + "'", false;
        }
        out.push_back(std::move(c));
    }
    return true;
}

bool Script::parse(std::string_view text, std::string& error) {
    items_.clear();
    next_ = 0;
    size_t line_number = 0;
    while (!text.empty()) {
        size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        ++line_number;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) line.remove_prefix(1);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        std::optional<float> at;
        std::vector<Command> commands;
        std::string why;
        if (!parse_command_line(line, at, commands, why))
            return error = "script line " + std::to_string(line_number) + ": " + why, false;
        if (!at) return error = "script line " + std::to_string(line_number) + ": missing \"at\"", false;
        for (auto& c : commands) items_.emplace_back(*at, std::move(c));
    }
    std::stable_sort(items_.begin(), items_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return true;
}

std::vector<Command> Script::take_due(float t) {
    std::vector<Command> out;
    while (next_ < items_.size() && items_[next_].first <= t) out.push_back(items_[next_++].second);
    return out;
}

}  // namespace lite
