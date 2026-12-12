// Lite's stage on a computer: draws a puppet the way the board will, for checks and for looking at.
//
//   lite-host render PUPPET.lpup OUT.png [--size WxH] [--view X0,Y0,X1,Y1] [--background RRGGBB]
//                    [--set NAME=X[,Y]]... [--nearest] [--strip ROWS]
//   lite-host frames FIXTURE_DIR OUT_DIR      the test character's poses, as Standard's stage drew them
//                                             (fixtures/), each beside Standard's picture
//   lite-host bench PUPPET.lpup [--size WxH] [--frames N] [--strip ROWS] [--nearest]
//                                             time per frame on this computer, the head turning and blinking
//   lite-host play PUPPET.lpup LIBRARY.json SCRIPT.jsonl OUT_DIR [--size WxH] [--frames N] [--every K]
//                  [--view X0,Y0,X1,Y1] [--background RRGGBB] [--still] [--fixed-dt S] [--capture-at T1,T2,...]
//                  [--exit-after S] [--background-picture FILE]
//                                             the character living through a script of the core's commands,
//                                             with the animation director: every K-th frame as a picture, or
//                                             (--capture-at) the frames at those times, as Standard's stage
//                                             saves them (frame_000.png...), for comparing the two
//   lite-host listen MODEL.mmrt RECORDING.wav...
//                                             the words the board's own listening hears in each recording (16-bit
//                                             mono WAV at 16 kHz), and how long it took on this computer
//   lite-host converse PUPPET.lpup LIBRARY.json SCRIPT.json OUT_DIR [--model MODEL.mmrt] [--voice DIR]
//                      [--size WxH] [--background RRGGBB] [--shot full|upper|bust] [--sentences]
//                                             the character in a conversation through Lite's own conversation
//                                             loop, with stand-ins for the person and the AI services, in real
//                                             time, into a video with its sound (converse.cpp)
//   lite-host serve [--data DIR] [--port N] [--home] [--page DIR] [--stand-in]
//                                             the device's settings page and core on this computer, with the real
//                                             AI services (or a stand-in for them), to try them without a board
//                                             (serve.cpp)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "image.hpp"
#include "lite/core/audio.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/voice.hpp"
#include "lite/core/wakeword.hpp"
#include "lite/json.hpp"
#include "lite/physics.hpp"
#include "lite/puppet.hpp"
#include "lite/raster.hpp"
#include "lite/stage.hpp"
#include "scene.hpp"

using namespace lite;

