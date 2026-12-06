// The puppet loader and the pose: the test character (fixtures/) must be where Standard's
// puppet puts it, pose for pose, and damaged files must be refused.
#include <cstring>

#include "check.hpp"
#include "image.hpp"
#include "lite/json.hpp"
#include "lite/puppet.hpp"

using namespace lite;

namespace {

std::vector<uint8_t> fixture_bytes(const char* name) {
    std::vector<uint8_t> bytes;
    host::read_file(check::fixture(name), bytes);
    return bytes;
}

std::unique_ptr<Puppet> fixture(const char* name = "fixture.lpup") {
    std::string error;
    auto puppet = Puppet::load(fixture_bytes(name), error);
    if (!puppet) std::fprintf(stderr, "  %s: %s\n", name, error.c_str());
    return puppet;
}

json::Value expected() {
    std::string text;
    host::read_text(check::fixture("expected.json"), text);
    json::Value v;
    json::parse(text, v);
    return v;
}

}  // namespace

TEST(puppet_loads_the_test_character) {
    for (const char* name : {"fixture.lpup", "fixture-small.lpup"}) {
        auto p = fixture(name);
        CHECK(p != nullptr);
        if (!p) continue;
        CHECK(p->parts.size() == 12);
        CHECK(p->pendulums.size() == 2);
        CHECK(p->param_index("ParamAngleX") >= 0);
        Pose pose(*p);
        pose.update(p->defaults());
        CHECK(!pose.order().front().composite && p->parts[pose.order().front().index].name == "10_torso");
        CHECK(!pose.order().back().composite && p->parts[pose.order().back().index].name == "80_hair_front");
    }
}

TEST(puppet_poses_match_the_standard_puppet) {
    auto p = fixture();
    REQUIRE(p);
    auto want = expected();
    CHECK(want["poses"].size() == 16);
    Pose pose(*p);
    double worst = 0, worst_opacity = 0;
    for (const auto& item : want["poses"].items()) {
        Values values = p->defaults();
        for (const auto& [name, v] : item["set"].members()) values[p->param_index(name)].x = static_cast<float>(v.number());
        pose.update(values);
        for (size_t i = 0; i < p->parts.size(); ++i) {
            const auto& part = item["parts"][p->parts[i].name];
            auto points = pose.points(static_cast<int>(i));
            CHECK(part["points"].size() == points.size() * 2);
            for (size_t k = 0; k < points.size(); ++k) {
                worst = std::max(worst, std::fabs(points[k].x - part["points"][2 * k].number()));
                worst = std::max(worst, std::fabs(points[k].y - part["points"][2 * k + 1].number()));
            }
            worst_opacity = std::max(worst_opacity, std::fabs(pose.opacity(static_cast<int>(i)) - part["opacity"].number()));
        }
    }
    std::printf("  largest difference from Standard's puppet: %.5f units, opacity %.6f\n", worst, worst_opacity);
    CHECK(worst < 0.01);
    CHECK(worst_opacity < 1e-5);
}

TEST(puppet_cells_follow_the_keys_as_inox2d_finds_them) {
    std::vector<float> keys{0.0f, 0.5f, 1.0f};
    Cell c = axis_cell(keys, -30, 30, 15);   // between keys 1 and 2
    CHECK(c.i0 == 1 && c.i1 == 2);
    CHECK_NEAR(c.t, 0.75, 1e-6);
    c = axis_cell(keys, -30, 30, 0);         // on key 1: that key and the next
    CHECK(c.i0 == 1 && c.i1 == 2 && c.t == 0.5f);
    c = axis_cell(keys, -30, 30, 99);        // past the end: the last pair, at its end
    CHECK(c.i0 == 1 && c.i1 == 2 && c.t == 1.0f);
    c = axis_cell(keys, -30, 30, -99);       // before the start
    CHECK(c.i0 == 0 && c.i1 == 1 && c.t == 0.0f);
    c = axis_cell(keys, -30, 30, NAN);       // not a number: the minimum, as on Standard
    CHECK(c.i0 == 0 && c.t == 0.0f);
    c = axis_cell({0.0f}, 0, 0, 0.3f);       // one key: always it
    CHECK(c.i0 == 0 && c.i1 == 0);
}

