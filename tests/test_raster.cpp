// The renderer: the test character drawn as Standard's stage draws it, strips that join exactly, edges drawn
// once, and every picture encoding giving the same result.
#include <cstring>

#include "check.hpp"
#include "image.hpp"
#include "lite/json.hpp"
#include "lite/raster.hpp"
#include "scene.hpp"

using namespace lite;

namespace {

std::unique_ptr<Puppet> load(const char* name) {
    std::vector<uint8_t> bytes;
    host::read_file(check::shared(std::string("studio/fixtures/lite/") + name), bytes);
    std::string error;
    auto p = Puppet::load(bytes, error);
    if (!p) std::fprintf(stderr, "  %s\n", error.c_str());
    return p;
}

json::Value read_json(const char* name) {
    std::string text;
    host::read_text(check::shared(std::string("studio/fixtures/lite/") + name), text);
    json::Value v;
    json::parse(text, v);
    return v;
}

// A one-part puppet: a grid of n x n squares over a 100-unit box, its picture one colour.
std::vector<uint8_t> grid_puppet(int n, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    std::vector<uint8_t> data;
    auto put = [&](const void* p, size_t size) {
        while (data.size() % 4) data.push_back(0);
        size_t at = data.size();
        data.insert(data.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + size);
        return at;
    };
    std::vector<float> xy, uv;
    for (int y = 0; y <= n; ++y)
        for (int x = 0; x <= n; ++x) {
            xy.push_back(100.0f * x / n);
            xy.push_back(100.0f * y / n);
            uv.push_back(static_cast<float>(x) / n);
            uv.push_back(static_cast<float>(y) / n);
        }
    std::vector<uint16_t> idx;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            uint16_t a0 = static_cast<uint16_t>(y * (n + 1) + x);
            uint16_t a1 = a0 + 1, a2 = a0 + n + 1, a3 = a0 + n + 2;
            idx.insert(idx.end(), {a0, a1, a2, a1, a3, a2});
        }
    uint8_t texel[16];
    for (int k = 0; k < 4; ++k) texel[4 * k] = r, texel[4 * k + 1] = g, texel[4 * k + 2] = b, texel[4 * k + 3] = a;
    size_t at_xy = put(xy.data(), xy.size() * 4), at_uv = put(uv.data(), uv.size() * 4);
    size_t at_idx = put(idx.data(), idx.size() * 2);
    while (data.size() % 16) data.push_back(0);
    size_t at_tex = put(texel, sizeof texel);
    while (data.size() % 16) data.push_back(0);
    char index[1024];
    std::snprintf(index, sizeof index,
                  "{\"format\":1,\"name\":\"grid\",\"bounds\":[0,0,100,100],\"physics\":{\"pixels_per_meter\":1000,"
                  "\"gravity\":9.8},\"params\":[],\"nodes\":[{\"name\":\"Root\",\"parent\":-1,\"trans\":[0,0,0],"
                  "\"rot\":[0,0,0],\"scale\":[1,1]}],\"parts\":[{\"name\":\"grid\",\"node\":0,\"texture\":0,"
                  "\"opacity\":1,\"points\":%d,\"at\":%zu,\"uvs\":%zu,\"triangles\":%d,\"indices\":%zu}],\"order\":[0],"
                  "\"pendulums\":[],\"textures\":[{\"width\":2,\"height\":2,\"encoding\":\"rgba8\",\"at\":%zu}]}",
                  (n + 1) * (n + 1), at_xy, at_uv, 2 * n * n, at_idx, at_tex);
    std::string text = index;
    while ((16 + text.size()) % 16) text += ' ';
    std::vector<uint8_t> file = {'L', 'P', 'U', 'P'};
    auto u32 = [&](uint32_t v) {
        for (int k = 0; k < 4; ++k) file.push_back((v >> (8 * k)) & 255);
    };
    u32(1);
    u32(static_cast<uint32_t>(text.size()));
    u32(static_cast<uint32_t>(data.size()));
    file.insert(file.end(), text.begin(), text.end());
    file.insert(file.end(), data.begin(), data.end());
    return file;
}

}  // namespace

