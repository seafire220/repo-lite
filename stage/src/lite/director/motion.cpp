#include "lite/director/motion.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace lite {

const char* const kKeyNames[kKeys] = {
    "head_yaw", "head_pitch", "head_roll", "body_yaw", "body_pitch", "body_roll", "gaze_x", "gaze_y", "brows",
    "brow_form", "smile", "eye_smile", "cheek", "arm_left", "arm_right", "arm_left_b", "arm_right_b", "shoulders",
    "mouth_open", "blink", "head_turn"};

const char* const kChannelNames[kChannels] = {"head", "torso", "eyes", "brows", "expression",
                                              "arm_left", "arm_right", "mouth", "eyelids"};

namespace {

constexpr float HOLD_LEVEL = 0.25f;   // a gesture holds a channel where it moves a control at least this far
constexpr float GIVE_WAY = 0.7f;      // how much of the living motion gives way on a held channel
constexpr float MINUTE = 60.0f;
constexpr size_t OWN_PER_MINUTE = 10;
constexpr size_t BIG_PER_MINUTE = 2;
constexpr size_t MOOD_PER_MINUTE = 6;
constexpr size_t IDLE_PER_MINUTE = 4;
constexpr float FRESH_SMALL = 20.0f;
constexpr float FRESH_BIG = 60.0f;
constexpr float AGAIN = 0.3f;
constexpr float MOOD_TIME = 0.5f;
constexpr float CUT_FADE = 0.25f;
constexpr float RANDOM_REST = 0.8f;   // quiet time after a gesture before another starts by itself
constexpr size_t QUEUE = 2;
constexpr float NEG_INF = -std::numeric_limits<float>::infinity();

const char* const FACE[] = {"smile", "eye_smile", "cheek", "brows", "brow_form"};

bool named(std::span<const char* const> list, const char* key) {
    return std::any_of(list.begin(), list.end(), [&](const char* k) { return std::string_view(k) == key; });
}

int channel_of(int key) {
    std::string_view k = kKeyNames[key];
    if (k == "head_yaw" || k == "head_pitch" || k == "head_roll" || k == "head_turn") return 0;
    if (k == "body_yaw" || k == "body_pitch" || k == "body_roll" || k == "shoulders") return 1;
    if (k == "gaze_x" || k == "gaze_y") return 2;
    if (k == "brows" || k == "brow_form") return 3;
    if (k == "smile" || k == "eye_smile" || k == "cheek") return 4;
    if (k == "arm_left" || k == "arm_left_b") return 5;
    if (k == "mouth_open") return 7;
    if (k == "blink") return 8;
    return 6;
}

bool one_sided(int key) {
    std::string_view k = kKeyNames[key];
    return k == "eye_smile" || k == "cheek" || k == "mouth_open" || k == "blink";
}

// A control's mirror image: the other arm, or the same control turned the other way.
std::pair<int, float> mirrored_key(int key) {
    std::string_view name = kKeyNames[key];
    std::string_view other = name == "arm_left" ? "arm_right" : name == "arm_right" ? "arm_left"
                           : name == "arm_left_b" ? "arm_right_b" : name == "arm_right_b" ? "arm_left_b" : name;
    bool turns = name == "head_yaw" || name == "head_turn" || name == "head_roll" || name == "body_yaw" ||
                 name == "body_roll" || name == "gaze_x";
    int k = key_index(other);
    return {k < 0 ? key : k, turns ? -1.0f : 1.0f};
}

uint16_t mirrored_mask(uint16_t mask) {
    uint16_t left = 1u << 5, right = 1u << 6;
    uint16_t m = mask & static_cast<uint16_t>(~(left | right));
    if (mask & left) m |= right;
    if (mask & right) m |= left;
    return m;
}

float fade(const std::optional<float>& since, float t) { return since ? fmax_(1.0f - (t - *since) / CUT_FADE, 0.0f) : 1.0f; }

// An object's members in name order (Standard's JSON objects are kept sorted by name).
std::vector<const std::pair<std::string, json::Value>*> sorted(const json::Value& v) {
    std::vector<const std::pair<std::string, json::Value>*> out;
    for (const auto& m : v.members()) out.push_back(&m);
    std::stable_sort(out.begin(), out.end(), [](auto* a, auto* b) { return a->first < b->first; });
    return out;
}

bool number(const json::Value& v, float& out) {
    if (!v.is_number()) return false;
    out = static_cast<float>(v.number());
    return true;
}

bool parse_take(const std::string& name, const json::Value& tracks, Take& out, std::string& error) {
    if (!tracks.is_object()) return error = "gesture " + name + ": no tracks", false;
    out = Take{};
    for (const auto* member : sorted(tracks)) {
        const std::string& key = member->first;
        const json::Value& points = member->second;
        if (!points.is_array()) return error = "gesture " + name + ": track " + key + " must be a list", false;
        std::vector<std::pair<float, float>> pts;
        for (const auto& p : points.items()) {
            float at, value;
            if (!p.is_array() || p.size() != 2) return error = "gesture " + name + ": keys are [seconds, value]", false;
            if (!number(p[0], at)) return error = "a key's time must be a number", false;
            if (!number(p[1], value)) return error = "a key's value must be a number", false;
            pts.emplace_back(at, value);
        }
        bool ordered = pts.size() >= 2;
        for (size_t i = 1; i < pts.size(); ++i) ordered = ordered && pts[i].first > pts[i - 1].first;
        if (!ordered) return error = "gesture " + name + ": track " + key + " needs two or more keys in time order", false;
        if (pts.front().second != 0.0f || pts.back().second != 0.0f)
            return error = "gesture " + name + ": track " + key + " must start and end at 0", false;
        out.duration = fmax_(out.duration, pts.back().first);
        int k = key_index(key);
        if (k < 0) return error = "unknown control '" + key + "'", false;
        out.tracks.emplace_back(k, std::move(pts));
    }
    return true;
}

}  // namespace

