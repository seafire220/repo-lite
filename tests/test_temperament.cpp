// A character's temperament (core/temperament.hpp) against Standard's own (fixtures/temperament.json, recorded by
// tools/record_standard/record_temperament.py): what it suggests from a personality, what it keeps of the page's
// values, what it tells the stage.
#include <fstream>
#include <sstream>

#include "check.hpp"
#include "lite/core/temperament.hpp"
#include "lite/json.hpp"

using lite::json::Value;
namespace temperament = lite::core::temperament;

TEST(temperament_as_standards_is) {
    std::ifstream f(check::fixture("temperament.json"));
    std::stringstream s;
    s << f.rdbuf();
    Value recorded;
    REQUIRE(lite::json::parse(s.str(), recorded));
    REQUIRE(recorded["suggest"].size() >= 10 && recorded["clean"].size() >= 10);
    for (const auto& c : recorded["suggest"].items()) {
        const temperament::Values got = temperament::suggest(c["personality"].string());
        const bool same = got.liveliness == c["suggested"]["liveliness"].number(-1) &&
                          got.expressiveness == c["suggested"]["expressiveness"].number(-1);
        if (!same)
            std::fprintf(stderr, "  suggested %.2f %.2f for \"%s\", Standard %s\n", got.liveliness, got.expressiveness,
                         c["personality"].string().c_str(), lite::json::dump(c["suggested"]).c_str());
        CHECK(same);
    }
    for (const auto& c : recorded["clean"].items()) {
        const temperament::Values kept = temperament::clean(c["values"]);
        const auto [energy, expressiveness] = temperament::for_stage(c["values"]);
        const bool same = kept.liveliness == c["clean"]["liveliness"].number(-1) &&
                          kept.expressiveness == c["clean"]["expressiveness"].number(-1) &&
                          energy == c["for_stage"]["energy"].number(-1) &&
                          expressiveness == c["for_stage"]["expressiveness"].number(-1);
        if (!same)
            std::fprintf(stderr, "  %s: kept %.2f %.2f, told %.2f %.2f; Standard %s %s\n", lite::json::dump(c["values"]).c_str(),
                         kept.liveliness, kept.expressiveness, energy, expressiveness, lite::json::dump(c["clean"]).c_str(),
                         lite::json::dump(c["for_stage"]).c_str());
        CHECK(same);
    }
}
