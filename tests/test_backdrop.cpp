// Pictures behind the character (stage/src/lite/backdrop.*): Standard's rules (the tests of its
// stage/src/background.rs, here too), and Lite's stage drawing a recorded script of pictures as Standard's stage
// drew it (fixtures/backdrop/, made by tools/record_standard/record_backdrop.py).
#include <cmath>
#include <memory>

#include "check.hpp"
#include "image.hpp"
#include "scene.hpp"
#include "lite/backdrop.hpp"
#include "lite/director/commands.hpp"
#include "lite/raster.hpp"
#include "lite/stage.hpp"

using namespace lite;

namespace {

bool near(float a, float b, float within = 1e-5f) { return std::fabs(a - b) <= within; }

Image plain(int w, int h, uint32_t colour) {
    Image out;
    out.width = w;
    out.height = h;
    out.pixels.assign(static_cast<size_t>(w) * h, colour);
    return out;
}

// The colour a backdrop gives the middle of a small screen that starts the given colour.
uint32_t middle(const Backdrop& b, uint32_t under) {
    std::vector<uint32_t> pixels(16 * 16, under);
    Surface s{pixels.data(), 16, 16, 16};
    b.draw(s, 0, 16, 16);
    return pixels[8 * 16 + 8];
}

int red(uint32_t c) { return static_cast<int>(c & 255u); }

}  // namespace

TEST(backdrop_a_picture_fills_the_screen_from_its_middle) {
    auto [u, v, w, h] = cover(1920, 1080, 720, 1280, 1.0f, {0, 0});
    CHECK(near(h, 1.0f) && near(v, 0.0f));
    CHECK(near(w, (720.0f / 1280.0f) / (1920.0f / 1080.0f)));
    CHECK(near(u + w / 2, 0.5f));
    auto [u2, v2, w2, h2] = cover(720, 1280, 1280, 720, 1.0f, {0, 0});
    CHECK(near(w2, 1.0f) && near(v2 + h2 / 2, 0.5f));
    (void)u2;
}

TEST(backdrop_moving_stays_inside_the_picture) {
    for (Vec2 shift : {Vec2{-1, -1}, Vec2{1, 1}, Vec2{5, -5}}) {
        auto [u, v, w, h] = cover(1000, 1000, 720, 1280, 1.04f, shift);
        CHECK(u >= -1e-6f && v >= -1e-6f && u + w <= 1.0f + 1e-6f && v + h <= 1.0f + 1e-6f);
    }
    CHECK(cover(1000, 1000, 720, 1280, 1.04f, {1, 0})[0] > cover(1000, 1000, 720, 1280, 1.04f, {0, 0})[0]);
}

TEST(backdrop_command_reads_as_standards) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    CHECK(parse_command_line(R"({"background": {"path": "/x/b.jpg", "dim": 0.3}})", at, out, error));
    CHECK(out.size() == 1 && out[0].kind == Command::Kind::Background && out[0].background &&
          out[0].background->path == "/x/b.jpg" && near(out[0].background->dim, 0.3f) && near(out[0].background->parallax, 1.0f));
    CHECK(parse_command_line(R"({"background": null})", at, out, error));
    CHECK(out.size() == 1 && out[0].kind == Command::Kind::Background && !out[0].background);
    // Refused with Standard's words.
    CHECK(!parse_command_line(R"({"background": {"path": ""}})", at, out, error) && error == "a background needs a \"path\"");
    CHECK(!parse_command_line(R"({"background": {"path": "/x", "dim": 2}})", at, out, error) &&
          error == "a background's dim is a number from 0 to 0.9");
    CHECK(!parse_command_line(R"({"background": {"path": "/x", "parallax": -1}})", at, out, error) &&
          error == "a background's parallax is a number from 0 to 1");
}

TEST(backdrop_large_pictures_are_made_smaller_for_the_screen) {
    Image out = fit_for_screen(plain(3000, 4000, rgba(10, 20, 30)), 720, 1280);
    CHECK(out.width < 3000 && out.height < 4000 && out.width >= 720 && out.height >= 1280);
    CHECK(out.pixels.size() == static_cast<size_t>(out.width) * out.height);
    CHECK(out.pixels[0] == rgba(10, 20, 30) && out.pixels.back() == rgba(10, 20, 30));
    Image small = fit_for_screen(plain(700, 1300, rgba(1, 2, 3)), 720, 1280);   // no larger than needed: kept
    CHECK(small.width == 700 && small.height == 1300);
}