int key_index(std::string_view name) {
    for (int k = 0; k < kKeys; ++k)
        if (name == kKeyNames[k]) return k;
    return -1;
}

float& control_slot(Controls& c, int key) {
    switch (key) {
        case 0: return c.head_yaw;
        case 1: return c.head_pitch;
        case 2: return c.head_roll;
        case 3: return c.body_yaw;
        case 4: return c.body_pitch;
        case 5: return c.body_roll;
        case 6: return c.gaze_x;
        case 7: return c.gaze_y;
        case 8: return c.brows;
        case 9: return c.brow_form;
        case 10: return c.smile;
        case 11: return c.eye_smile;
        case 12: return c.cheek;
        case 13: return c.arm_left;
        case 14: return c.arm_right;
        case 15: return c.arm_left_b;
        case 16: return c.arm_right_b;
        case 18: return c.mouth_open;
        case 19: return c.blink;
        case 20: return c.head_turn;
        default: return c.shoulders;
    }
}

uint16_t Clip::holds_as(bool mirrored) const { return mirrored ? mirrored_mask(holds) : holds; }
uint16_t Clip::touches_as(bool mirrored) const { return mirrored ? mirrored_mask(touches) : touches; }
float Clip::length(size_t take) const { return takes[std::min(take, takes.size() - 1)].duration; }

void Clip::sample(size_t take, bool mirrored, float t, float (&out)[kKeys], const float (&weights)[kChannels]) const {
    for (const auto& [key, points] : takes[std::min(take, takes.size() - 1)].tracks) {
        auto next = std::find_if(points.begin(), points.end(), [&](const auto& p) { return p.first > t; });
        float value;
        if (next == points.end()) {
            value = points.empty() ? 0.0f : points.back().second;
        } else if (next == points.begin()) {
            value = points.front().second;
        } else {
            auto [t0, v0] = *(next - 1);
            auto [t1, v1] = *next;
            float u = clampf((t - t0) / fmax_(t1 - t0, 1e-4f), 0.0f, 1.0f);
            value = v0 + (v1 - v0) * u * u * (3.0f - 2.0f * u);
        }
        auto [k, sign] = mirrored ? mirrored_key(key) : std::pair<int, float>{key, 1.0f};
        out[k] += sign * value * weights[channel_of(k)];
    }
}

