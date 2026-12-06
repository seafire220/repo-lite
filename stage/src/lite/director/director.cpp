#include "lite/director/director.hpp"

#include <cmath>
#include <span>

namespace lite {

namespace {

constexpr float BORED_AFTER = 600.0f;     // a quiet spell this long makes the character fully bored
constexpr float RETURN_AFTER = 900.0f;    // after this long without anyone, a returning person is greeted
constexpr float DOZE_AFTER = 480.0f;      // at night, after this long without anyone, it may doze off
constexpr float DOZE_SLEEPINESS = 0.6f;
constexpr float DEFAULT_HOUR = 14.0f;
constexpr float VOICE_ON = 0.15f;
constexpr float VOICE_OFF = 0.08f;
constexpr float NOD_PAUSE = 0.25f;
constexpr float NOD_AFTER = 0.8f;
constexpr float NOD_GAP = 2.5f;
constexpr float NOD_CHANCE = 0.55f;
constexpr float ONSET_QUIET = 1.5f;
constexpr float HEARD_STALE = 0.5f;

struct Point {
    float h, v;
};
constexpr Point SLEEPY_BY_HOUR[] = {{0.0f, 0.85f}, {5.0f, 0.75f}, {7.0f, 0.3f}, {8.5f, 0.0f},
                                    {21.0f, 0.0f}, {22.5f, 0.45f}, {23.5f, 0.75f}, {24.0f, 0.85f}};
constexpr Point ENERGY_BY_HOUR[] = {{0.0f, 0.6f}, {6.0f, 0.7f}, {8.0f, 1.1f}, {11.0f, 1.05f},
                                    {14.0f, 1.0f}, {18.0f, 0.95f}, {21.0f, 0.85f}, {24.0f, 0.6f}};
constexpr Point MORNING[] = {{0.0f, 0.0f}, {6.0f, 0.0f}, {7.5f, 1.0f}, {10.0f, 1.0f}, {11.5f, 0.0f}, {24.0f, 0.0f}};

float by_hour(std::span<const Point> table, float hour) {
    float h = rem_euclid(hour, 24.0f);
    for (size_t i = 0; i + 1 < table.size(); ++i) {
        Point a = table[i], b = table[i + 1];
        if (h <= b.h) return a.v + (b.v - a.v) * clampf((h - a.h) / fmax_(b.h - a.h, 1e-6f), 0.0f, 1.0f);
    }
    return table.empty() ? 0.0f : table.back().v;
}

void ease(float& value, float target, float dt, float seconds) {
    value += (target - value) * (1.0f - std::exp(-dt / fmax_(seconds, 1e-3f)));
}

}  // namespace

Director::Director() = default;

float Director::random() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 7;
    rng_ ^= rng_ << 17;
    return static_cast<float>(rng_ >> 40) / static_cast<float>(1ull << 24);
}

void Director::set_clock(float hour) {
    clock_ = std::make_pair(t_, rem_euclid(hour, 24.0f));
    // The hour sets how sleepy it is at once, rather than over minutes, when the stage starts.
    if (t_ < 5.0f) sleepiness = by_hour(SLEEPY_BY_HOUR, hour);
}

float Director::hour() const {
    if (!clock_) return DEFAULT_HOUR;
    return rem_euclid(clock_->second + (t_ - clock_->first) / 3600.0f, 24.0f);
}

void Director::set_temperament(float e, float expression) {
    temper_energy_ = clampf(e, 0.4f, 1.6f);
    temper_expression_ = clampf(expression, 0.4f, 1.6f);
}

std::vector<const char*> Director::on_state(State state) {
    State before = state_;
    state_ = state;
    if (state == State::Idle) return {};
    std::vector<const char*> reactions = contact();
    // Spoken to: it looks up at you.
    if (state == State::Listening && before != State::Listening && reactions.empty()) {
        reactions.push_back("look_up");
        last_look_up_ = t_;
    }
    if (state == State::Listening) {
        talking_ = false;
        quiet_run_ = 0.0f;
        responded_ = true;
    }
    return reactions;
}

void Director::hear(float level) {
    heard_ = clampf(level, 0.0f, 1.0f);
    heard_at_ = t_;
}

void Director::listen(float dt, std::vector<const char*>& reactions, std::vector<std::pair<const char*, float>>& responses) {
    bool fresh = t_ - heard_at_ < HEARD_STALE;
    float level = fresh ? heard_ : 0.0f;
    if (talking_) {
        if (level < VOICE_OFF) {
            quiet_run_ += dt;
            if (quiet_run_ >= 0.15f) talking_ = false;
        } else {
            quiet_run_ = 0.0f;
            talk_run_ += dt;
            ease(their_energy_, level, dt, 2.0f);
        }
    } else if (level > VOICE_ON) {
        if (quiet_run_ >= ONSET_QUIET && t_ - last_look_up_ > 3.0f) {
            reactions.push_back("look_up");
            last_look_up_ = t_;
        }
        talking_ = true;
        talk_run_ = 0.0f;
        quiet_run_ = 0.0f;
        responded_ = false;
        attention = 1.0f;
    } else {
        quiet_run_ += dt;
    }
    bool pause = !talking_ && quiet_run_ >= NOD_PAUSE;
    if (pause && !responded_ && talk_run_ >= NOD_AFTER && t_ - last_response_ > NOD_GAP) {
        responded_ = true;
        if (random() < NOD_CHANCE * temper_expression_) {
            last_response_ = t_;
            float pick = random();
            float strength = 0.35f + 0.3f * their_energy_;
            if (pick < 0.6f) responses.emplace_back("nod", strength);
            else if (pick < 0.8f) responses.emplace_back("brow_flash", strength * 0.8f);
            else responses.emplace_back("tilt", strength);
        }
    }
}

