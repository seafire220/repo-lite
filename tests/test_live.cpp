// A person's movement copied live (stage/src/lite/director/live.*, Standard's stage/src/live.rs): Standard's own
// tests, ported: the named controls follow the person and the rest are left alone, updates are followed smoothly,
// the controls are given back when updates stop or the stage is told, values stay in range; the command read as
// Standard's stage reads it, in its words; and on the stage, no gestures of the character's own while it is live.
#include <cmath>

#include "check.hpp"
#include "image.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/live.hpp"
#include "lite/stage.hpp"

using namespace lite;

namespace {

int key(const char* name) { return key_index(name); }

Controls run(Live& live, float seconds, const Controls& pose) {
    Controls out = pose;
    for (float t = 0; t < seconds; t += 1.0f / 60.0f) {
        out = pose;
        live.apply(1.0f / 60.0f, out);
    }
    return out;
}

}  // namespace

TEST(live_the_named_controls_follow_the_person_and_the_rest_are_left_alone) {
    Live live;
    Controls rest;
    rest.head_roll = 0.2f;
    rest.smile = 0.1f;
    live.set({{key("head_yaw"), 0.6f}, {key("smile"), 0.8f}});
    Controls pose = rest;
    live.apply(1.0f / 60.0f, pose);
    CHECK(pose.head_yaw > 0.0f && pose.head_yaw < 0.2f);   // it fades in, not in one jump
    pose = run(live, 0.3f, rest);
    CHECK(std::abs(pose.head_yaw - 0.6f) < 0.01f);
    CHECK(std::abs(pose.smile - 0.8f) < 0.01f);
    // A control it does not name keeps the character's own movement (to a hair: a 32-bit build compares a literal at
    // 80 bits).
    CHECK(std::abs(pose.head_roll - 0.2f) < 1e-6f);
}

TEST(live_follows_updates_smoothly) {
    Live live;
    const Controls rest;
    live.set({{key("head_pitch"), 0.0f}});
    run(live, 0.4f, rest);
    live.set({{key("head_pitch"), 1.0f}});
    Controls pose = rest;
    live.apply(1.0f / 60.0f, pose);
    CHECK(pose.head_pitch > 0.1f && pose.head_pitch < 0.4f);   // between updates it moves, without a jump
    pose = run(live, 0.25f, rest);
    CHECK(pose.head_pitch > 0.95f);
}

TEST(live_gives_the_controls_back_when_updates_stop_or_it_is_told) {
    Controls rest;
    rest.head_yaw = -0.3f;
    Live live;
    live.set({{key("head_yaw"), 0.7f}});
    CHECK(std::abs(run(live, 0.45f, rest).head_yaw - 0.7f) < 0.02f);   // half a second without an update is patience
    CHECK(std::abs(run(live, 0.9f, rest).head_yaw + 0.3f) < 1e-6f);   // then the character has it back
    CHECK(!live.is_on());
    live.set({{key("head_yaw"), 0.7f}});
    run(live, 0.3f, rest);
    live.stop();
    Controls pose = rest;
    live.apply(1.0f / 60.0f, pose);
    CHECK(pose.head_yaw > 0.5f);   // it eases back, not in one jump
    CHECK(std::abs(run(live, 0.5f, rest).head_yaw + 0.3f) < 1e-6f);
}

TEST(live_values_stay_in_range) {
    Live live;
    live.set({{key("mouth_open"), -0.5f}, {key("head_roll"), 9.0f}});
    Controls pose = run(live, 0.4f, Controls{});
    CHECK(pose.mouth_open == 0.0f);
    CHECK(std::abs(pose.head_roll - 1.5f) < 0.01f);
    live.set({});
    pose = run(live, 0.5f, Controls{});
    const Controls none;
    bool all = true;
    for (int k = 0; k < kKeys; ++k) all = all && std::abs(control_slot(pose, k) - control_slot(const_cast<Controls&>(none), k)) < 1e-6f;
    CHECK(all);   // an empty update ends it
}

TEST(live_command_read_as_standards) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    // Standard's own cases (its control.rs).
    REQUIRE(parse_command_line(R"({"live": {"head_yaw": 0.25, "smile": 1}})", at, out, error));
    REQUIRE(out.size() == 1 && out[0].kind == Command::Kind::Live);
    CHECK(out[0].live == (std::vector<std::pair<int, float>>{{0, 0.25f}, {10, 1.0f}}));
    REQUIRE(parse_command_line(R"({"live": null})", at, out, error));
    CHECK(out.size() == 1 && out[0].kind == Command::Kind::Live && out[0].live.empty());
    CHECK(!parse_command_line(R"({"live": {"tail": 1}})", at, out, error) && error == "there is no control called tail");
    CHECK(!parse_command_line(R"({"live": {"smile": "big"}})", at, out, error) && error == "a \"live\" value must be a number");
    CHECK(!parse_command_line(R"({"live": [0.1]})", at, out, error) &&
          error == "\"live\" must be an object of controls and values, or null");
}

TEST(live_on_the_stage_the_character_copies_and_makes_no_gestures_of_its_own) {
    std::vector<uint8_t> bytes;
    std::string error, library_text;
    REQUIRE(host::read_file(check::fixture("fixture.lpup"), bytes));
    auto puppet = Puppet::load(bytes, error);
    REQUIRE(puppet);
    REQUIRE(host::read_text(check::shared("stage/motions/library.json"), library_text));
    Library library;
    REQUIRE(Library::parse(library_text, library, error));
    Stage stage(*puppet, library);
    int gestures_live = 0, gestures_after = 0;
    bool live = false;
    stage.on_event = [&](const std::string& line) {
        if (line.find("\"event\":\"gesture\"") != std::string::npos) (live ? gestures_live : gestures_after) += 1;
    };
    const auto send = [&](const char* line) {
        std::optional<float> at;
        std::vector<Command> out;
        std::string why;
        REQUIRE(parse_command_line(line, at, out, why));
        for (const auto& c : out) stage.handle(c);
    };
    send(R"({"random_gestures": true})");
    // A person moves it for a minute, ten updates a second: the head follows; no gesture of its own starts.
    live = true;
    for (int i = 0; i < 600; ++i) {
        if (i % 6 == 0) send(R"({"live": {"head_yaw": 0.8, "smile": 1.0}})");
        stage.tick(1.0f / 60.0f);
    }
    CHECK(std::abs(stage.controls().head_yaw - 0.8f) < 0.05f && stage.controls().smile > 0.9f);
    CHECK(gestures_live == 0);
    // Then the phone goes quiet: the character takes its controls back, and carries on by itself.
    live = false;
    for (int i = 0; i < 60 * 60; ++i) stage.tick(1.0f / 60.0f);
    CHECK(std::abs(stage.controls().head_yaw) < 0.5f);
    CHECK(gestures_after > 0);
}