namespace {

int usage() {
    std::fputs(
        "usage:\n"
        "  lite-host render PUPPET.lpup OUT.png [--size WxH] [--view X0,Y0,X1,Y1] [--background RRGGBB]\n"
        "                   [--set NAME=X[,Y]]... [--nearest] [--strip ROWS]\n"
        "  lite-host frames FIXTURE_DIR OUT_DIR\n"
        "  lite-host bench PUPPET.lpup [--size WxH] [--frames N] [--strip ROWS] [--nearest]\n"
        "  lite-host play PUPPET.lpup LIBRARY.json SCRIPT.jsonl OUT_DIR [--size WxH] [--frames N] [--every K]\n"
        "                 [--view X0,Y0,X1,Y1] [--background RRGGBB] [--still] [--fixed-dt S] [--capture-at T1,T2,...]\n"
        "                 [--exit-after S] [--background-picture FILE]\n"
        "  lite-host listen MODEL.mmrt RECORDING.wav...\n"
        "  lite-host wake MODEL.mmrt WORDS RECORDING.wav|.raw...   (WORDS: \"hey mika|hi mika\"; JSON lines)\n"
        "  lite-host converse PUPPET.lpup LIBRARY.json SCRIPT.json OUT_DIR [--model MODEL.mmrt] [--voice DIR]\n"
        "                     [--size WxH] [--background RRGGBB] [--shot full|upper|bust] [--sentences]\n"
        "  lite-host serve [--data DIR] [--port N] [--home] [--page DIR] [--stand-in]\n",
        stderr);
    return 2;
}

std::unique_ptr<Puppet> load(const std::string& path) {
    std::vector<uint8_t> bytes;
    if (!host::read_file(path, bytes)) {
        std::fprintf(stderr, "cannot read %s\n", path.c_str());
        return nullptr;
    }
    std::string error;
    auto puppet = Puppet::load(bytes, error);
    if (!puppet) std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
    return puppet;
}

struct Options {
    int width = 600, height = 800, frames = 300, strip = 0, every = 1;
    bool have_view = false, nearest = false, still = false;
    float fixed_dt = 1.0f / 30.0f, exit_after = -1.0f;
    std::vector<float> capture_at;
    std::array<float, 4> view{};
    uint32_t background = rgba(32, 32, 40);
    std::string background_picture;
    std::vector<std::pair<std::string, std::string>> set;
};

bool parse_options(int argc, char** argv, int first, Options& o) {
    for (int i = first; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (a == "--size") {
            const char* v = value();
            if (!v || std::sscanf(v, "%dx%d", &o.width, &o.height) != 2 || o.width <= 0 || o.height <= 0) return false;
        } else if (a == "--view") {
            const char* v = value();
            if (!v || std::sscanf(v, "%f,%f,%f,%f", &o.view[0], &o.view[1], &o.view[2], &o.view[3]) != 4) return false;
            o.have_view = true;
        } else if (a == "--background") {
            const char* v = value();
            if (!v || !host::parse_colour(v, o.background)) return false;
        } else if (a == "--background-picture") {
            const char* v = value();
            if (!v || !*v) return false;
            o.background_picture = v;
        } else if (a == "--set") {
            const char* v = value();
            const char* eq = v ? std::strchr(v, '=') : nullptr;
            if (!eq) return false;
            o.set.emplace_back(std::string(v, eq), std::string(eq + 1));
        } else if (a == "--nearest") {
            o.nearest = true;
        } else if (a == "--strip") {
            const char* v = value();
            if (!v || (o.strip = std::atoi(v)) <= 0) return false;
        } else if (a == "--every") {
            const char* v = value();
            if (!v || (o.every = std::atoi(v)) <= 0) return false;
        } else if (a == "--frames") {
            const char* v = value();
            if (!v || (o.frames = std::atoi(v)) <= 0) return false;
        } else if (a == "--still") {
            o.still = true;
        } else if (a == "--fixed-dt") {
            const char* v = value();
            if (!v || !(std::sscanf(v, "%f", &o.fixed_dt) == 1 && o.fixed_dt > 0.0f && o.fixed_dt <= 1.0f)) return false;
        } else if (a == "--exit-after") {
            const char* v = value();
            if (!v || !(std::sscanf(v, "%f", &o.exit_after) == 1 && o.exit_after > 0.0f)) return false;
        } else if (a == "--capture-at") {
            const char* v = value();
            if (!v) return false;
            for (const char* p = v; *p;) {
                char* end = nullptr;
                float at = std::strtof(p, &end);
                if (end == p) return false;
                o.capture_at.push_back(at);
                p = *end == ',' ? end + 1 : end;
                if (*end && *end != ',') return false;
            }
            std::sort(o.capture_at.begin(), o.capture_at.end());
        } else {
            return false;
        }
    }
    return true;
}

int render(int argc, char** argv) {
    Options o;
    if (argc < 4 || !parse_options(argc, argv, 4, o)) return usage();
    auto puppet = load(argv[2]);
    if (!puppet) return 1;
    Values values = puppet->defaults();
    for (const auto& [name, v] : o.set) {
        int i = puppet->param_index(name);
        if (i < 0) {
            std::fprintf(stderr, "the puppet has no setting %s\n", name.c_str());
            return 1;
        }
        char* end = nullptr;
        values[i].x = std::strtof(v.c_str(), &end);
        if (end && *end == ',') values[i].y = std::strtof(end + 1, nullptr);
    }
    Camera camera = Camera::fit(o.have_view ? o.view : puppet->bounds, o.width, o.height);
    auto picture = host::render(*puppet, values, o.width, o.height, camera, o.background,
                                o.nearest ? Filter::Nearest : Filter::Bilinear, o.strip);
    if (!host::write_png(argv[3], picture)) {
        std::fprintf(stderr, "cannot write %s\n", argv[3]);
        return 1;
    }
    return 0;
}

int frames(int argc, char** argv) {
    if (argc != 4) return usage();
    std::string dir = argv[2], out = argv[3];
    std::string text_frames, text_expected;
    json::Value info, expected;
    if (!host::read_text(dir + "/frames.json", text_frames) || !json::parse(text_frames, info) ||
        !host::read_text(dir + "/expected.json", text_expected) || !json::parse(text_expected, expected)) {
        std::fprintf(stderr, "cannot read %s/frames.json and expected.json\n", dir.c_str());
        return 1;
    }
    auto puppet = load(dir + "/fixture.lpup");
    if (!puppet) return 1;
    std::filesystem::create_directories(out);
    int w = static_cast<int>(info["size"][0].number()), h = static_cast<int>(info["size"][1].number());
    std::array<float, 4> view;
    for (int k = 0; k < 4; ++k) view[k] = static_cast<float>(info["view"][k].number());
    uint32_t background;
    host::parse_colour(info["background"].string(), background);
    std::vector<std::string> skip;
    for (const auto& s : info["by_physics"].items()) skip.push_back(s.string());
    Camera camera = Camera::fit(view, w, h, static_cast<float>(info["margin"].number(0.94)));
    std::printf("%-14s %8s %8s %6s\n", "pose", "mean", "far %", "max");
    for (size_t i = 0; i < info["frames"].size(); ++i) {
        const auto& frame = info["frames"][i];
        auto values = host::settings(*puppet, expected["poses"][i]["set"], skip);
        auto mine = host::render(*puppet, values, w, h, camera, background);
        host::Picture theirs;
        host::read_png(dir + "/" + frame["file"].string(), theirs);
        auto d = host::compare(mine, theirs);
        std::printf("%-14s %8.3f %8.3f %6d\n", frame["pose"].string().c_str(), d.mean, 100.0 * d.far_share, d.max);
        host::Picture both;
        both.width = 2 * w;
        both.height = h;
        both.pixels.resize(static_cast<size_t>(2 * w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                both.pixels[static_cast<size_t>(y) * 2 * w + x] = mine.pixels[static_cast<size_t>(y) * w + x];
                if (!theirs.pixels.empty())
                    both.pixels[static_cast<size_t>(y) * 2 * w + w + x] = theirs.pixels[static_cast<size_t>(y) * w + x];
            }
        char name[32];
        std::snprintf(name, sizeof name, "/%02zu.png", i);
        host::write_png(out + name, both);
    }
    return 0;
}

int bench(int argc, char** argv) {
    Options o;
    o.width = 1024;
    o.height = 600;
    if (argc < 3 || !parse_options(argc, argv, 3, o)) return usage();
    auto puppet = load(argv[2]);
    if (!puppet) return 1;
    Pose pose(*puppet);
    Physics physics(*puppet);
    Renderer renderer(*puppet);
    Camera camera = Camera::fit(puppet->bounds, o.width, o.height);
    int rows = o.strip > 0 ? o.strip : o.height;
    std::vector<uint32_t> strip(static_cast<size_t>(o.width) * rows);
    int angle = puppet->param_index("ParamAngleX"), eye = puppet->param_index("ParamEyeLOpen");
    if (angle < 0) angle = puppet->param_index("Head:: Yaw-Pitch");
    Values values = puppet->defaults();
    using clock = std::chrono::steady_clock;
    double place = 0, draw = 0;
    size_t triangles = 0;
    for (int f = 0; f < o.frames; ++f) {
        float t = f / 30.0f;
        if (angle >= 0) {
            const Param& p = puppet->params[angle];
            values[angle].x = p.def + 0.5f * (p.max - p.min) * std::sin(t);
        }
        if (eye >= 0) values[eye].x = std::fmod(t, 3.0f) < 0.15f ? 0.0f : 1.0f;
        auto a = clock::now();
        pose.update_nodes(values);
        physics.step(pose, values, 1.0f / 30.0f);
        pose.update(values);
        renderer.prepare(pose, camera, o.width, o.height);
        auto b = clock::now();
        for (int y0 = 0; y0 < o.height; y0 += rows) {
            Surface s{strip.data(), o.width, std::min(rows, o.height - y0), o.width};
            clear(s, o.background);
            renderer.draw(s, y0, o.nearest ? Filter::Nearest : Filter::Bilinear);
        }
        auto c = clock::now();
        place += std::chrono::duration<double, std::milli>(b - a).count();
        draw += std::chrono::duration<double, std::milli>(c - b).count();
        triangles += renderer.triangles();
    }
    std::printf("%d frames at %dx%d: placing %.3f ms, drawing %.3f ms a frame; %zu triangles a frame\n", o.frames, o.width,
                o.height, place / o.frames, draw / o.frames, triangles / o.frames);
    return 0;
}

int play(int argc, char** argv) {
    Options o;
    if (argc < 6 || !parse_options(argc, argv, 6, o)) return usage();
    auto puppet = load(argv[2]);
    if (!puppet) return 1;
    std::string library_text, script_text, error;
    Library library;
    Script script;
    if (!host::read_text(argv[3], library_text) || !Library::parse(library_text, library, error)) {
        std::fprintf(stderr, "%s: %s\n", argv[3], error.empty() ? "cannot read it" : error.c_str());
        return 1;
    }
    if (!host::read_text(argv[4], script_text) || !script.parse(script_text, error)) {
        std::fprintf(stderr, "%s: %s\n", argv[4], error.empty() ? "cannot read it" : error.c_str());
        return 1;
    }
    std::string out = argv[5];
    std::filesystem::create_directories(out);
    Stage::Options stage_options;
    stage_options.still = o.still;
    Stage stage(*puppet, std::move(library), stage_options);
    stage.on_event = [](const std::string& line) { std::printf("%s\n", line.c_str()); };
    stage.load_picture = [](const std::string& path, Image& out, std::string& why) {
        host::Picture picture;
        if (!host::read_picture(path, picture)) return why = "cannot read the background " + path, false;
        out.width = picture.width;
        out.height = picture.height;
        out.pixels = std::move(picture.pixels);
        return true;
    };
    stage.ready(o.width, o.height);
    if (!o.background_picture.empty()) {
        // As Standard's --background-picture: shown from the start, fading in.
        Command c;
        c.kind = Command::Kind::Background;
        c.background = BackdropSpec{o.background_picture, 0.0f, 1.0f};
        stage.handle(c);
    }
    Renderer renderer(*puppet);
    if (o.have_view) stage.set_view(o.view);
    host::Picture picture;
    picture.width = o.width;
    picture.height = o.height;
    picture.pixels.resize(static_cast<size_t>(o.width) * o.height);
    // As Standard's stage runs with --fixed-dt: the time advances, the script's due commands are handled, the frame
    // is worked out and drawn, and saved if a capture time has come.
    const float dt = o.fixed_dt;
    const bool capturing = !o.capture_at.empty();
    size_t next_capture = 0;
    float t = 0.0f;
    for (int f = 0; capturing || f < o.frames; ++f) {
        if (stage.quit() || (o.exit_after > 0.0f && t >= o.exit_after)) break;
        if (capturing && next_capture >= o.capture_at.size() && o.exit_after <= 0.0f) break;
        t += dt;
        for (const Command& c : script.take_due(t)) stage.handle(c);
        stage.tick(dt);
        bool due = capturing ? next_capture < o.capture_at.size() && t >= o.capture_at[next_capture] : f % o.every == 0;
        if (!due) continue;
        // Framed by the stage's view: the whole figure, or the shot the core asked for, easing there.
        Surface s{picture.pixels.data(), o.width, o.height, o.width};
        if (stage.dark()) {   // the screen dark at night: only what shows over the dark
            clear(s, rgba(0, 0, 0));
        } else {
            renderer.prepare(stage.pose(), Camera::fit(stage.view(), o.width, o.height), o.width, o.height);
            clear(s, o.background);
            stage.backdrop().draw(s, 0, o.width, o.height);
            renderer.draw(s, 0);
        }
        stage.overlays().draw(s, 0, o.width, o.height);
        char name[32];
        if (capturing) {
            while (next_capture < o.capture_at.size() && t >= o.capture_at[next_capture]) {
                std::snprintf(name, sizeof name, "/frame_%03zu.png", next_capture++);
                host::write_png(out + name, picture);
            }
        } else {
            std::snprintf(name, sizeof name, "/%05d.png", f);
            host::write_png(out + name, picture);
        }
    }
    return 0;
}

int listen(int argc, char** argv) {
    if (argc < 4) return usage();
    std::vector<uint8_t> model;
    if (!host::read_file(argv[2], model)) {
        std::fprintf(stderr, "cannot read %s\n", argv[2]);
        return 1;
    }
    core::OnBoardListener listener;
    std::string why;
    if (!listener.open(model.data(), model.size(), why)) {
        std::fprintf(stderr, "%s: %s\n", argv[2], why.c_str());
        return 1;
    }
    for (int i = 3; i < argc; ++i) {
        std::string wav, pcm;
        if (!host::read_text(argv[i], wav) || !core::wav_samples(wav, core::OnBoardListener::rate, pcm, why)) {
            std::fprintf(stderr, "%s: %s\n", argv[i], why.empty() ? "cannot read it" : why.c_str());
            return 1;
        }
        std::vector<int16_t> samples(pcm.size() / 2);
        std::memcpy(samples.data(), pcm.data(), samples.size() * 2);
        std::string words;
        core::OnBoardListener::Timing t;
        if (!listener.transcribe(samples, words, why, &t)) {
            std::fprintf(stderr, "%s: %s\n", argv[i], why.c_str());
            return 1;
        }
        std::printf("%s (%.1f s of speech; %.0f ms: features %.0f, model %.0f, words %.0f)\n  %s\n", argv[i],
                    samples.size() / 16000.0, t.features_ms + t.model_ms + t.decode_ms, t.features_ms, t.model_ms,
                    t.decode_ms, words.c_str());
    }
    return 0;
}

// The wake word on recordings, as the device listens for it (tools/wake_check.py measures it with this): the sound
// cut into utterances as the listener cuts it (listening.cpp: speech-like sound, ended by 0.6 s of quiet or at 8 s),
// each listened to by the wake word; for each recording, a JSON line with what each utterance scored.
int wake(int argc, char** argv) {
    if (argc < 5) return usage();
    std::vector<uint8_t> model;
    if (!host::read_file(argv[2], model)) {
        std::fprintf(stderr, "cannot read %s\n", argv[2]);
        return 1;
    }
    core::OnBoardListener listener;
    std::string why;
    if (!listener.open(model.data(), model.size(), why)) {
        std::fprintf(stderr, "%s: %s\n", argv[2], why.c_str());
        return 1;
    }
    std::vector<std::string> words;
    std::string all = argv[3];
    for (size_t at = 0; at <= all.size();) {
        size_t bar = all.find('|', at);
        if (bar == std::string::npos) bar = all.size();
        words.push_back(all.substr(at, bar - at));
        at = bar + 1;
    }
    core::wakeword::Spotter spotter(&listener, words);
    if (!spotter.ready()) {
        std::fprintf(stderr, "%s\n", spotter.error().c_str());
        return 1;
    }
    // First, the score each sensitivity wakes from.
    json::Value levels = json::Value::make_object();
    for (const char* level : {"low", "normal", "high"})
        levels.set(level, json::Value::make_number(core::wakeword::threshold(level)));
    json::Value first = json::Value::make_object();
    first.set("thresholds", std::move(levels));
    std::printf("%s\n", json::dump(first).c_str());
    for (int i = 4; i < argc; ++i) {
        const std::string file = argv[i];
        std::string bytes, pcm;
        if (!host::read_text(file, bytes)) {
            std::fprintf(stderr, "cannot read %s\n", file.c_str());
            return 1;
        }
        if (file.size() > 4 && file.substr(file.size() - 4) == ".raw") pcm = bytes;
        else if (!core::wav_samples(bytes, core::OnBoardListener::rate, pcm, why)) {
            std::fprintf(stderr, "%s: %s\n", file.c_str(), why.c_str());
            return 1;
        }
        std::vector<int16_t> samples(pcm.size() / 2);
        std::memcpy(samples.data(), pcm.data(), samples.size() * 2);
        samples.resize(samples.size() + core::OnBoardListener::rate, 0);   // quiet after it, so the last one ends
        core::Detector presence(0.6, 8.0);
        json::Value found = json::Value::make_array();
        const size_t frame = core::OnBoardListener::rate / 50;
        for (size_t at = 0; at + frame <= samples.size(); at += frame) {
            const auto utterance = presence.feed(std::span<const int16_t>(samples).subspan(at, frame));
            if (!utterance) continue;
            const auto h = spotter.listen(*utterance);
            json::Value u = json::Value::make_object();
            u.set("score", json::Value::make_number(h.score));
            u.set("from", json::Value::make_number(h.from));
            u.set("to", json::Value::make_number(h.to));
            u.set("length", json::Value::make_number(h.length));
            u.set("heard", json::Value::make_string(h.heard));
            u.set("ms", json::Value::make_number(h.ms));
            found.push(std::move(u));
        }
        json::Value line = json::Value::make_object();
        line.set("file", json::Value::make_string(file));
        line.set("seconds", json::Value::make_number(static_cast<double>(pcm.size() / 2) / core::OnBoardListener::rate));
        line.set("utterances", std::move(found));
        std::printf("%s\n", json::dump(line).c_str());
        std::fflush(stdout);
    }
    return 0;
}

}  // namespace

int converse(int argc, char** argv);   // converse.cpp
int serve(int argc, char** argv);      // serve.cpp

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    std::string command = argv[1];
    if (command == "render") return render(argc, argv);
    if (command == "frames") return frames(argc, argv);
    if (command == "bench") return bench(argc, argv);
    if (command == "play") return play(argc, argv);
    if (command == "converse") {
        const int status = converse(argc, argv);
        return status == 2 ? usage() : status;
    }
    if (command == "listen") return listen(argc, argv);
    if (command == "wake") return wake(argc, argv);
    if (command == "serve") {
        const int status = serve(argc, argv);
        return status == 2 ? usage() : status;
    }
    return usage();
}