bool parse_clip(const std::string& name, const json::Value& g, Kind section, Clip& clip, std::string& error) {
    clip = Clip{};
    clip.name = name;
    const std::string& kind = g["kind"].string();
    if (section == Kind::Gesture) clip.kind = Kind::Gesture;
    else if (g["kind"].is_string() && kind == "idle") clip.kind = Kind::Idle;
    else if (g["kind"].is_string() && kind == "reaction") clip.kind = Kind::Reaction;
    else return error = "action " + name + ": 'kind' must be idle or reaction", false;
    if (!g["needs"].is_array()) return error = "gesture " + name + ": no 'needs'", false;
    for (const auto& need : g["needs"].items()) {
        std::vector<int> any;
        std::string_view text = need.string();
        size_t start = 0;
        for (;;) {
            size_t bar = text.find('|', start);
            std::string_view part = text.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start);
            int k = key_index(part);
            if (k < 0) return error = "unknown control '" + std::string(part) + "'", false;
            any.push_back(k);
            if (bar == std::string_view::npos) break;
            start = bar + 1;
        }
        clip.needs.push_back(std::move(any));
    }
    Take first;
    if (!parse_take(name, g["tracks"], first, error)) return false;
    clip.takes.push_back(std::move(first));
    for (const auto& extra : g["takes"].items()) {
        Take t;
        if (!parse_take(name, extra["tracks"], t, error)) return false;
        clip.takes.push_back(std::move(t));
    }
    for (const Take& t : clip.takes) clip.duration = fmax_(clip.duration, t.duration);
    // The channels it holds: as listed, or those it moves far.
    float peak[kChannels] = {};
    for (const Take& t : clip.takes)
        for (const auto& [key, pts] : t.tracks) {
            int c = channel_of(key);
            for (const auto& p : pts) peak[c] = fmax_(peak[c], std::fabs(p.second));
        }
    for (int c = 0; c < kChannels; ++c)
        if (peak[c] > 0.0f) clip.touches |= static_cast<uint16_t>(1u << c);
    if (g["holds"].is_array()) {
        for (const auto& c : g["holds"].items()) {
            auto found = std::find_if(std::begin(kChannelNames), std::end(kChannelNames),
                                      [&](const char* n) { return c.is_string() && c.string() == n; });
            if (found == std::end(kChannelNames)) {
                return error = "gesture " + name + ": 'holds' names channels: head, torso, eyes, brows, expression, "
                                                   "arm_left, arm_right, mouth, eyelids",
                       false;
            }
            clip.holds |= static_cast<uint16_t>(1u << (found - std::begin(kChannelNames)));
        }
        clip.holds_given = true;
    } else {
        uint16_t strong = 0;
        for (int c = 0; c < kChannels; ++c)
            if (peak[c] >= HOLD_LEVEL) strong |= static_cast<uint16_t>(1u << c);
        int most = 0;   // the last of the largest, as Rust's max_by
        for (int c = 1; c < kChannels; ++c)
            if (!(peak[c] < peak[most])) most = c;
        clip.holds = strong == 0 && peak[most] > 0.0f ? static_cast<uint16_t>(1u << most) : strong;
    }
    clip.big = g["big"].boolean(false);
    clip.stroke_given = g.find("stroke") != nullptr;
    if (clip.stroke_given) {
        if (!number(g["stroke"], clip.stroke)) return error = "a stroke must be a number", false;
    } else {
        // When it lands: when its strongest held move first nears its height.
        float top = 0.0f;
        for (const auto& [key, pts] : clip.takes[0].tracks)
            if (clip.holds & (1u << channel_of(key)))
                for (const auto& p : pts) top = fmax_(top, std::fabs(p.second));
        float stroke = std::numeric_limits<float>::max();
        for (const auto& [key, pts] : clip.takes[0].tracks) {
            if (!(clip.holds & (1u << channel_of(key)))) continue;
            auto q = std::find_if(pts.begin(), pts.end(), [&](const auto& p) { return std::fabs(p.second) >= 0.9f * top && top > 0.0f; });
            if (q != pts.end()) stroke = fmin_(stroke, q->first);
        }
        clip.stroke = fmin_(stroke, clip.duration);
    }
    clip.mirror = g["mirror"].boolean(false);
    clip.exact = g["exact"].boolean(false);
    if (g["instead"].is_string()) clip.instead = g["instead"].string();
    clip.clip_only = g["clip_only"].boolean(false);
    return true;
}

bool Library::parse(std::string_view text, Library& out, std::string& error) {
    json::Value root;
    std::string why;
    if (!json::parse(text, root, &why)) return error = "motion library: " + why, false;
    Library lib;
    if (!root["gestures"].is_object()) return error = "motion library has no gestures", false;
    for (const auto* g : sorted(root["gestures"])) {
        Clip c;
        if (!parse_clip(g->first, g->second, Kind::Gesture, c, error)) return false;
        lib.clips.push_back(std::move(c));
    }
    for (const auto* g : sorted(root["actions"])) {
        if (!g->first.empty() && g->first[0] == '_') continue;
        Clip c;
        if (!parse_clip(g->first, g->second, Kind::Idle, c, error)) return false;
        lib.clips.push_back(std::move(c));
    }
    auto has_clip = [&](const std::string& n) {
        return std::any_of(lib.clips.begin(), lib.clips.end(), [&](const Clip& c) { return c.name == n; });
    };
    if (!root["moods"].is_object()) return error = "motion library has no moods", false;
    for (const auto* entry : sorted(root["moods"])) {
        const std::string& name = entry->first;
        const json::Value& m = entry->second;
        Mood mood;
        mood.name = name;
        if (!m["offsets"].is_object()) return error = "mood " + name + ": no offsets", false;
        for (const auto* o : sorted(m["offsets"])) {
            int k = key_index(o->first);
            if (k < 0) return error = "unknown control '" + o->first + "'", false;
            float v;
            if (!number(o->second, v)) return error = "an offset must be a number", false;
            mood.offsets.emplace_back(k, v);
        }
        const json::Value& every = m["random_every"];
        if (!every.is_array() || every.size() != 2) return error = "mood " + name + ": random_every must be [min, max] seconds", false;
        if (!m["gestures"].is_object()) return error = "mood " + name + ": no gestures", false;
        for (const auto* g : sorted(m["gestures"])) {
            if (!has_clip(g->first)) return error = "mood " + name + ": no gesture called " + g->first, false;
            float w;
            if (!number(g->second, w)) return error = "a gesture's weight must be a number", false;
            mood.gestures.emplace_back(g->first, w);
        }
        if (m["on_enter"].is_string()) {
            mood.on_enter = m["on_enter"].string();
            if (!has_clip(*mood.on_enter)) return error = "mood " + name + ": no gesture called " + *mood.on_enter, false;
        }
        if (!number(m["energy"], mood.energy)) return error = "energy must be a number", false;
        if (!number(m["beats"], mood.beats)) return error = "beats must be a number", false;
        if (!number(every[0], mood.every_lo) || !number(every[1], mood.every_hi)) return error = "random_every must be a number", false;
        lib.moods.push_back(std::move(mood));
    }
    if (std::none_of(lib.moods.begin(), lib.moods.end(), [](const Mood& m) { return m.name == "neutral"; }))
        return error = "motion library needs a neutral mood", false;
    for (const Clip& c : lib.clips)
        if (c.instead && !has_clip(*c.instead))
            return error = "gesture " + c.name + ": no gesture called " + *c.instead + " to play instead", false;
    out = std::move(lib);
    return true;
}

