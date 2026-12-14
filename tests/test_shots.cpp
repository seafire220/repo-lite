// The camera's shots (Stage::view, as Standard's stage frames a 2D character): where the head is, the views for the
// head and shoulders and from the waist up, the camera easing between them, played against Standard's stage's own
// frames of a script of shots (fixtures/shots/, made by tools/record_standard/record_shots.py).
#include <cmath>

#include "check.hpp"
#include "image.hpp"
#include "scene.hpp"
#include "lite/director/commands.hpp"
#include "lite/raster.hpp"
#include "lite/stage.hpp"

using namespace lite;

namespace {

std::unique_ptr<Puppet> load_puppet(const std::string& path) {
    std::vector<uint8_t> bytes;
    std::string error;
    if (!host::read_file(path, bytes)) return nullptr;
    return Puppet::load(bytes, error);
}

Library library() {
    std::string text, error;
    Library lib;
    host::read_text(check::shared("stage/motions/library.json"), text);
    Library::parse(text, lib, error);
    return lib;
}

Command shot(const char* name) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    parse_command_line(std::string("{\"shot\": \"") + name + "\"}", at, out, error);
    return out.at(0);
}

}  // namespace

TEST(shots_frame_the_head_as_standard_does) {
    auto puppet = load_puppet(check::fixture("fixture.lpup"));
    REQUIRE(puppet && puppet->face);
    Stage stage(*puppet, library());
    // The head from the face (Standard's puppet_info.rs): half the face's width to each side, three quarters of its
    // height above (no higher than the figure), to just below the chin.
    const auto f = *puppet->face;
    const float w = f[2] - f[0], h = f[3] - f[1];
    const auto head = stage.head();
    REQUIRE(head);
    CHECK(std::fabs((*head)[0] - (f[0] - 0.5f * w)) < 1e-4f && std::fabs((*head)[2] - (f[2] + 0.5f * w)) < 1e-4f);
    CHECK(std::fabs((*head)[1] - std::max(f[1] - 0.75f * h, puppet->bounds[1])) < 1e-4f);
    CHECK(std::fabs((*head)[3] - (f[3] + 0.1f * h)) < 1e-4f);
    // This test character's face is most of it: the close shots, kept within the figure, show all of it, as on
    // Standard (the hand-rigged one, below, shows them closer).
    for (const char* name : {"bust", "upper", "full"}) {
        stage.handle(shot(name));
        for (int i = 0; i < 100; ++i) stage.tick(0.02f);
        CHECK(stage.view() == puppet->bounds);
    }
}

TEST(shots_without_a_face_use_the_top_of_the_figure_and_ease_there) {
    auto puppet = load_puppet(check::fixture("rig/fixture.lpup"));
    REQUIRE(puppet && !puppet->face);
    Stage stage(*puppet, library());
    const auto b = puppet->bounds;
    const float size = (b[3] - b[1]) * 0.2f, cx = (b[0] + b[2]) * 0.5f;
    const auto head = stage.head();
    REQUIRE(head);
    CHECK(std::fabs((*head)[0] - (cx - 0.55f * size)) < 1e-4f && std::fabs((*head)[1] - b[1]) < 1e-4f);
    CHECK(std::fabs((*head)[3] - (b[1] + size)) < 1e-4f);
    // The head and shoulders: 0.9 heads to each side, 1.15 heads below the chin; the camera comes a tenth of the
    // way in a fiftieth of a second (1 - e^(-0.02 / 0.2)), and settles exactly.
    const float hw = (*head)[2] - (*head)[0], hh = (*head)[3] - (*head)[1];
    const std::array<float, 4> bust{std::max(cx - 0.9f * hw, b[0]), b[1], std::min(cx + 0.9f * hw, b[2]),
                                    std::min((*head)[3] + 1.15f * hh, b[3])};
    CHECK(bust[2] - bust[0] < b[2] - b[0] && bust[3] - bust[1] < b[3] - b[1]);
    stage.handle(shot("bust"));
    stage.tick(0.02f);
    const float k = 1.0f - std::exp(-0.02f / 0.2f);
    CHECK(std::fabs(stage.view()[3] - (b[3] + (bust[3] - b[3]) * k)) < 1e-3f);
    for (int i = 0; i < 200; ++i) stage.tick(0.02f);
    for (int i = 0; i < 4; ++i) CHECK(std::fabs(stage.view()[i] - bust[i]) < 1e-3f);
    stage.handle(shot("upper"));
    for (int i = 0; i < 200; ++i) stage.tick(0.02f);
    CHECK(stage.view()[3] > bust[3] && stage.view()[2] - stage.view()[0] > bust[2] - bust[0]);
    stage.handle(shot("full"));
    for (int i = 0; i < 200; ++i) stage.tick(0.02f);
    CHECK(stage.view() == b);
}