TEST(puppet_bound_values_blend_along_one_axis_or_two) {
    Param p;
    p.name = "x";
    p.min = -30, p.max = 30, p.keys = {0.0f, 0.5f, 1.0f};
    float values[] = {-60, 0, 60};
    CHECK_NEAR(bound(p, values, {-15, 0}, false), -30.0, 1e-4);
    CHECK_NEAR(bound(p, values, {-15, 0}, true), -60.0, 1e-6);   // nearest: halfway goes to the first key
    CHECK_NEAR(bound(p, values, {-14, 0}, true), 0.0, 1e-6);
    Param one;
    one.keys = {0.0f};
    float single[] = {7};
    CHECK(bound(one, single, {0.3f, 0}, false) == 7.0f);
    // Two axes: x keys by y keys, x first. f(x, y) = 10 x + y at the keys.
    Param two;
    two.min = 0, two.max = 1, two.keys = {0.0f, 1.0f};
    two.two_axes = true;
    two.y = {0, 2, 0, {0.0f, 0.5f, 1.0f}};
    float grid[] = {0, 1, 2, 10, 11, 12};   // (x0,y0) (x0,y1) (x0,y2) (x1,y0) (x1,y1) (x1,y2)
    CHECK_NEAR(bound(two, grid, {0.5f, 0.5f}, false), 5.5, 1e-5);
    CHECK_NEAR(bound(two, grid, {0.25f, 2.0f}, false), 4.5, 1e-5);
    CHECK_NEAR(bound(two, grid, {0.9f, 1.4f}, true), 11.0, 1e-6);
    Weights w = weights(two, {0.5f, 1.5f}, false);
    CHECK(w.count == 4);
    float total = 0;
    for (int k = 0; k < w.count; ++k) total += w.weight[k];
    CHECK_NEAR(total, 1.0, 1e-6);
}

TEST(puppet_refuses_damaged_files) {
    auto good = fixture_bytes("fixture-small.lpup");
    CHECK(!good.empty());
    std::string error;
    auto refuse = [&](std::vector<uint8_t> bytes, const char* words) {
        error.clear();
        CHECK(Puppet::load(bytes, error) == nullptr);
        if (error.find(words) == std::string::npos) {
            std::fprintf(stderr, "  expected \"%s\", got \"%s\"\n", words, error.c_str());
            CHECK(false);
        }
    };
    auto bytes = good;
    std::memcpy(bytes.data(), "NOPE", 4);
    refuse(bytes, "not a Lite puppet");
    refuse(std::vector<uint8_t>(good.begin(), good.end() - 16), "do not add up");
    bytes = good;
    bytes[4] = 3;
    refuse(bytes, "format 3");
    refuse(std::vector<uint8_t>(good.begin(), good.begin() + 8), "too short");
    bytes = good;
    bytes[16] = 'x';   // the index's first character
    refuse(bytes, "index is damaged");
}

TEST(puppet_refuses_an_index_pointing_outside_the_file) {
    // Rewrite the index of the small fixture with one number changed, keeping the layout valid.
    auto good = fixture_bytes("fixture-small.lpup");
    uint32_t index_bytes = good[8] | good[9] << 8 | good[10] << 16 | good[11] << 24;
    std::string index(reinterpret_cast<const char*>(good.data() + 16), index_bytes);
    auto with = [&](const std::string& from, const std::string& to) {
        std::string changed = index;
        size_t at = changed.find(from);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) return std::vector<uint8_t>();
        changed.replace(at, from.size(), to);
        changed.resize(index_bytes, ' ');   // same length: pad or cut the trailing spaces
        std::vector<uint8_t> out(good);
        std::memcpy(out.data() + 16, changed.data(), index_bytes);
        return out;
    };
    std::string error;
    CHECK(Puppet::load(with("\"triangles\":", "\"triangles\":9"), error) == nullptr);   // more triangles than stored
    CHECK(Puppet::load(with("\"node\":", "\"node\":9"), error) == nullptr);             // a joint that is not there
    CHECK(Puppet::load(with("\"draw\":[", "\"draw\":[{\"part\":0},"), error) == nullptr);   // a part drawn twice
    CHECK(Puppet::load(good, error) != nullptr);
}

TEST(matrix_inverse_undoes_a_transform) {
    Mat4 m = Mat4::translate({3, -4, 1}) * Mat4::rotate_x(0.3f) * Mat4::rotate_y(-0.2f) * Mat4::rotate_z(0.7f) * Mat4::scale(2, 0.5f);
    Mat4 i = m.inverse() * m;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) CHECK_NEAR(i.m[r][c], r == c ? 1.0 : 0.0, 1e-5);
}