uint16_t Motion::Playing::holding(const Clip& c) const {
    if (cut) return 0;
    uint16_t m = c.holds_as(mirrored);
    for (int ch = 0; ch < kChannels; ++ch)
        if (released[ch]) m &= static_cast<uint16_t>(~(1u << ch));
    return m;
}

bool Motion::can(const Clip& c, bool mirrored) const {
    return std::all_of(c.needs.begin(), c.needs.end(), [&](const std::vector<int>& any) {
        return std::any_of(any.begin(), any.end(), [&](int k) { return has_[mirrored ? mirrored_key(k).first : k]; });
    });
}

void Motion::init(uint64_t seed) {
    for (const Clip& c : lib_.clips) {
        available_.push_back(can(c, false));
        available_mirrored_.push_back(c.mirror && can(c, true));
    }
    auto neutral = std::find_if(lib_.moods.begin(), lib_.moods.end(), [](const Mood& m) { return m.name == "neutral"; });
    mood_ = neutral == lib_.moods.end() ? 0 : static_cast<size_t>(neutral - lib_.moods.begin());
    builtin_ = lib_.clips;
    for (auto& s : offsets_) s = Spring(0.0f, MOOD_TIME);
    energy_ = Spring(1.0f, MOOD_TIME);
    beats_ = Spring(1.0f, MOOD_TIME);
    uint64_t r = seed * 0x9E3779B97F4A7C15ull;
    rng_ = r > 1 ? r : 1;
    disabled_.assign(lib_.clips.size(), false);
    removed_.assign(lib_.clips.size(), false);
    last_start_.assign(lib_.clips.size(), NEG_INF);
    next_random_ = random_gap(1.0f);
}

bool Motion::playable(size_t i) const {
    const Clip& c = lib_.clips[i];
    return !removed_[i] && (available_[i] || available_mirrored_[i]) && !c.clip_only;
}

std::optional<size_t> Motion::resolve(size_t i) const {
    size_t j = i;
    for (int hop = 0; hop < 4; ++hop) {
        if (playable(j)) return j;
        const auto& instead = lib_.clips[j].instead;
        auto next = std::find_if(lib_.clips.begin(), lib_.clips.end(), [&](const Clip& c) { return instead && c.name == *instead; });
        if (next == lib_.clips.end()) return std::nullopt;
        j = static_cast<size_t>(next - lib_.clips.begin());
    }
    return std::nullopt;
}

std::optional<size_t> Motion::find(std::string_view name) const {
    for (size_t i = 0; i < lib_.clips.size(); ++i)
        if (lib_.clips[i].name == name && !removed_[i]) return i;
    return std::nullopt;
}

float Motion::next_random_number() {
    rng_ ^= rng_ >> 12;
    rng_ ^= rng_ << 25;
    rng_ ^= rng_ >> 27;
    return static_cast<float>((rng_ * 0x2545F4914F6CDD1Dull) >> 40) / static_cast<float>(1ull << 24);
}

float Motion::random_gap(float scale) {
    const Mood& m = lib_.moods[mood_];
    float lo = m.every_lo, hi = m.every_hi;
    return t_ + scale * pace_ * (lo + next_random_number() * (hi - lo));
}

void Motion::set_idle(std::span<const std::pair<const char*, float>> pool, float mood_share) {
    mood_share_ = clampf(mood_share, 0.0f, 1.0f);
    idle_pool_.clear();
    for (const auto& [name, w] : pool) {
        for (size_t i = 0; i < lib_.clips.size(); ++i) {
            if (lib_.clips[i].name != name || lib_.clips[i].kind != Kind::Idle) continue;
            if (playable(i) && w > 0.0f) idle_pool_.emplace_back(i, w);
            break;
        }
    }
}

void Motion::set_pace(float pace) { pace_ = clampf(pace, 0.25f, 4.0f); }

void Motion::set_disabled(std::span<const std::string> names) {
    disabled_.clear();
    for (const Clip& c : lib_.clips) disabled_.push_back(std::find(names.begin(), names.end(), c.name) != names.end());
}

void Motion::set_expressiveness(float x) { expressiveness_ = clampf(x, 0.4f, 1.6f); }