TEST(shots_chosen_for_a_character_are_there_from_the_first_frame) {
    // The shot the owner chose, given before the first frame (as Standard's stage takes --shot): no easing in from
    // the whole figure each time the character is shown.
    auto puppet = load_puppet(check::fixture("rig/fixture.lpup"));
    REQUIRE(puppet);
    Stage eased(*puppet, library()), started(*puppet, library());
    eased.handle(shot("bust"));
    for (int i = 0; i < 300; ++i) eased.tick(0.02f);
    REQUIRE(started.set_shot("bust"));
    CHECK(started.view() == eased.view() && started.view() != puppet->bounds);
    started.tick(0.02f);
    CHECK(started.view() == eased.view());
    // The whole figure, as when nothing was chosen; a name that is not a shot changes nothing.
    REQUIRE(started.set_shot("full"));
    CHECK(started.view() == puppet->bounds);
    CHECK(!started.set_shot("wide") && started.view() == puppet->bounds);
}

TEST(shots_command_reads_as_standards) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    CHECK(parse_command_line(R"({"shot": "upper"})", at, out, error) && out.size() == 1 && out[0].kind == Command::Kind::Shot);
    CHECK(!parse_command_line(R"({"shot": "wide"})", at, out, error) && error == "\"shot\" is bust, upper or full");
    CHECK(!parse_command_line(R"({"shot": 1})", at, out, error));
}

TEST(shots_framed_as_standards_stage_frames_them) {
    const std::string dir = check::fixture("shots/");
    std::string text, error;
    REQUIRE(host::read_text(dir + "frames.json", text));
    json::Value info;
    REQUIRE(json::parse(text, info));
    auto puppet = load_puppet(check::fixture(info["character"].string().substr(std::string("fixtures").size()) + "/fixture.lpup"));
    REQUIRE(puppet);
    Script script;
    REQUIRE(host::read_text(dir + "script.jsonl", text));
    REQUIRE(script.parse(text, error));
    const int w = static_cast<int>(info["size"][0].number()), h = static_cast<int>(info["size"][1].number());
    uint32_t colour;
    REQUIRE(host::parse_colour(info["background"].string(), colour));
    std::array<float, 4> view;
    for (int k = 0; k < 4; ++k) view[k] = static_cast<float>(info["view"][k].number());
    Stage stage(*puppet, library(), Stage::Options{1, true});
    std::vector<std::string> shots;
    stage.on_event = [&](const std::string& line) {
        json::Value e;
        if (json::parse(line, e) && e["event"].string() == "shot") shots.push_back(e["shot"].string());
    };
    stage.ready(w, h);
    stage.set_view(view);   // as Standard's stage given --view: the whole figure, as the recording framed it
    Renderer renderer(*puppet);
    const float dt = static_cast<float>(info["fixed_dt"].number());
    const auto& captures = info["captures"].items();
    host::Picture frame;
    frame.width = w;
    frame.height = h;
    frame.pixels.resize(static_cast<size_t>(w) * h);
    double worst_mean = 0, worst_far = 0;
    size_t next = 0;
    for (float t = 0; next < captures.size() && t < 60.0f;) {
        t += dt;
        for (const Command& c : script.take_due(t)) stage.handle(c);
        stage.tick(dt);
        if (t < captures[next].number()) continue;
        renderer.prepare(stage.pose(), Camera::fit(stage.view(), w, h), w, h);
        Surface s{frame.pixels.data(), w, h, w};
        clear(s, colour);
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
    CHECK(shots.size() == info["shot_events"].size());
    for (size_t i = 0; i < shots.size() && i < info["shot_events"].size(); ++i) CHECK(shots[i] == info["shot_events"][i].string());
}
