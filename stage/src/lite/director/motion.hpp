// Moods and gestures on the generic controls (Standard's stage/src/motion.rs, ported line for line without the
// 3D avatars' clip parts; the main project's docs/24-motion.md).
//
// An emotion is a mood: how lively the character is, its resting face and posture, and which gestures it makes by
// itself. A gesture is a short clip added on top of whatever the character is doing. Both come from the animation
// library (shared/stage/motions/library.json). Gestures hold channels (head, torso, eyes, brows, expression, arms,
// mouth, eyelids), so others can play at once on the rest; one that matters more takes a held channel over. The
// gestures the character starts by itself are kept to a few a minute.
#pragma once

#include <cstdint>
#include <array>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lite/director/behaviour.hpp"
#include "lite/json.hpp"

namespace lite {

constexpr int kKeys = 21;
constexpr int kChannels = 9;
extern const char* const kKeyNames[kKeys];       // the controls moods and gestures move
extern const char* const kChannelNames[kChannels];
float& control_slot(Controls& c, int key);
int key_index(std::string_view name);            // -1 when there is none

// Who started a gesture, by precedence.
constexpr uint8_t kReaction = 4, kAsked = 3, kSpeech = 2, kMood = 1, kIdle = 0;

enum class Kind : uint8_t { Gesture, Idle, Reaction };

struct Start {
    enum class What : uint8_t { Now, Queued, Skipped, Instead } what = What::Now;
    const char* why = "";   // Skipped: why
    size_t clip = 0;        // Instead: the clip played in its place
    bool now() const { return what == What::Now; }
};

struct Take {
    std::vector<std::pair<int, std::vector<std::pair<float, float>>>> tracks;   // control, (seconds, value) keys
    float duration = 0;
};

struct Clip {
    std::string name;
    std::vector<std::vector<int>> needs;   // each met by any one of its controls
    std::vector<Take> takes;
    float duration = 0;
    bool mirror = false, exact = false;
    std::optional<std::string> instead;
    float stroke = 0;
    bool holds_given = false, stroke_given = false;
    uint16_t holds = 0, touches = 0;
    Kind kind = Kind::Gesture;
    bool big = false;
    bool clip_only = false;   // only a 3D avatar with its own clip can make it: never on Lite

    uint16_t holds_as(bool mirrored) const;
    uint16_t touches_as(bool mirrored) const;
    float length(size_t take) const;
    void sample(size_t take, bool mirrored, float t, float (&out)[kKeys], const float (&weights)[kChannels]) const;
};

struct Mood {
    std::string name;
    std::vector<std::pair<int, float>> offsets;
    float energy = 1, beats = 1;
    float every_lo = 10, every_hi = 20;
    std::vector<std::pair<std::string, float>> gestures;
    std::optional<std::string> on_enter;
};

struct Library {
    std::vector<Mood> moods;
    std::vector<Clip> clips;
    // Read the library's JSON (objects read in name order, as Standard reads them). False, and why, if invalid.
    static bool parse(std::string_view text, Library& out, std::string& error);
};

bool parse_clip(const std::string& name, const json::Value& g, Kind section, Clip& out, std::string& error);
// A clip as the library writes it (Standard's Clip::to_json): its kind, what it needs, its tracks (keys rounded to
// thousandths), its other takes, its flags, what plays instead, what it holds and when it lands; keys in name order,
// as Standard's JSON keeps them.
json::Value clip_json(const Clip& clip);

class Motion {
public:
    // has(control) says whether the character has a setting for a control.
    template <class Has>
    Motion(Library lib, Has has, uint64_t seed) : lib_(std::move(lib)) {
        for (int k = 0; k < kKeys; ++k) has_[k] = has(kKeyNames[k]);
        init(seed);
    }

    void set_variation(bool on) { vary_ = on; }
    void set_random(bool on) { random_ = on; }
    void set_idle(std::span<const std::pair<const char*, float>> pool, float mood_share);
    void set_pace(float pace);
    void set_resting(bool resting) { resting_ = resting; }
    void set_smooth_eyelids(bool smooth) { smooth_eyelids_ = smooth; }
    void set_disabled(std::span<const std::string> names);
    void set_expressiveness(float x);
    void set_face(bool on) { face_ = on; }