bool Motion::set_emotion(std::string_view name, float intensity, std::optional<std::string>& started, std::string& error) {
    started.reset();
    auto found = std::find_if(lib_.moods.begin(), lib_.moods.end(), [&](const Mood& m) { return m.name == name; });
    if (found == lib_.moods.end()) return error = "unknown emotion '" + std::string(name) + "'", false;
    size_t i = static_cast<size_t>(found - lib_.moods.begin());
    bool changed = i != mood_;
    mood_ = i;
    intensity_ = clampf(intensity, 0.0f, 1.0f);
    next_random_ = random_gap(1.0f);
    if (changed && lib_.moods[i].on_enter) {
        std::string g = *lib_.moods[i].on_enter;
        for (size_t c = 0; c < lib_.clips.size(); ++c) {
            if (lib_.clips[c].name != g) continue;
            if (auto j = resolve(c); j && begin(*j, intensity_, kSpeech).now()) started = g;
            break;
        }
    }
    return true;
}

bool Motion::play(std::string_view name, float intensity, Start& out, std::string& error) {
    auto i = find(name);
    if (!i) return error = "unknown gesture '" + std::string(name) + "'", false;
    auto j = resolve(*i);
    if (!j) return error = "this character cannot make the gesture '" + std::string(name) + "'", false;
    out = begin_for(*i, *j, intensity, kAsked);
    return true;
}

Start Motion::begin_for(size_t i, size_t j, float intensity, uint8_t priority) {
    Start s = begin(j, intensity, priority);
    if (s.now() && j != i) return {Start::What::Instead, "", j};
    return s;
}

bool Motion::suggest(std::string_view name, float intensity, Start& out, std::string& error) {
    auto i = find(name);
    if (!i) return error = "unknown gesture '" + std::string(name) + "'", false;
    auto j = resolve(*i);
    out = j ? begin_for(*i, *j, intensity, kSpeech) : Start{Start::What::Skipped, "this character cannot make it", 0};
    return true;
}

bool Motion::react(std::string_view name) {
    for (size_t i = 0; i < lib_.clips.size(); ++i) {
        if (lib_.clips[i].name != name) continue;
        auto j = resolve(i);
        return j && begin(*j, 1.0f, kReaction).now();
    }
    return false;
}

const char* Motion::within_budget(size_t clip, uint8_t priority) const {
    if (priority >= kAsked) return nullptr;
    size_t own = 0, big = 0, mood = 0, idle = 0;
    for (const Recent& r : recent_) {
        if (t_ - r.at >= MINUTE || r.priority >= kAsked) continue;
        if (r.priority == kIdle) {
            ++idle;
            continue;
        }
        ++own;
        big += r.big;
        mood += r.priority == kMood;
    }
    if (priority == kIdle) return idle >= IDLE_PER_MINUTE ? "enough idle actions this minute" : nullptr;
    if (own >= OWN_PER_MINUTE) return "enough gestures this minute";
    if (lib_.clips[clip].big && big >= BIG_PER_MINUTE) return "enough big gestures this minute";
    if (priority == kMood && mood >= MOOD_PER_MINUTE) return "enough of the mood's own gestures this minute";
    return nullptr;
}

Start Motion::begin(size_t i, float intensity, uint8_t priority) {
    if (priority < kAsked && priority != kReaction && i < disabled_.size() && disabled_[i])
        return {Start::What::Skipped, "switched off for this character", 0};
    if (const char* why = within_budget(i, priority)) return {Start::What::Skipped, why, 0};
    // Its own gestures are a little bigger for an expressive character, smaller for a reserved one.
    if (priority < kAsked) intensity = intensity * (0.7f + 0.3f * expressiveness_);
    // Which side, which take, how fast and how big: a little different each time.
    const Clip& clip = lib_.clips[i];
    bool can_plain = available_[i], can_mirror = available_mirrored_[i];
    size_t takes = clip.takes.size();
    bool exact = clip.exact, wants_vary = vary_;
    bool mirrored = !can_plain || (wants_vary && can_mirror && next_random_number() < 0.5f);
    size_t take = 0;
    if (wants_vary && takes > 1) {
        float r = next_random_number() * static_cast<float>(takes);
        take = (r >= 0.0f ? static_cast<size_t>(r) : 0) % takes;
    }
    float speed = wants_vary ? 0.88f + 0.24f * next_random_number() : 1.0f;
    float size = wants_vary && !exact ? 0.85f + 0.25f * next_random_number() : 1.0f;
    uint16_t holds = lib_.clips[i].holds_as(mirrored);
    std::vector<size_t> conflicts;
    for (size_t j = 0; j < playing_.size(); ++j)
        if (playing_[j].holding(lib_.clips[playing_[j].clip]) & holds) conflicts.push_back(j);
    if (std::any_of(conflicts.begin(), conflicts.end(), [&](size_t j) { return playing_[j].priority > priority; }))
        return {Start::What::Skipped, "a gesture that matters more is using that part of the body", 0};
    // One asked-for gesture after another on the same part of the body: the next waits its turn.
    if (priority == kAsked && std::any_of(conflicts.begin(), conflicts.end(), [&](size_t j) { return playing_[j].priority == kAsked; })) {
        if (queued_.size() < QUEUE) {
            queued_.emplace_back(i, intensity);
            return {Start::What::Queued, "", 0};
        }
        return {Start::What::Skipped, "two asked-for gestures are already waiting", 0};
    }
    // The others let go of the channels it holds, and fade out there; one left holding nothing ends.
    float t = t_;
    for (Playing& p : playing_) {
        const Clip& other = lib_.clips[p.clip];
        for (int c = 0; c < kChannels; ++c)
            if (holds & (other.holds_as(p.mirrored) | other.touches_as(p.mirrored)) & (1u << c))
                if (!p.released[c]) p.released[c] = t;
        if (!p.cut && p.holding(other) == 0) p.cut = t;
    }
    // And it leaves alone the channels the others still hold.
    uint16_t others = 0;
    for (const Playing& p : playing_) others |= p.holding(lib_.clips[p.clip]);
    Playing np{i, t, clampf(intensity, 0.0f, 1.5f) * size, take, mirrored, speed, priority, std::nullopt, {}};
    for (int c = 0; c < kChannels; ++c)
        if (others & lib_.clips[i].touches_as(mirrored) & (1u << c)) np.released[c] = t - CUT_FADE;
    playing_.push_back(np);
    recent_.push_back({t, priority, lib_.clips[i].big});
    last_start_[i] = t;
    return {Start::What::Now, "", 0};
}

