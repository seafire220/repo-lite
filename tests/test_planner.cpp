// The speech planner against Standard's: the main project's recording of what its planner plans for a set of
// sentences (fixtures/planner.json, made by tools/record_standard/record_planner.py), with the same seeds.
#include <cstdlib>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/planner.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

namespace {

std::string fixture(const char* name) {
    const char* dir = std::getenv("LITE_FIXTURE_DIR");
    return (dir ? std::string(dir) : check::fixture("")) + "/" + name;
}

std::set<std::string> names(const json::Value& list) {
    std::set<std::string> out;
    for (const auto& v : list.items()) out.insert(v.string());
    return out;
}

}  // namespace

TEST(planner_random_numbers_are_pythons) {
    std::string text;
    REQUIRE(host::read_text(fixture("planner.json"), text));
    json::Value want;
    REQUIRE(json::parse(text, want));
    const uint64_t seeds[] = {0, 1, 42, (uint64_t(1) << 40) + 7};
    for (size_t i = 0; i < 4; ++i) CHECK(PyRandom(seeds[i]).random() == want["random"][i].number());
}

TEST(planner_plans_as_standards_does) {
    std::string text;
    REQUIRE(host::read_text(fixture("planner.json"), text));
    json::Value want;
    REQUIRE(json::parse(text, want));
    Planner planner(0);
    int same = 0;
    for (const auto& c : want["plans"].items()) {
        planner.rng = PyRandom(static_cast<uint64_t>(c["seed"].number()));
        planner.expressiveness = static_cast<float>(c["expressiveness"].number());
        std::map<std::string, float> strokes;
        for (const auto& [k, v] : c["strokes"].members()) strokes[k] = static_cast<float>(v.number());
        auto got = planner.plan(c["text"].string(), names(c["available"]), names(c["asked"]), c["first"].boolean(),
                                c["strokes"].is_object() ? &strokes : nullptr);
        const auto& plan = c["plan"];
        bool ok = got.has_value() != plan.is_null();
        if (ok && got) {
            ok = got->syllables == plan["syllables"].string() && got->events.size() == plan["events"].size() &&
                 got->at.size() == plan["timing"]["at"].size() && got->clauses.size() == plan["timing"]["clauses"].size() &&
                 std::fabs(got->length - plan["timing"]["length"].number()) < 1e-3;
            for (size_t i = 0; ok && i < got->events.size(); ++i) {
                const auto& e = plan["events"][i];
                ok = std::get<0>(got->events[i]) == static_cast<int>(e[0].number()) && std::get<1>(got->events[i]) == e[1].string() &&
                     std::fabs(std::get<2>(got->events[i]) - e[2].number()) < 1e-4;
            }
            for (size_t i = 0; ok && i < got->at.size(); ++i) ok = std::fabs(got->at[i] - plan["timing"]["at"][i].number()) < 1e-3;
            for (size_t i = 0; ok && i < got->clauses.size(); ++i) {
                const auto& w = plan["timing"]["clauses"][i];
                ok = got->clauses[i].syllable == static_cast<int>(w[0].number()) && std::fabs(got->clauses[i].at - w[1].number()) < 1e-3 &&
                     (got->clauses[i].end ? "end" : "clause") == w[2].string();
            }
        }
        if (!ok) {
            std::fprintf(stderr, "  differs: \"%s\"\n", c["text"].string().c_str());
            if (got) {
                std::fprintf(stderr, "    here: %s, %zu events:", got->syllables.c_str(), got->events.size());
                for (auto& [k, n, s] : got->events) std::fprintf(stderr, " [%d %s %.2f]", k, n.c_str(), s);
                std::fprintf(stderr, "; %zu clauses\n", got->clauses.size());
            }
            std::fprintf(stderr, "    Standard: %s, %zu events, %zu clauses\n", plan["syllables"].string().c_str(),
                         plan["events"].size(), plan["timing"]["clauses"].size());
        }
        same += ok;
        CHECK(ok);
    }
    std::printf("  %d of %zu sentences planned as Standard plans them\n", same, want["plans"].size());
}

TEST(planner_guesses_feelings_as_standards_does) {
    std::string text;
    REQUIRE(host::read_text(fixture("planner.json"), text));
    json::Value want;
    REQUIRE(json::parse(text, want));
    for (const auto& f : want["feelings"].items()) {
        auto got = guess_feeling(f["text"].string());
        bool ok = f["feeling"].is_null() ? !got : (got && *got == f["feeling"].string());
        if (!ok) std::fprintf(stderr, "  \"%s\": %s here\n", f["text"].string().c_str(), got ? got->c_str() : "none");
        CHECK(ok);
    }
}

TEST(planner_words_follow_standards_pattern) {
    auto w = find_words("Don't—stop! It's re-done, isn’t it? _x_ 42");
    std::vector<std::string> texts;
    for (const auto& x : w) texts.push_back(x.text);
    CHECK((texts == std::vector<std::string>{"Don't", "stop", "It's", "re-done", "isn\xE2\x80\x99t", "it", "x", "42"}));
    auto [sylls, length] = syllables_from_spelling("time");
    CHECK(sylls.size() == 1 && sylls[0].first == 'i' && length == 4.0f);
}