TEST(raster_draws_the_test_character_as_standards_stage_does) {
    auto p = load("fixture.lpup");
    REQUIRE(p);
    auto info = read_json("frames.json"), want = read_json("expected.json");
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
        auto mine = host::render(*p, values, w, h, camera, background);
        host::Picture theirs;
        CHECK(host::read_png(check::shared("studio/fixtures/lite/" + info["frames"][i]["file"].string()), theirs));
        auto d = host::compare(mine, theirs);
        worst_mean = std::max(worst_mean, d.mean);
        worst_far = std::max(worst_far, d.far_share);
        if (d.mean > 1.0 || d.far_share > 0.01)
            std::fprintf(stderr, "  %s: mean %.3f, far %.2f%%\n", info["frames"][i]["pose"].string().c_str(), d.mean,
                         100 * d.far_share);
    }
    std::printf("  largest mean difference from Standard's frames: %.3f of 255; most pixels far off: %.2f%%\n",
                worst_mean, 100 * worst_far);
    CHECK(worst_mean <= 1.0);
    CHECK(worst_far <= 0.01);
}

TEST(raster_strips_join_exactly) {
    auto p = load("fixture-small.lpup");
    REQUIRE(p);
    auto values = p->defaults();
    values[p->param_index("ParamAngleZ")] = 13.0f;
    values[p->param_index("ParamEyeLOpen")] = 0.4f;
    Camera camera = Camera::fit(p->bounds, 200, 260);
    auto whole = host::render(*p, values, 200, 260, camera, rgba(10, 20, 30));
    for (int rows : {1, 7, 32, 100}) {
        auto strips = host::render(*p, values, 200, 260, camera, rgba(10, 20, 30), Filter::Bilinear, rows);
        CHECK(strips.pixels == whole.pixels);
    }
}

TEST(raster_draws_shared_edges_once) {
    // Half-transparent squares meeting at shared edges: any pixel drawn twice would come out darker.
    std::string error;
    for (int n : {1, 3, 7, 16}) {
        auto p = Puppet::load(grid_puppet(n, 100, 50, 0, 128), error);
        REQUIRE(p);
        Camera camera{1.37f, {50.3f, 49.1f}};
        uint32_t background = rgba(200, 200, 200);
        auto picture = host::render(*p, p->defaults(), 160, 160, camera, background, Filter::Nearest);
        uint32_t inside = picture.pixels[80 * 160 + 80];
        int other = 0;
        for (int y = 20; y < 140; ++y)
            for (int x = 20; x < 140; ++x) {
                uint32_t c = picture.pixels[y * 160 + x];
                if (c != inside && c != background) ++other;
            }
        CHECK(other == 0);
        CHECK(inside != background);
    }
}

TEST(raster_encodings_draw_alike) {
    auto exact = load("fixture.lpup"), small = load("fixture-small.lpup");
    REQUIRE(exact && small);
    auto values = exact->defaults();
    Camera camera = Camera::fit(exact->bounds, 240, 320);
    auto a = host::render(*exact, values, 240, 320, camera, rgba(32, 32, 40));
    auto b = host::render(*small, values, 240, 320, camera, rgba(32, 32, 40));
    auto d = host::compare(a, b);
    std::printf("  256 colours against 32 bits: mean %.3f of 255\n", d.mean);
    CHECK(d.mean < 1.5);   // 40 dB pictures: about one level in 255 on average
    auto nearest = host::render(*exact, values, 240, 320, camera, rgba(32, 32, 40), Filter::Nearest);
    CHECK(host::compare(a, nearest).mean < 3.0);
}

TEST(raster_skips_what_is_not_shown) {
    auto p = load("fixture-small.lpup");
    REQUIRE(p);
    Pose pose(*p);
    pose.update(p->defaults());
    Renderer r(*p);
    r.prepare(pose, Camera::fit(p->bounds, 100, 100), 100, 100);
    size_t with_open_eyes = r.triangles();
    CHECK(r.top() >= 0 && r.bottom() <= 100 && r.top() < r.bottom());
    auto values = p->defaults();
    values[p->param_index("ParamEyeLOpen")] = 0.0f;   // the open eye fades out; the closed one shows
    pose.update(values);
    r.prepare(pose, Camera::fit(p->bounds, 100, 100), 100, 100);
    CHECK(r.triangles() != with_open_eyes);
    // Far off the screen: nothing to draw, and strips are left alone.
    r.prepare(pose, Camera{1.0f, {1e6f, 1e6f}}, 100, 100);
    CHECK(r.triangles() == 0);
    std::vector<uint32_t> pixels(100 * 10, 7);
    Surface s{pixels.data(), 100, 10, 100};
    r.draw(s, 0);
    CHECK(pixels[0] == 7);
}
