// The hair physics against the reference (the main project's lite_export.Physics, Inox2D's model), frame by
// frame while the test character's head turns.
#include "check.hpp"
#include "image.hpp"
#include "lite/json.hpp"
#include "lite/physics.hpp"

using namespace lite;

TEST(physics_follows_the_reference_while_the_head_turns) {
    std::vector<uint8_t> bytes;
    host::read_file(check::shared("studio/fixtures/lite/fixture.lpup"), bytes);
    std::string error, text;
    auto p = Puppet::load(bytes, error);
    REQUIRE(p);
    host::read_text(check::shared("studio/fixtures/lite/expected.json"), text);
    json::Value want;
    CHECK(json::parse(text, want));
    const auto& record = want["physics"];
    float dt = static_cast<float>(record["dt"].number());
    int angle = p->param_index("ParamAngleX");
    Pose pose(*p);
    Physics physics(*p);
    std::vector<float> values = p->defaults();
    double worst = 0;
    size_t frames = record["ParamAngleX"].size();
    CHECK(frames > 100);
    for (size_t f = 0; f < frames; ++f) {
        values = p->defaults();
        values[angle] = static_cast<float>(record["ParamAngleX"][f].number());
        pose.update_nodes(values);
        physics.step(pose, values, dt);
        for (const auto& [name, number] : record["outputs"][f].members())
            worst = std::max(worst, std::fabs(values[p->param_index(name)] - number.number()));
    }
    std::printf("  largest difference from the reference: %.6f\n", worst);
    CHECK(worst < 2e-3);
}

TEST(physics_keeps_still_hair_still_and_ignores_no_time) {
    std::vector<uint8_t> bytes;
    host::read_file(check::shared("studio/fixtures/lite/fixture-small.lpup"), bytes);
    std::string error;
    auto p = Puppet::load(bytes, error);
    REQUIRE(p);
    Pose pose(*p);
    Physics physics(*p);
    std::vector<float> values = p->defaults();
    int hair = p->param_index("ParamHairFront");
    values[hair] = 0.5f;
    pose.update_nodes(values);
    physics.step(pose, values, 0.0f);
    CHECK(values[hair] == 0.5f);   // no time, no change
    for (int i = 0; i < 60; ++i) physics.step(pose, values, 1.0f / 60.0f);
    CHECK_NEAR(values[hair], 0.0, 1e-6);
    physics.step(pose, values, 1e6f);   // a frame after a long pause is cut to 10 seconds, and stays finite
    CHECK(std::isfinite(values[hair]));
}
