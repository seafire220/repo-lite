// The animation director against Standard's own: the main project's recording of its stage playing the test
// character through a scripted conversation (fixtures/director.json, made by
// tools/record_standard/record_director.py from its stage), replayed here frame by frame: every setting, and every gesture started.
#include <algorithm>
#include <cstdlib>

#include "check.hpp"
#include "image.hpp"
#include "lite/director/commands.hpp"
#include "lite/director/motion.hpp"
#include "lite/json.hpp"
#include "lite/stage.hpp"

using namespace lite;

namespace {

std::string fixture_dir() {
    const char* override_dir = std::getenv("LITE_FIXTURE_DIR");   // to try the main project's own copy
    return override_dir ? override_dir : check::fixture("");
}

// Two JSON values alike, objects compared by their members whatever their order, numbers to a tolerance.
bool alike(const json::Value& a, const json::Value& b) {
    if (a.kind() != b.kind()) return false;
    switch (a.kind()) {
        case json::Value::Kind::Number: return std::fabs(a.number() - b.number()) <= 1e-4 * std::max(1.0, std::fabs(b.number()));
        case json::Value::Kind::String: return a.string() == b.string();
        case json::Value::Kind::Bool: return a.boolean() == b.boolean();
        case json::Value::Kind::Null: return true;
        case json::Value::Kind::Array:
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (!alike(a[i], b[i])) return false;
            return true;
        case json::Value::Kind::Object:
            if (a.size() != b.size()) return false;
            for (const auto& [k, v] : a.members())
                if (!b.find(k) || !alike(v, b[k])) return false;
            return true;
    }
    return false;
}

}  // namespace

TEST(director_replays_standards_recording) {
    std::string dir = fixture_dir();
    std::vector<uint8_t> bytes;
    std::string error, library_text, script_text, recording_text;
    REQUIRE(host::read_file(dir + "/fixture.lpup", bytes));
    auto puppet = Puppet::load(bytes, error);
    REQUIRE(puppet);
    REQUIRE(host::read_text(check::shared("stage/motions/library.json"), library_text));
    Library library;
    REQUIRE(Library::parse(library_text, library, error));
    REQUIRE(host::read_text(dir + "/director-script.jsonl", script_text));
    REQUIRE(host::read_text(dir + "/director.json", recording_text));
    json::Value recording;
    REQUIRE(json::parse(recording_text, recording));
    Script script;
    if (!script.parse(script_text, error)) std::fprintf(stderr, "  %s\n", error.c_str());
    REQUIRE(error.empty());

    Stage stage(*puppet, library, Stage::Options{1, false});
    size_t frame = 0;
    std::vector<std::pair<size_t, json::Value>> events;
    stage.on_event = [&](const std::string& line) {
        json::Value v;
        json::parse(line, v);
        // The once-a-second heartbeat is the stage's report for the settings page (Standard's frame loop sends it),
        // not the director's doing: Standard's recording of its director leaves it out too.
        if (v["event"].is_string() && v["event"].string() == "heartbeat") return;
        events.emplace_back(frame, v);
    };
    // The recording's settings are in its puppet's order; Lite's puppet has the same settings.
    const auto& names = recording["params"];
    std::vector<int> index;
    for (const auto& n : names.items()) index.push_back(puppet->param_index(n.string()));
    REQUIRE(std::none_of(index.begin(), index.end(), [](int i) { return i < 0; }));

    float dt = static_cast<float>(recording["dt"].number()), t = 0.0f;
    const auto& frames = recording["values"];
    double worst = 0;
    size_t first_off = frames.size();
    for (frame = 0; frame < frames.size(); ++frame) {
        t += dt;
        for (const Command& c : script.take_due(t)) stage.handle(c);
        stage.tick(dt);
        for (size_t k = 0; k < index.size(); ++k) {
            double diff = std::fabs(stage.animated()[index[k]].x - frames[frame][k].number());
            worst = std::max(worst, diff);
            if (diff > 1e-3 && first_off == frames.size()) {
                first_off = frame;
                std::fprintf(stderr, "  frame %zu, %s: %.6f here, %.6f in Standard\n", frame, names[k].string().c_str(),
                             stage.animated()[index[k]].x, frames[frame][k].number());
            }
        }
    }
    std::printf("  %zu frames; largest difference from Standard's director: %.6f\n", frames.size(), worst);
    CHECK(first_off == frames.size());

    // The same events, frame for frame.
    const auto& want = recording["events"];
    size_t same = 0;
    for (; same < std::min(events.size(), want.size()); ++same) {
        bool ok = static_cast<size_t>(want[same][0].number()) == events[same].first && alike(events[same].second, want[same][1]);
        if (!ok) {
            std::fprintf(stderr, "  event %zu differs: frame %zu here, %d in Standard\n", same, events[same].first,
                         static_cast<int>(want[same][0].number()));
            break;
        }
    }
    std::printf("  %zu events here, %zu in Standard, the first %zu alike\n", events.size(), want.size(), same);
    CHECK(events.size() == want.size() && same == want.size());
}