bool Director::hearing() const { return state_ == State::Listening && t_ - heard_at_ < 2.0f; }

std::vector<const char*> Director::contact() {
    std::vector<const char*> reactions;
    if (dozing) {
        dozing = false;
        reactions.push_back("wake");
    }
    if (t_ - last_contact_ > RETURN_AFTER) reactions.push_back("greet");
    last_contact_ = t_;
    attention = fmax_(attention, 0.9f);
    return reactions;
}

Direction Director::update(float dt) {
    t_ += dt;
    float h = hour();
    bool alone = state_ == State::Idle;
    if (!alone) last_contact_ = t_;
    float quiet = t_ - last_contact_;
    Direction out;
    if (state_ == State::Listening) listen(dt, out.reactions, out.responses);

    // Attention: up quickly when talking, down slowly when alone.
    switch (state_) {
        case State::Listening:
        case State::Speaking: ease(attention, 1.0f, dt, 0.5f); break;
        case State::Thinking: ease(attention, 0.8f, dt, 0.5f); break;
        case State::Idle: ease(attention, 0.15f, dt, 90.0f); break;
    }
    // Boredom grows through a quiet spell; any contact ends it.
    if (alone) boredom = fmin_(boredom + dt / BORED_AFTER, 1.0f);
    else ease(boredom, 0.0f, dt, 2.0f);
    // Sleepiness follows the hour, more so after a long quiet spell, less while talking.
    float sleepy =
        clampf(by_hour(SLEEPY_BY_HOUR, h) * (0.85f + 0.3f * boredom) - 0.3f * fmax_(attention - 0.15f, 0.0f), 0.0f, 1.0f);
    ease(sleepiness, sleepy, dt, 60.0f);
    float lively = by_hour(ENERGY_BY_HOUR, h) * (1.0f - 0.5f * sleepiness) * (0.9f + 0.2f * attention);
    ease(energy, lively * temper_energy_, dt, 10.0f);

    // Dozing: only alone, at night, after a long quiet spell.
    if (alone && !dozing && sleepiness > DOZE_SLEEPINESS && quiet > DOZE_AFTER) dozing = true;
    float drowsy_target = dozing ? 1.0f : alone ? 0.45f * fmax_(sleepiness - 0.2f, 0.0f) : 0.15f * fmax_(sleepiness - 0.2f, 0.0f);
    // Eyes close slowly, open quickly.
    float speed = drowsy_target > drowsy_ ? 4.0f : 0.3f;
    ease(drowsy_, drowsy_target, dt, speed);

    float b = boredom, s = sleepiness, a = attention, e = energy;
    float morning = by_hour(MORNING, h);
    float alert = 1.0f - 0.7f * s;
    if (!dozing) {
        // Sleepy, it looks about less and yawns and nods off more.
        out.idle = {
            {"look_around", (1.5f + 1.0f * b) * (1.0f - 0.9f * s)},
            {"look_out_window", (0.7f + 2.0f * b) * (1.0f - 0.6f * s)},
            {"look_over_shoulder", (0.5f + 0.8f * b) * (1.0f - 0.8f * s)},
            {"glance", 0.6f + 1.2f * a},
            {"settle", 1.0f},
            {"hum_sway", 0.8f * fmin_(e, 1.2f) * (1.0f - s) * temper_expression_},
            {"stretch", (0.3f + 1.2f * b + 0.8f * morning) * temper_expression_ * (1.0f - 0.5f * s)},
            {"yawn", 3.5f * s + 0.2f * b},
            {"nod_off", 5.0f * fmax_(s - 0.45f, 0.0f)},
        };
    }
    // Bored: idle actions come more often; low energy or reserved: less often. While it hears the person, its
    // responses come in their pauses, not by chance.
    if (alone) out.pace = (1.2f - 0.4f * b) / clampf(e * temper_expression_, 0.4f, 1.5f);
    else if (hearing()) out.pace = 4.0f;
    else out.pace = 1.0f / clampf(e * temper_expression_, 0.5f, 1.5f);
    // Listening, it matches the person's energy a little: livelier when they sound animated.
    float matching = hearing() ? 0.8f + 0.6f * their_energy_ : 1.0f;
    out.drowsy = drowsy_;
    out.liveliness = e * (1.0f - 0.8f * drowsy_) * matching;
    out.resting = dozing || hearing();
    out.mood_share = 0.5f * alert;
    return out;
}

}  // namespace lite
