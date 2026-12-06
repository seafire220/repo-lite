// The director: what the character feels like doing, between and around the conversation (Standard's
// stage/src/director.rs, ported line for line; the main project's docs/26-animation-director.md, step 4).
//
// It keeps four slow drives (attention, boredom, sleepiness, energy) and from them chooses the idle actions the
// character makes when nobody is talking, how lively its idle motion is, and how drowsy it looks; after a long
// quiet spell at night it dozes. The time of day comes from the core ({"clock": 21.5}).
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lite/director/behaviour.hpp"

namespace lite {

// What the director wants from the rest of the stage this frame.
struct Direction {
    float drowsy = 0, liveliness = 1, pace = 1;
    bool resting = false;
    std::vector<std::pair<const char*, float>> idle;   // idle actions and their weights
    float mood_share = 0.5f;
    std::vector<const char*> reactions;                 // reactions to play now
    std::vector<std::pair<const char*, float>> responses;   // responses to the person, with a strength
};

class Director {
public:
    Director();

    void set_clock(float hour);
    float hour() const;
    void set_temperament(float energy, float expression);
    float expressiveness() const { return temper_expression_; }
    // The conversation state changed; returns reactions to play now.
    std::vector<const char*> on_state(State state);
    void hear(float level);
    // Someone is there (the button, or a touch); returns reactions to play now.
    std::vector<const char*> poke() { return contact(); }
    Direction update(float dt);

    float attention = 0.3f, boredom = 0, sleepiness = 0, energy = 1;
    bool dozing = false;

private:
    float t_ = 0;
    std::optional<std::pair<float, float>> clock_;   // (stage time when set, hour then)
    State state_ = State::Idle;
    float last_contact_ = 0;
    float drowsy_ = 0;
    float temper_energy_ = 1, temper_expression_ = 1;
    float heard_ = 0, heard_at_ = -std::numeric_limits<float>::infinity();
    bool talking_ = false;
    float talk_run_ = 0, quiet_run_ = 0;
    bool responded_ = true;
    float last_response_ = -std::numeric_limits<float>::infinity();
    float last_look_up_ = -std::numeric_limits<float>::infinity();
    float their_energy_ = 0.3f;
    uint64_t rng_ = 0x9E3779B97F4A7C15ull;

    float random();
    void listen(float dt, std::vector<const char*>& reactions, std::vector<std::pair<const char*, float>>& responses);
    bool hearing() const;
    std::vector<const char*> contact();
};

}  // namespace lite