bool Motion::define(const json::Value& entry, std::string& name, std::string& error) {
    name = entry["name"].string();
    bool good = !name.empty() && name.size() <= 40 &&
                std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || c == '_'; });
    if (!good) return error = "a gesture's name is lower-case letters and _", false;
    Kind section = !entry["kind"].is_string() || entry["kind"].string() == "gesture" ? Kind::Gesture : Kind::Idle;
    Clip clip;
    if (!parse_clip(name, entry, section, clip, error)) return false;
    if (clip.instead && std::none_of(lib_.clips.begin(), lib_.clips.end(), [&](const Clip& c) { return c.name == *clip.instead; }))
        return error = "gesture " + name + ": no gesture called " + *clip.instead + " to play instead", false;
    bool plain = can(clip, false), mirrored = clip.mirror && can(clip, true);
    auto found = std::find_if(lib_.clips.begin(), lib_.clips.end(), [&](const Clip& c) { return c.name == name; });
    if (found != lib_.clips.end()) {
        size_t i = static_cast<size_t>(found - lib_.clips.begin());
        lib_.clips[i] = std::move(clip);
        available_[i] = plain;
        available_mirrored_[i] = mirrored;
        removed_[i] = false;
    } else {
        lib_.clips.push_back(std::move(clip));
        available_.push_back(plain);
        available_mirrored_.push_back(mirrored);
        removed_.push_back(false);
        disabled_.push_back(false);
        last_start_.push_back(NEG_INF);
    }
    return true;
}

bool Motion::undefine(std::string_view name, std::string& error) {
    auto i = find(name);
    if (!i) return error = "unknown gesture '" + std::string(name) + "'", false;
    auto original = std::find_if(builtin_.begin(), builtin_.end(), [&](const Clip& c) { return c.name == name; });
    if (original != builtin_.end()) {
        lib_.clips[*i] = *original;
        available_[*i] = can(lib_.clips[*i], false);
        available_mirrored_[*i] = lib_.clips[*i].mirror && can(lib_.clips[*i], true);
    } else {
        removed_[*i] = true;
        for (Playing& p : playing_)
            if (p.clip == *i && !p.cut) p.cut = t_;
        std::erase_if(queued_, [&](const auto& q) { return q.first == *i; });
    }
    return true;
}