TEST(director_library_reads_and_refuses_bad_entries) {
    std::string text, error;
    REQUIRE(host::read_text(check::shared("stage/motions/library.json"), text));
    Library lib;
    REQUIRE(Library::parse(text, lib, error));
    CHECK(lib.moods.size() >= 5);
    CHECK(std::any_of(lib.clips.begin(), lib.clips.end(), [](const Clip& c) { return c.name == "wave" && c.big; }));
    json::Value bad;
    json::parse(R"({"needs": ["head_pitch"], "tracks": {"head_pitch": [[0, 0.2], [1, 0]]}})", bad);
    Clip clip;
    CHECK(!parse_clip("x", bad, Kind::Gesture, clip, error));
    CHECK(error.find("start and end at 0") != std::string::npos);
    json::parse(R"({"needs": ["elbow"], "tracks": {}})", bad);
    CHECK(!parse_clip("x", bad, Kind::Gesture, clip, error));
}

TEST(director_ready_says_what_the_character_can_do) {
    std::vector<uint8_t> bytes;
    std::string error, text;
    REQUIRE(host::read_file(check::fixture("fixture.lpup"), bytes));
    auto puppet = Puppet::load(bytes, error);
    REQUIRE(puppet);
    REQUIRE(host::read_text(check::shared("stage/motions/library.json"), text));
    Library library;
    REQUIRE(Library::parse(text, library, error));
    json::Value lib;
    REQUIRE(json::parse(text, lib));
    Stage stage(*puppet, library);
    std::vector<std::string> events;
    stage.on_event = [&](const std::string& line) { events.push_back(line); };
    stage.ready(1024, 600);
    REQUIRE(events.size() == 1);
    json::Value e;
    REQUIRE(json::parse(events[0], e));
    // Standard's fields (its stage/src/main.rs, when its window opens); tools/clip_sheets.py checks the lists
    // against Standard's own on the eleven test characters.
    CHECK(e["event"].string() == "ready" && e["format"].string() == "lpup" && e["renderer"].string() == "lite");
    CHECK(e["width"].number() == 1024 && e["height"].number() == 600);
    CHECK(e["parts"].number() == static_cast<double>(puppet->parts.size()));
    CHECK(e["params"].number() == static_cast<double>(puppet->params.size()));
    CHECK(e["param_names"].size() == puppet->params.size() && e["param_info"].size() == puppet->params.size());
    CHECK(e["param_info"][0]["min"].size() == 2 && e["param_info"][0]["default"].size() == 2);
    CHECK(e["controls"].size() > 0);
    bool mouth = false;
    for (const auto& c : e["controls"].items()) {
        CHECK(puppet->param_index(c["param"].string()) >= 0);
        CHECK(c["axis"].string() == "x" || c["axis"].string() == "y");
        mouth = mouth || (c["control"].string() == "mouth_open" && c["param"].string() == "ParamMouthOpenY");
    }
    CHECK(mouth);
    CHECK(e["emotions"].size() == lib["moods"].size());
    // Gestures it can make: from the library, never one made only for 3D avatars, each with the moment it lands.
    CHECK(e["gestures"].size() > 10 && e["actions"].size() > 0);
    for (const auto& g : e["gestures"].items()) {
        const json::Value* clip = lib["gestures"].find(g.string());
        CHECK(clip != nullptr);
        CHECK(!(clip && clip->is_object() && clip->find("clip_only")));
        CHECK(e["strokes"].find(g.string()) != nullptr);
    }
    CHECK(e["strokes"].size() == e["gestures"].size());
}

TEST(director_commands_read_as_standards) {
    std::optional<float> at;
    std::vector<Command> out;
    std::string error;
    CHECK(parse_command_line(R"({"at": 1.5, "state": "speaking", "emotion": "happy", "intensity": 0.5})", at, out, error));
    CHECK(at && *at == 1.5f);
    CHECK(out.size() == 2 && out[0].kind == Command::Kind::Emotion && out[1].kind == Command::Kind::State);   // by name
    CHECK(out[0].a == 0.5f);
    CHECK(parse_command_line(R"({"set": {"B": null, "A": 2}, "ease": 0})", at, out, error));
    CHECK(out.size() == 2 && out[0].name == "A" && out[0].kind == Command::Kind::Set && out[1].kind == Command::Kind::Unset);
    for (const char* bad : {R"({"state": "dancing"})", R"({"intensity": 2, "gesture": "nod"})", R"({"syllable": -1})",
                            R"({"clock": 24})", R"({"overlay": {}})", R"([1])", R"({"perform": {"syllables": "xyz"}})"})
        CHECK(!parse_command_line(bad, at, out, error));
}