    // Change mood; returns the gesture its entry started, if any. False (and why) for an unknown emotion.
    bool set_emotion(std::string_view name, float intensity, std::optional<std::string>& started, std::string& error);
    bool play(std::string_view name, float intensity, Start& out, std::string& error);
    bool suggest(std::string_view name, float intensity, Start& out, std::string& error);
    bool react(std::string_view name);
    // Add or change a clip from its library entry; put one back, or take an added one away.
    bool define(const json::Value& entry, std::string& name, std::string& error);
    bool undefine(std::string_view name, std::string& error);

    // Advance and add the mood and any gestures to the controls. Returns a gesture that started without a
    // command, and why ("queued", "mood" or "idle").
    std::optional<std::pair<std::string, const char*>> apply(float dt, Controls& pose, State state, bool idle_motion);

    std::pair<float, float> style() const { return {energy_.value, beats_.value}; }
    const std::string& mood() const { return lib_.moods[mood_].name; }
    const std::string& clip_name(size_t i) const { return lib_.clips[i].name; }
    std::vector<std::string> gestures() const;
    std::vector<std::string> actions() const;
    std::vector<std::string> emotions() const;
    std::vector<std::pair<std::string, float>> strokes() const;
    std::vector<std::string> playing() const;
    const Library& library() const { return lib_; }
    // Every clip as the library writes it, and whether it was changed or added on the device ("origin"), whether this
    // character can make it, itself or with a stand-in ("can"), and which ("as"): Standard's describe, for the
    // settings page's gesture editor.
    json::Value describe() const;
    // Which gesture holds each channel now, by channel (Standard's holders); and what the budget has used in the last
    // minute: gestures started by the character itself, big ones among them, those its mood started, idle actions.
    std::vector<std::pair<const char*, std::string>> holders() const;
    std::array<int, 4> budget_used() const;

private:
    struct Playing {
        size_t clip;
        float start, weight;
        size_t take;
        bool mirrored;
        float speed;
        uint8_t priority;
        std::optional<float> cut;
        std::optional<float> released[kChannels];
        uint16_t holding(const Clip& c) const;
        float at(float t) const { return (t - start) * speed; }
    };
    struct Recent {
        float at;
        uint8_t priority;
        bool big;
    };

    Library lib_;
    std::vector<bool> available_, available_mirrored_;
    bool has_[kKeys] = {};
    std::vector<Clip> builtin_;
    std::vector<bool> removed_;
    bool vary_ = false;
    size_t mood_ = 0;
    float intensity_ = 1;
    Spring offsets_[kKeys];
    Spring energy_, beats_;
    std::vector<Playing> playing_;
    float last_end_ = 0, t_ = 0;
    bool random_ = true;
    float next_random_ = 0;
    uint64_t rng_ = 1;
    bool face_ = true;
    std::vector<std::pair<size_t, float>> queued_;
    float busy_[kChannels] = {};
    std::deque<Recent> recent_;
    std::vector<float> last_start_;
    std::optional<size_t> last_pick_;
    std::vector<std::pair<size_t, float>> idle_pool_;
    float pace_ = 1;
    bool resting_ = false;
    float mood_share_ = 0.5f;
    bool smooth_eyelids_ = true;
    std::vector<bool> disabled_;
    float expressiveness_ = 1;

    void init(uint64_t seed);
    bool can(const Clip& c, bool mirrored) const;
    bool playable(size_t i) const;
    std::optional<size_t> resolve(size_t i) const;
    std::optional<size_t> find(std::string_view name) const;
    float next_random_number();
    float random_gap(float scale);
    const char* within_budget(size_t clip, uint8_t priority) const;   // nullptr: within it
    Start begin(size_t i, float intensity, uint8_t priority);
    Start begin_for(size_t i, size_t j, float intensity, uint8_t priority);
};

}  // namespace lite
