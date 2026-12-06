// The puppet loader and the pose: the test character (shared/studio/fixtures/lite) must be where Standard's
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
    host::read_file(check::shared(std::string("studio/fixtures/lite/") + name), bytes);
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
    host::read_text(check::shared("studio/fixtures/lite/expected.json"), text);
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
        CHECK(p->parts[p->order.front()].name == "10_torso");
        CHECK(p->parts[p->order.back()].name == "80_hair_front");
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
        std::vector<float> values = p->defaults();
        for (const auto& [name, v] : item["set"].members()) values[p->param_index(name)] = static_cast<float>(v.number());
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

TEST(puppet_segments_follow_the_keys) {
    Param p{"x", -30, 30, 0, {0.0f, 0.5f, 1.0f}};
    auto s = segment(p, 15);
    CHECK(s.i == 1);
    CHECK_NEAR(s.t, 0.5, 1e-6);
    s = segment(p, -99);   // clamped to the range
    CHECK(s.i == 0 && s.t == 0.0f);
    s = segment(p, 99);
    CHECK(s.i == 1 && s.t == 1.0f);
    float values[] = {-60, 0, 60};
    CHECK_NEAR(blend(p, values, -15), -30.0, 1e-4);
    Param one{"y", 0, 1, 0, {0.0f}};
    float single[] = {7};
    CHECK(blend(one, single, 0.3f) == 7.0f);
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
    bytes[4] = 2;
    refuse(bytes, "format 2");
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
    CHECK(Puppet::load(with("\"order\":[", "\"order\":[0,"), error) == nullptr);        // a part drawn twice
    CHECK(Puppet::load(good, error) != nullptr);
}

TEST(matrix_inverse_undoes_a_transform) {
    Mat4 m = Mat4::translate({3, -4, 1}) * Mat4::rotate_x(0.3f) * Mat4::rotate_y(-0.2f) * Mat4::rotate_z(0.7f) * Mat4::scale(2, 0.5f);
    Mat4 i = m.inverse() * m;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) CHECK_NEAR(i.m[r][c], r == c ? 1.0 : 0.0, 1e-5);
}