std::vector<std::string> Motion::gestures() const {
    std::vector<std::string> out;
    for (size_t i = 0; i < lib_.clips.size(); ++i)
        if (lib_.clips[i].kind == Kind::Gesture && resolve(i)) out.push_back(lib_.clips[i].name);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> Motion::actions() const {
    std::vector<std::string> out;
    for (size_t i = 0; i < lib_.clips.size(); ++i)
        if (lib_.clips[i].kind == Kind::Idle && playable(i)) out.push_back(lib_.clips[i].name);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> Motion::emotions() const {
    std::vector<std::string> out;
    for (const Mood& m : lib_.moods) out.push_back(m.name);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::pair<std::string, float>> Motion::strokes() const {
    std::vector<std::pair<std::string, float>> out;
    for (size_t i = 0; i < lib_.clips.size(); ++i) {
        if (lib_.clips[i].kind != Kind::Gesture) continue;
        if (auto j = resolve(i)) out.emplace_back(lib_.clips[i].name, std::round(lib_.clips[*j].stroke * 100.0f) / 100.0f);
    }
    return out;
}

json::Value clip_json(const Clip& clip) {
    // Objects with their keys in name order, as Standard's JSON keeps them (serde_json's map).
    const auto object = [](std::map<std::string, json::Value> members) {
        json::Value out = json::Value::make_object();
        for (auto& [k, v] : members) out.set(k, std::move(v));
        return out;
    };
    const auto take = [&](const Take& t) {
        std::map<std::string, json::Value> tracks;
        for (const auto& [key, points] : t.tracks) {
            const auto round = [](float x) { return std::round(static_cast<double>(x) * 1000.0) / 1000.0; };
            json::Value keys = json::Value::make_array();
            for (const auto& [at, value] : points)
                keys.push(json::Value::make_array({json::Value::make_number(round(at)), json::Value::make_number(round(value))}));
            tracks[kKeyNames[key]] = std::move(keys);
        }
        return object(std::move(tracks));
    };
    std::map<std::string, json::Value> out;
    out["kind"] = json::Value::make_string(clip.kind == Kind::Gesture ? "gesture" : clip.kind == Kind::Idle ? "idle" : "reaction");
    json::Value needs = json::Value::make_array();
    for (const auto& any : clip.needs) {
        std::string joined;
        for (const int k : any) joined += (joined.empty() ? "" : "|") + std::string(kKeyNames[k]);
        needs.push(json::Value::make_string(joined));
    }
    out["needs"] = std::move(needs);
    out["tracks"] = take(clip.takes[0]);
    if (clip.takes.size() > 1) {
        json::Value more = json::Value::make_array();
        for (size_t i = 1; i < clip.takes.size(); ++i) {
            json::Value t = json::Value::make_object();
            t.set("tracks", take(clip.takes[i]));
            more.push(std::move(t));
        }
        out["takes"] = std::move(more);
    }
    for (const auto& [flag, on] : {std::pair{"big", clip.big}, {"mirror", clip.mirror}, {"exact", clip.exact}, {"clip_only", clip.clip_only}})
        if (on) out[flag] = json::Value::make_bool(true);
    if (clip.instead) out["instead"] = json::Value::make_string(*clip.instead);
    if (clip.holds_given) {
        json::Value names = json::Value::make_array();
        for (int c = 0; c < kChannels; ++c)
            if (clip.holds & (1u << c)) names.push(json::Value::make_string(kChannelNames[c]));
        out["holds"] = std::move(names);
    }
    if (clip.stroke_given) out["stroke"] = json::Value::make_number(static_cast<double>(clip.stroke));
    return object(std::move(out));
}

json::Value Motion::describe() const {
    std::map<std::string, json::Value> clips;
    for (size_t i = 0; i < lib_.clips.size(); ++i) {
        const Clip& clip = lib_.clips[i];
        if (removed_[i] || clip.name.starts_with('_')) continue;
        json::Value entry = clip_json(clip);
        const auto built = std::find_if(builtin_.begin(), builtin_.end(), [&](const Clip& b) { return b.name == clip.name; });
        const char* origin = built == builtin_.end() ? "added"
                           : json::dump(clip_json(*built)) != json::dump(entry) ? "changed" : "built in";
        // Whether this character can make it, itself or with a stand-in (and which); in name order with the rest.
        std::map<std::string, json::Value> members;
        for (auto& [k, v] : entry.members()) members[k] = std::move(v);
        members["origin"] = json::Value::make_string(origin);
        const auto resolved = resolve(i);
        members["can"] = json::Value::make_bool(resolved.has_value());
        if (resolved && *resolved != i) members["as"] = json::Value::make_string(lib_.clips[*resolved].name);
        json::Value sorted = json::Value::make_object();
        for (auto& [k, v] : members) sorted.set(k, std::move(v));
        clips[clip.name] = std::move(sorted);
    }
    json::Value out = json::Value::make_object();
    for (auto& [name, v] : clips) out.set(name, std::move(v));
    return out;
}

std::vector<std::pair<const char*, std::string>> Motion::holders() const {
    std::vector<std::pair<const char*, std::string>> out;
    for (int c = 0; c < kChannels; ++c) {
        const auto p = std::find_if(playing_.begin(), playing_.end(),
                                    [&](const Playing& x) { return x.holding(lib_.clips[x.clip]) & (1u << c); });
        if (p != playing_.end()) out.emplace_back(kChannelNames[c], lib_.clips[p->clip].name);
    }
    return out;
}

std::array<int, 4> Motion::budget_used() const {
    std::array<int, 4> used{};   // own, big, mood, idle
    for (const Recent& r : recent_) {
        if (t_ - r.at >= MINUTE || r.priority >= kAsked) continue;
        if (r.priority == kIdle) {
            ++used[3];
        } else {
            ++used[0];
            used[1] += r.big;
            used[2] += r.priority == kMood;
        }
    }
    return used;
}

std::vector<std::string> Motion::playing() const {
    std::vector<std::string> out;
    for (const Playing& p : playing_)
        if (!p.cut) out.push_back(lib_.clips[p.clip].name);
    return out;
}

std::optional<std::pair<std::string, const char*>> Motion::apply(float dt, Controls& pose, State state, bool idle_motion) {
    t_ += dt;
    float k = intensity_;
    float target[kKeys] = {};
    const Mood& mood = lib_.moods[mood_];
    // (Standard also leaves the posture to a 3D avatar's own idle loop when it has one; Lite has none.)
    for (const auto& [key, v] : mood.offsets)
        if (!(named(FACE, kKeyNames[key]) && !face_)) target[key] = v * k;
    float energy = 1.0f + (mood.energy - 1.0f) * k, beats = 1.0f + (mood.beats - 1.0f) * k;
    std::vector<std::pair<std::string, float>> mood_gestures = mood.gestures;
    energy_.update(energy, dt);
    beats_.update(beats, dt);

    std::optional<std::pair<std::string, const char*>> started;
    bool was_playing = !playing_.empty();
    std::erase_if(playing_, [&](const Playing& p) {
        const Clip& clip = lib_.clips[p.clip];
        bool done = p.at(t_) >= clip.length(p.take);
        bool faded = p.cut && t_ - *p.cut >= CUT_FADE;
        return done || faded;
    });
    if (was_playing && playing_.empty()) last_end_ = t_;
    while (!recent_.empty() && t_ - recent_.front().at >= MINUTE) recent_.pop_front();
    // An asked-for gesture waiting its turn starts once no other asked-for one uses its channels.
    if (!queued_.empty()) {
        auto [i, queued_intensity] = queued_.front();
        uint16_t holds = lib_.clips[i].holds_as(false);
        bool blocked = std::any_of(playing_.begin(), playing_.end(), [&](const Playing& p) {
            return p.priority == kAsked && (p.holding(lib_.clips[p.clip]) & holds);
        });
        if (!blocked) {
            queued_.erase(queued_.begin());
            if (begin(i, queued_intensity, kAsked).now()) started = std::make_pair(lib_.clips[i].name, "queued");
        }
    }
    if (random_ && idle_motion && !resting_ && playing_.empty() && t_ - last_end_ > RANDOM_REST && t_ >= next_random_) {
        // Listening calls for small responses only; idling for fewer gestures, mixed with idle actions.
        std::vector<std::pair<std::string, float>> pool;
        float scale = 1.0f;
        if (state == State::Listening) {
            pool = {{"nod", 2.0f}, {"tilt", 1.0f}};
        } else if (state == State::Idle) {
            for (const auto& [g, w] : mood_gestures) pool.emplace_back(g, w * mood_share_);
            for (const auto& [i, w] : idle_pool_) pool.emplace_back(lib_.clips[i].name, w);
            scale = 1.5f;
        } else {
            pool = mood_gestures;
        }
        // Gestures it can make, less likely if made lately.
        std::vector<std::pair<size_t, float>> weighted;
        for (const auto& [g, w] : pool) {
            auto found = std::find_if(lib_.clips.begin(), lib_.clips.end(), [&](const Clip& c) { return c.name == g; });
            if (found == lib_.clips.end()) continue;
            size_t i = static_cast<size_t>(found - lib_.clips.begin());
            if (!playable(i) || disabled_[i]) continue;
            float wait = lib_.clips[i].big ? FRESH_BIG : FRESH_SMALL;
            float again = last_pick_ == i ? AGAIN : 1.0f;
            float weight = w * again * clampf((t_ - last_start_[i]) / wait, 0.0f, 1.0f);
            if (weight > 0.0f) weighted.emplace_back(i, weight);
        }
        float total = 0.0f;
        for (const auto& [i, w] : weighted) total += w;
        if (total > 0.0f) {
            float pick = next_random_number() * total;
            for (const auto& [i, w] : weighted) {
                if (pick < w) {
                    bool idle = lib_.clips[i].kind == Kind::Idle;
                    float strength = state == State::Listening ? 0.6f : idle ? 1.0f : fmax_(k, 0.5f);
                    if (begin(i, strength, idle ? kIdle : kMood).now()) {
                        started = std::make_pair(lib_.clips[i].name, idle ? "idle" : "mood");
                        last_pick_ = i;
                    }
                    break;
                }
                pick -= w;
            }
        }
        next_random_ = random_gap(scale);
    }

    // Each gesture adds its offsets, faded where it was cut short or let a channel go; the channels gestures hold
    // are busy, and the living motion there gives way, eased in and out.
    float add[kKeys] = {};
    float held[kChannels] = {};
    for (const Playing& p : playing_) {
        const Clip& clip = lib_.clips[p.clip];
        float whole = p.weight * fade(p.cut, t_);
        float weights[kChannels];
        uint16_t holds = clip.holds_as(p.mirrored);
        for (int c = 0; c < kChannels; ++c) {
            weights[c] = whole * fade(p.released[c], t_);
            if (holds & (1u << c)) held[c] = fmax_(held[c], fmin_(weights[c], 1.0f));
        }
        clip.sample(p.take, p.mirrored, p.at(t_), add, weights);
    }
    if (!smooth_eyelids_) {
        int lids = key_index("blink");
        float u = clampf((add[lids] - 0.35f) / 0.1f, 0.0f, 1.0f);
        add[lids] = u * u * (3.0f - 2.0f * u);
    }
    float step = dt / CUT_FADE;
    for (int c = 0; c < kChannels; ++c) busy_[c] += clampf(held[c] - busy_[c], -step, step);
    for (int key = 0; key < kKeys; ++key) control_slot(pose, key) *= 1.0f - GIVE_WAY * busy_[channel_of(key)];
    for (int key = 0; key < kKeys; ++key) {
        float mood_offset = offsets_[key].update(target[key], dt);
        float& v = control_slot(pose, key);
        v += mood_offset + add[key];
        v = one_sided(key) ? clampf(v, 0.0f, 1.0f) : clampf(v, -1.0f, 1.0f);
    }
    return started;
}

}  // namespace lite
