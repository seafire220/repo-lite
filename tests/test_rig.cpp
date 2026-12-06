// The hand-rigged test character (fixtures/rig/, studio/lite_fixture_rig.py): settings with two axes, a binding to
// the nearest key, a setting that changes the drawing order, a joint locked to the root, masks, every blend mode,
// tints, a composite and a spring pendulum on a two-axis setting. Lite must place it as Standard's rules do, draw
// it as Standard's stage drew it, and reach its Inochi2D-named settings from the stage's controls.
#include <cstring>

#include "check.hpp"
#include "image.hpp"
#include "lite/director/mapping.hpp"
#include "lite/json.hpp"
#include "lite/physics.hpp"
#include "lite/raster.hpp"
#include "scene.hpp"

using namespace lite;

namespace {

std::unique_ptr<Puppet> rig(const char* name = "rig/fixture.lpup") {
    std::vector<uint8_t> bytes;
    host::read_file(check::fixture(name), bytes);
    std::string error;
    auto p = Puppet::load(bytes, error);
    if (!p) std::fprintf(stderr, "  %s: %s\n", name, error.c_str());
    return p;
}

json::Value read_json(const char* name) {
    std::string text;
    host::read_text(check::fixture(name), text);
    json::Value v;
    json::parse(text, v);
    return v;
}

}  // namespace

TEST(rig_loads_with_its_composite_masks_and_two_axis_settings) {
    for (const char* name : {"rig/fixture.lpup", "rig/fixture-small.lpup"}) {
        auto p = rig(name);
        REQUIRE(p);
        CHECK(p->composites.size() == 1);
        CHECK(p->composites[0].parts.size() == 3);
        CHECK(p->composites[0].look.blend == Blend::Multiply);
        int head = p->param_index("Head:: Yaw-Pitch");
        REQUIRE(head >= 0);
        CHECK(p->params[head].two_axes && p->params[head].y.keys.size() == 3);
        int masked = 0;
        for (const Part& part : p->parts) masked += !part.look.masks.by.empty();
        CHECK(masked == 3);   // the irises and the shine; the shadow inside the composite has none (as Standard)
    }
}

TEST(rig_poses_match_standards_rules) {
    auto p = rig();
    REQUIRE(p);
    auto want = read_json("rig/expected.json");
    Pose pose(*p);
    double worst = 0, worst_opacity = 0;
    int orders = 0;
    for (const auto& item : want["poses"].items()) {
        Values values = host::settings(*p, item["set"]);
        pose.update(values);
        for (size_t i = 0; i < p->parts.size(); ++i) {
            const auto& part = item["parts"][p->parts[i].name];
            auto points = pose.points(static_cast<int>(i));
            CHECK(part["points"].size() == points.size() * 2);
            for (size_t k = 0; k < points.size() && 2 * k + 1 < part["points"].size(); ++k) {
                worst = std::max(worst, std::fabs(points[k].x - part["points"][2 * k].number()));
                worst = std::max(worst, std::fabs(points[k].y - part["points"][2 * k + 1].number()));
            }
            worst_opacity = std::max(worst_opacity, std::fabs(pose.opacity(static_cast<int>(i)) - part["opacity"].number()));
        }
        for (size_t c = 0; c < p->composites.size(); ++c)
            worst_opacity = std::max(worst_opacity, std::fabs(pose.composite_opacity(static_cast<int>(c)) -
                                                              item["composites"][p->composites[c].name].number()));
        // The drawing order: each entry a name, a composite followed by its parts' names.
        const auto& order = item["order"];
        bool same = order.size() == pose.order().size();
        for (size_t k = 0; same && k < order.size(); ++k) {
            const DrawItem& d = pose.order()[k];
            std::vector<std::string> mine;
            if (d.composite) {
                mine.push_back(p->composites[d.index].name);
                for (int part : pose.composite_order(d.index)) mine.push_back(p->parts[part].name);
            } else {
                mine.push_back(p->parts[d.index].name);
            }
            same = mine.size() == order[k].size();
            for (size_t j = 0; same && j < mine.size(); ++j) same = mine[j] == order[k][j].string();
        }
        if (!same) {
            ++orders;
            std::fprintf(stderr, "  %s: drawn in another order\n", item["name"].string().c_str());
        }
    }
    std::printf("  largest difference from Standard's rules: %.5f units, opacity %.6f; orders differing: %d\n", worst,
                worst_opacity, orders);
    CHECK(worst < 0.01);
    CHECK(worst_opacity < 1e-5);
    CHECK(orders == 0);
}

TEST(rig_hand_goes_behind_the_body_and_in_front) {
    auto p = rig();
    REQUIRE(p);
    Pose pose(*p);
    auto place = [&](const char* name) {
        for (size_t k = 0; k < pose.order().size(); ++k)
            if (!pose.order()[k].composite && p->parts[pose.order()[k].index].name == name) return static_cast<int>(k);
        return -1;
    };
    Values values = p->defaults();
    int arm = p->param_index("Arm:: Move");
    values[arm].x = -1.0f;
    pose.update(values);
    CHECK(place("16_hand") < place("10_body"));
    values[arm].x = 1.0f;
    pose.update(values);
    CHECK(place("16_hand") > place("20_face"));
}

