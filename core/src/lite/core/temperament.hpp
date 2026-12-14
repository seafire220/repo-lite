// A character's temperament, as Standard's (the main project's core/companion/temperament.py): how lively (calm to
// lively) and how expressive (reserved to expressive), each 0 to 1 (0.5 usual), set on the settings page with two
// sliders and suggested from the personality's words (a shy character moves less and looks away; a bubbly one
// gestures more). The stage turns them into how lively the idle motion is and how often and how big its own
// gestures are; the speech planner into how many gestures go with the words. Checked against Standard's recording
// (fixtures/temperament.json).
#pragma once

#include <string_view>
#include <utility>

#include "lite/json.hpp"

namespace lite::core::temperament {

struct Values {
    double liveliness = 0.5, expressiveness = 0.5;
};

// Starting values from a personality's words.
Values suggest(std::string_view personality);
// A temperament from the settings page: both values, 0 to 1, to the hundredth (what is missing or not a number: 0.5).
Values clean(const json::Value& values);
// What the stage is told: (energy, expressiveness), each 0.6 to 1.4, 1 usual.
std::pair<double, double> for_stage(const json::Value& values);
json::Value to_json(const Values& values);

}  // namespace lite::core::temperament