TEST(backdrop_fades_in_darkens_and_fades_out) {
    Backdrop b;
    const uint32_t under = rgba(0, 0, 0);
    auto white = std::make_shared<const Image>(plain(16, 16, rgba(255, 255, 255)));
    CHECK(!b.shown());
    b.set(BackdropSpec{"white.png", 0.0f, 1.0f}, white);
    CHECK(b.shown() && red(middle(b, under)) == 0);          // fading in from nothing
    b.update(Backdrop::kFade / 2, 0, 0);
    CHECK(std::abs(red(middle(b, under)) - 128) <= 1);       // half way
    b.update(Backdrop::kFade, 0, 0);
    CHECK(red(middle(b, under)) == 255);
    b.set(BackdropSpec{"white.png", 0.5f, 1.0f}, nullptr);  // the same picture darkened: at once, not read again
    CHECK(std::abs(red(middle(b, under)) - 128) <= 1);
    b.set(std::nullopt, nullptr);                            // none: fading out to the plain colour
    CHECK(b.shown() && !b.spec());
    b.update(Backdrop::kFade + 0.01f, 0, 0);
    CHECK(!b.shown() && middle(b, under) == under);
}

TEST(backdrop_drawn_as_standards_stage_draws_it) {
    const std::string dir = check::fixture("backdrop/");
    std::string text, error;
    REQUIRE(host::read_text(dir + "frames.json", text));
    json::Value info;
    REQUIRE(json::parse(text, info));
    std::vector<uint8_t> bytes;
    REQUIRE(host::read_file(check::fixture("fixture.lpup"), bytes));
    auto puppet = Puppet::load(bytes, error);
    REQUIRE(puppet);
    REQUIRE(host::read_text(check::shared("stage/motions/library.json"), text));
    Library library;
    REQUIRE(Library::parse(text, library, error));
    Script script;
    REQUIRE(host::read_text(dir + "script.jsonl", text));
    REQUIRE(script.parse(text, error));

    const int w = static_cast<int>(info["size"][0].number()), h = static_cast<int>(info["size"][1].number());
    uint32_t colour;
    REQUIRE(host::parse_colour(info["background"].string(), colour));
    std::array<float, 4> view;
    for (int k = 0; k < 4; ++k) view[k] = static_cast<float>(info["view"][k].number());
    Stage stage(*puppet, library, Stage::Options{1, true});
    std::vector<bool> shown;
    stage.on_event = [&](const std::string& line) {
        json::Value e;
        if (json::parse(line, e) && e["event"].string() == "background") shown.push_back(e["shown"].boolean());
        if (json::parse(line, e) && e["event"].string() == "error") std::printf("  stage: %s\n", line.c_str());
    };
    stage.load_picture = [&](const std::string& path, Image& out, std::string& why) {
        host::Picture picture;
        if (!host::read_picture(dir + path, picture)) return why = "cannot read " + path, false;
        out = Image{picture.width, picture.height, std::move(picture.pixels)};
        return true;
    };
    stage.ready(w, h);
    Renderer renderer(*puppet);
    const Camera camera = Camera::fit(view, w, h);
    const float dt = static_cast<float>(info["fixed_dt"].number());
    const auto& captures = info["captures"].items();
    host::Picture frame;
    frame.width = w;
    frame.height = h;
    frame.pixels.resize(static_cast<size_t>(w) * h);
    double worst_mean = 0, worst_far = 0;
    size_t next = 0;
    // As Standard's stage runs with --fixed-dt (and lite-host play): the time advances, the script's due commands are
    // handled, the frame is worked out, and drawn when a capture time has come.
    for (float t = 0; next < captures.size() && t < 60.0f;) {
        t += dt;
        for (const Command& c : script.take_due(t)) stage.handle(c);
        stage.tick(dt);
        if (t < captures[next].number()) continue;
        renderer.prepare(stage.pose(), camera, w, h);
        Surface s{frame.pixels.data(), w, h, w};
        clear(s, colour);
        stage.backdrop().draw(s, 0, w, h);
        renderer.draw(s, 0);
        host::Picture theirs;
        REQUIRE(host::read_png(dir + info["frames"][next].string(), theirs));
        auto d = host::compare(frame, theirs, 32);
        worst_mean = std::max(worst_mean, d.mean);
        worst_far = std::max(worst_far, d.far_share);
        while (next < captures.size() && t >= captures[next].number()) ++next;
    }
    std::printf("  largest mean difference from Standard's frames: %.3f of 255; most pixels far off: %.3f%%\n", worst_mean,
                100.0 * worst_far);
    CHECK(next == captures.size());
    CHECK(worst_mean < 1.0 && worst_far < 0.005);
    // The same "background" events as Standard's stage, in the same order.
    CHECK(shown.size() == info["background_events"].size());
    for (size_t i = 0; i < shown.size() && i < info["background_events"].size(); ++i)
        CHECK(shown[i] == info["background_events"][i].boolean());
}