TEST(rig_draws_as_standards_stage_does) {
    auto p = rig();
    REQUIRE(p);
    auto info = read_json("rig/frames.json"), want = read_json("rig/expected.json");
    int w = static_cast<int>(info["size"][0].number()), h = static_cast<int>(info["size"][1].number());
    std::array<float, 4> view;
    for (int k = 0; k < 4; ++k) view[k] = static_cast<float>(info["view"][k].number());
    uint32_t background;
    CHECK(host::parse_colour(info["background"].string(), background));
    std::vector<std::string> skip;
    for (const auto& s : info["by_physics"].items()) skip.push_back(s.string());
    Camera camera = Camera::fit(view, w, h, static_cast<float>(info["margin"].number()));
    double worst_mean = 0, worst_far = 0;
    CHECK(info["frames"].size() == want["poses"].size());
    for (size_t i = 0; i < info["frames"].size(); ++i) {
        auto values = host::settings(*p, want["poses"][i]["set"], skip);
        for (int rows : {0, 24}) {   // whole, and in strips: masks and composites must join across strips
            auto mine = host::render(*p, values, w, h, camera, background, Filter::Bilinear, rows);
            host::Picture theirs;
            CHECK(host::read_png(check::fixture("rig/" + info["frames"][i]["file"].string()), theirs));
            auto d = host::compare(mine, theirs);
            worst_mean = std::max(worst_mean, d.mean);
            worst_far = std::max(worst_far, d.far_share);
            if (d.mean > 1.0 || d.far_share > 0.005)
                std::fprintf(stderr, "  %s: mean %.3f, far %.2f%%\n", info["frames"][i]["pose"].string().c_str(), d.mean,
                             100 * d.far_share);
        }
    }
    std::printf("  largest mean difference from Standard's frames: %.3f of 255; most pixels far off: %.2f%%\n",
                worst_mean, 100 * worst_far);
    CHECK(worst_mean <= 1.0);
    CHECK(worst_far <= 0.005);
}

TEST(rig_physics_gives_two_axis_settings_as_the_reference) {
    auto p = rig();
    REQUIRE(p);
    auto want = read_json("rig/expected.json");
    const auto& record = want["physics"];
    float dt = static_cast<float>(record["dt"].number());
    int moved = p->param_index(record["setting"].string());
    REQUIRE(moved >= 0);
    Pose pose(*p);
    Physics physics(*p);
    double worst = 0;
    for (size_t f = 0; f < record["values"].size(); ++f) {
        Values values = p->defaults();
        values[moved] = {static_cast<float>(record["values"][f][0].number()), static_cast<float>(record["values"][f][1].number())};
        pose.update_nodes(values);
        physics.step(pose, values, dt);
        for (const auto& [name, number] : record["outputs"][f].members()) {
            Vec2 v = values[p->param_index(name)];
            if (number.is_array()) {
                worst = std::max(worst, std::fabs(v.x - number[0].number()));
                worst = std::max(worst, std::fabs(v.y - number[1].number()));
            } else {
                worst = std::max(worst, std::fabs(v.x - number.number()));
            }
        }
    }
    std::printf("  largest difference from the reference: %.6f\n", worst);
    CHECK(worst < 2e-3);
}

TEST(rig_controls_reach_inochi2d_named_settings_on_either_axis) {
    auto p = rig();
    REQUIRE(p);
    Mapper m = Mapper::automatic(*p);
    int head = p->param_index("Head:: Yaw-Pitch"), mouth = p->param_index("Mouth:: Shape");
    auto target = [&](Control c) -> const Target* {
        for (const auto& [control, t] : m.targets())
            if (control == c) return &t;
        return nullptr;
    };
    REQUIRE(target(Control::HeadYaw) && target(Control::HeadPitch) && target(Control::MouthOpen));
    CHECK(target(Control::HeadYaw)->param == head && target(Control::HeadYaw)->axis == 0);
    CHECK(target(Control::HeadPitch)->param == head && target(Control::HeadPitch)->axis == 1);
    CHECK(target(Control::MouthOpen)->param == mouth && target(Control::MouthOpen)->axis == 1);
    Controls c;
    c.head_yaw = 1.0f;
    c.head_pitch = -0.5f;
    c.mouth_open = 1.0f;
    Values values = p->defaults();
    m.resolve(c, values);
    CHECK_NEAR(values[head].x, 1.0, 1e-6);
    CHECK_NEAR(values[head].y, -0.5, 1e-6);
    CHECK_NEAR(values[mouth].y, 1.0, 1e-6);
    CHECK_NEAR(values[mouth].x, 0.0, 1e-6);   // the other axis keeps its default
    // The owner's movement settings can name either axis.
    json::Value spec;
    REQUIRE(json::parse(R"({"smile": {"param": "Mouth:: Shape", "axis": "x"}, "mouth_open": null})", spec));
    std::string error;
    Mapper custom;
    REQUIRE(Mapper::with_overrides(*p, spec, custom, error));
    REQUIRE(json::parse(R"({"smile": {"param": "Mouth:: Shape", "axis": "z"}})", spec));
    CHECK(!Mapper::with_overrides(*p, spec, custom, error));
    CHECK(error.find("axis") != std::string::npos);
    // Overrides set both numbers, each kept within its axis.
    Overrides o(*p);
    CHECK(o.set("Head:: Yaw-Pitch", {0.5f, 3.0f}, 0.0f));
    values = p->defaults();
    o.apply(0.1f, values);
    CHECK_NEAR(values[head].x, 0.5, 1e-6);
    CHECK_NEAR(values[head].y, 1.0, 1e-6);
}
