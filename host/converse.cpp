// lite-host converse: the character in a conversation, through Lite's own conversation loop (core/) and stage, in
// real time, into a video with its sound. Only the services are stand-ins:
//
//   - the person: recordings (16-bit mono WAV at 16 kHz) coming in through the "microphone" at the script's times,
//     heard by the board's own listening model (--model), or taken as the script's words without one;
//   - the AI service: replies with the script's words, streamed in pieces as a real one does;
//   - the voice service: speaks each sentence with a recording made beforehand (--voice DIR: voice.json maps each
//     sentence to a 24 kHz WAV; --sentences lists the sentences it will need).
//
// Everything between them is Lite's: the listener, the conversation, the speech planner and syllable timing, the
// speaker's timing, the stage link, the animation director and the renderer.
//
//   lite-host converse PUPPET.lpup LIBRARY.json SCRIPT.json OUT_DIR [--model MODEL.mmrt] [--voice DIR]
//                      [--size WxH] [--background RRGGBB] [--shot full|upper|bust (head and shoulders, the default)]
//                      [--sentences]
//
// SCRIPT.json: {"persona": "...", "listen_at": 0.5, "end": 25,
//               "turns": [{"at": 1.5, "say": "fixtures/speech/03.wav", "heard": "...", "reply": "[happy] ..."}]}
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "image.hpp"
#include "scene.hpp"
#include "lite/core/audio.hpp"
#include "lite/core/conversation.hpp"
#include "lite/core/listening.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/stage_link.hpp"
#include "lite/core/voice.hpp"
#include "lite/json.hpp"
#include "lite/puppet.hpp"
#include "lite/raster.hpp"
#include "lite/stage.hpp"

using namespace lite;
using core::Clock;

namespace {

double since(Clock::time_point t0) { return std::chrono::duration<double>(Clock::now() - t0).count(); }

bool wait_or_stop(double seconds, const std::atomic<bool>& stop) {
    for (double w = 0; w < seconds && !stop.load(); w += 0.005) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return !stop.load();
}

std::vector<int16_t> samples_of(const std::string& pcm) {
    std::vector<int16_t> s(pcm.size() / 2);
    std::memcpy(s.data(), pcm.data(), s.size() * 2);
    return s;
}

// The video's sound, at 24 kHz: what the person said and what the character said, each where it was heard.
struct Track {
    std::mutex mutex;
    std::vector<int32_t> mix;
    void place(double at, std::span<const int16_t> s, int rate) {
        std::lock_guard lock(mutex);
        const double step = static_cast<double>(rate) / core::Voice::rate;
        const size_t first = static_cast<size_t>(std::max(0.0, at) * core::Voice::rate);
        const size_t n = static_cast<size_t>(static_cast<double>(s.size()) / step);
        if (mix.size() < first + n) mix.resize(first + n, 0);
        for (size_t i = 0; i < n; ++i) {
            const double x = static_cast<double>(i) * step;
            const size_t a = static_cast<size_t>(x);
            const double f = x - static_cast<double>(a);
            const double v = s[a] * (1 - f) + (a + 1 < s.size() ? s[a + 1] : s[a]) * f;
            mix[first + i] += static_cast<int32_t>(v);
        }
    }
    bool write_wav(const std::string& path, double seconds) {
        std::lock_guard lock(mutex);
        mix.resize(std::max(mix.size(), static_cast<size_t>(seconds * core::Voice::rate)), 0);
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
        auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
        const uint32_t bytes = static_cast<uint32_t>(mix.size() * 2);
        std::fwrite("RIFF", 1, 4, f);
        u32(36 + bytes);
        std::fwrite("WAVEfmt ", 1, 8, f);
        u32(16);
        u16(1);
        u16(1);
        u32(core::Voice::rate);
        u32(core::Voice::rate * 2);
        u16(2);
        u16(16);
        std::fwrite("data", 1, 4, f);
        u32(bytes);
        for (int32_t v : mix) {
            const int16_t s = static_cast<int16_t>(std::clamp(v, -32768, 32767));
            std::fwrite(&s, 2, 1, f);
        }
        return std::fclose(f) == 0;
    }
};

// The speaker's output: each 20 ms placed on the track where it is heard, as the speaker's own clock has it.
struct TrackSound : core::SoundOut {
    Track& track;
    Clock::time_point t0;
    std::optional<double> due;
    int rate = core::Voice::rate;
    TrackSound(Track& t, Clock::time_point start) : track(t), t0(start) {}
    bool open(int r) override {
        rate = r;
        due.reset();
        return true;
    }
    void write(std::span<const int16_t> s) override {
        const double now = since(t0);
        const double next = due ? *due + core::kFrame : now;
        due = (!due || next < now - 0.05) ? now : next;   // the sound ran dry: the speaker's clock starts again
        track.place(*due + core::kOutputLatency, s, rate);
    }
    void close(bool) override {}
};

// The AI service and the voice service, stood in for.
struct StandIn : core::Net {
    std::vector<std::string> replies;
    std::atomic<size_t> next{0};
    std::map<std::string, std::string> voice;   // sentence -> 24 kHz sound

    core::Answer send(const core::Request& r, const Body& on_body, const std::atomic<bool>& stop) override {
        if (r.url.find("/chat/completions") != std::string::npos) {
            const size_t k = next++;
            const std::u32string reply = core::to_u32(k < replies.size() ? replies[k] : "[thinking] Hmm.");
            if (!wait_or_stop(0.6, stop)) return {0, "stopped"};   // the service thinks a moment
            for (size_t at = 0; at < reply.size(); at += 8) {
                const std::string piece = core::to_utf8(std::u32string_view(reply).substr(at, 8));
                if (!on_body(200, "data: {\"choices\":[{\"delta\":{\"content\":" + json::quote(piece) + "}}]}\n\n")) break;
                if (!wait_or_stop(0.025, stop)) return {0, "stopped"};
            }
            on_body(200, "data: [DONE]\n\n");
            return {200, ""};
        }
        json::Value body;
        json::parse(r.body, body);
        const std::string& text = body["input"].string();
        auto it = voice.find(text);
        if (it == voice.end()) {
            std::fprintf(stderr, "no recording for the sentence: %s\n", text.c_str());
            on_body(404, "{\"error\":{\"message\":\"no recording for that sentence\"}}");
            return {404, ""};
        }
        if (!wait_or_stop(0.25, stop)) return {0, "stopped"};
        for (size_t at = 0; at < it->second.size(); at += 4800) {
            if (!on_body(200, it->second.substr(at, 4800))) break;
            if (!wait_or_stop(0.01, stop)) return {0, "stopped"};
        }
        return {200, ""};
    }
};

// What the character remembers: this conversation, word for word.
struct Remembered : core::Memory {
    std::mutex mutex;
    std::vector<core::Message> past;
    Context context(std::string_view, int, int verbatim) override {
        std::lock_guard lock(mutex);
        const size_t keep = std::min(past.size(), static_cast<size_t>(std::max(0, verbatim)) * 2);
        return {"", std::vector<core::Message>(past.end() - static_cast<std::ptrdiff_t>(keep), past.end())};
    }
    void add_turn(std::string_view heard, std::string_view said, bool) override {
        std::lock_guard lock(mutex);
        if (!heard.empty()) past.push_back({"user", std::string(heard)});
        if (!said.empty()) past.push_back({"assistant", std::string(said)});
    }
};

// The sentences a reply is said in, as the conversation cuts it.
std::vector<std::string> sentences_of(const std::string& reply) {
    core::Splitter splitter;
    std::vector<std::string> out;
    for (auto& p : splitter.feed(reply))
        if (!p.text.empty()) out.push_back(p.text);
    for (auto& p : splitter.flush())
        if (!p.text.empty()) out.push_back(p.text);
    return out;
}

bool read_wav(const std::string& path, int rate, std::vector<int16_t>& out) {
    std::string wav, pcm, why;
    if (!host::read_text(path, wav) || !core::wav_samples(wav, rate, pcm, why)) {
        std::fprintf(stderr, "%s: %s\n", path.c_str(), why.empty() ? "cannot read it" : why.c_str());
        return false;
    }
    out = samples_of(pcm);
    return true;
}

}  // namespace

int converse(int argc, char** argv) {
    if (argc < 6) return 2;
    const std::string puppet_path = argv[2], library_path = argv[3], script_path = argv[4], out = argv[5];
    std::string model_path, voice_dir, shot = "bust";
    int width = 600, height = 800;
    uint32_t background = rgba(32, 32, 40);
    bool list = false;
    for (int i = 6; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--model") model_path = value();
        else if (a == "--voice") voice_dir = value();
        else if (a == "--shot") shot = value();
        else if (a == "--sentences") list = true;
        else if (a == "--size") {
            if (std::sscanf(value().c_str(), "%dx%d", &width, &height) != 2) return 2;
        } else if (a == "--background") {
            if (!host::parse_colour(value(), background)) return 2;
        } else {
            return 2;
        }
    }
    std::string text, error;
    json::Value script;
    if (!host::read_text(script_path, text) || !json::parse(text, script)) {
        std::fprintf(stderr, "%s: cannot read it\n", script_path.c_str());
        return 1;
    }
    struct Turn {
        double at;
        std::string say, heard, reply;
    };
    std::vector<Turn> turns;
    for (const auto& t : script["turns"].items())
        turns.push_back({t["at"].number(), t["say"].string(), t["heard"].string(), t["reply"].string()});
    if (list) {
        // What the voice will be asked to say, for making its recordings.
        std::string all = "[";
        for (const auto& t : turns)
            for (const auto& s : sentences_of(t.reply)) all += (all.size() > 1 ? ",\n " : "") + json::quote(s);
        std::printf("%s]\n", all.c_str());
        return 0;
    }

    // The character, on the stage.
    std::vector<uint8_t> bytes;
    if (!host::read_file(puppet_path, bytes)) return std::fprintf(stderr, "cannot read %s\n", puppet_path.c_str()), 1;
    auto puppet = Puppet::load(bytes, error);
    if (!puppet) return std::fprintf(stderr, "%s: %s\n", puppet_path.c_str(), error.c_str()), 1;
    Library library;
    if (!host::read_text(library_path, text) || !Library::parse(text, library, error))
        return std::fprintf(stderr, "%s: %s\n", library_path.c_str(), error.c_str()), 1;
    Stage stage(*puppet, std::move(library));
    Renderer renderer(*puppet);
    core::StageLink::Lines lines;
    core::StageLink link([&](const std::string& l) { return lines.put(l); });
    stage.on_event = [&](const std::string& line) { link.event(line); };
    stage.ready(width, height);

    // The services.
    StandIn net;
    for (const auto& t : turns) net.replies.push_back(t.reply);
    if (!voice_dir.empty()) {
        json::Value manifest;
        if (!host::read_text(voice_dir + "/voice.json", text) || !json::parse(text, manifest))
            return std::fprintf(stderr, "%s/voice.json: cannot read it\n", voice_dir.c_str()), 1;
        for (const auto& [sentence, file] : manifest.members()) {
            std::vector<int16_t> s;
            if (!read_wav(voice_dir + "/" + file.string(), core::Voice::rate, s)) return 1;
            net.voice[sentence] = std::string(reinterpret_cast<const char*>(s.data()), s.size() * 2);
        }
    }
    core::OpenAICompatible llm("https://ai.stand-in/v1", "", "stand-in");
    auto voice = core::make_voice("custom", "", "stand-in", "stand-in", "https://voice.stand-in/v1");
    Remembered memory;
    Track track;
    const auto t0 = Clock::now();
    TrackSound sound(track, t0);
    core::Speaker speaker(&sound);
    core::Conversation conversation({&net, &llm, voice.get(), &speaker, &link, &memory}, script["persona"].string(),
                                    static_cast<uint64_t>(std::chrono::system_clock::now().time_since_epoch().count()));
    core::OnBoardListener board;
    if (!model_path.empty()) {
        std::vector<uint8_t> model;
        if (!host::read_file(model_path, model) || !board.open(std::move(model), error))
            return std::fprintf(stderr, "%s: %s\n", model_path.c_str(), error.empty() ? "cannot read it" : error.c_str()), 1;
    }
    std::atomic<size_t> hearing{0};
    core::Listener listener(conversation, link, [&](std::span<const int16_t> pcm, std::string& words, const std::atomic<bool>&) {
        const size_t k = hearing++;
        if (!board.is_open()) {
            words = k < turns.size() ? turns[k].heard : "";
            return core::Outcome{};
        }
        std::string why;
        core::OnBoardListener::Timing timing;
        if (!board.transcribe(pcm, words, why, &timing)) return core::Outcome{false, why, false};
        std::printf("%6.2f  the board heard \"%s\" in %.0f ms\n", since(t0), words.c_str(),
                    timing.features_ms + timing.model_ms + timing.decode_ms);
        return core::Outcome{};
    });
    conversation.on_event = [&](std::string_view kind, const std::string& data) {
        listener.conversation_event(kind);
        std::printf("%6.2f  %.*s %s\n", since(t0), static_cast<int>(kind.size()), kind.data(), data.c_str());
    };
    conversation.on_action = [&](const core::Action& a) {   // the device would set the timer or alarm
        std::printf("%6.2f  asked for: %s %s%s %s\n", since(t0), a.kind.c_str(), a.time.c_str(),
                    a.seconds ? (std::to_string(a.seconds) + " s").c_str() : "", a.label.c_str());
    };
    listener.on_event = [&](std::string_view kind, const std::string& data) {
        std::printf("%6.2f  %.*s %s\n", since(t0), static_cast<int>(kind.size()), kind.data(), data.c_str());
    };
    link.send("{\"shot\":" + json::quote(shot) + "}");

    // The microphone: the room, and the person's recordings at their times, 20 ms at a time in real time.
    std::vector<std::vector<int16_t>> said(turns.size());
    for (size_t i = 0; i < turns.size(); ++i)
        if (!turns[i].say.empty() && !read_wav(turns[i].say, core::Listener::rate, said[i])) return 1;
    const double listen_at = script["listen_at"].number(0.5), end = script["end"].number(20.0);
    std::atomic<bool> done{false};
    std::thread microphone([&] {
        bool pressed = false;
        size_t turn = 0, at = 0;
        std::vector<int16_t> frame(320);
        for (int64_t k = 0; !done.load(); ++k) {
            const double t = static_cast<double>(k) * core::kFrame;
            std::this_thread::sleep_until(t0 + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(t)));
            if (!pressed && t >= listen_at) {
                listener.button();   // listening on
                pressed = true;
            }
            for (size_t i = 0; i < frame.size(); ++i)
                frame[i] = static_cast<int16_t>(12 * std::sin(static_cast<double>(k * 320 + static_cast<int64_t>(i)) * 0.37));
            if (turn < turns.size() && t >= turns[turn].at) {
                const auto& s = said[turn];
                if (at == 0) track.place(t, s, core::Listener::rate);   // heard in the room as it is said
                for (size_t i = 0; i < frame.size() && at + i < s.size(); ++i) frame[i] = s[at + i];
                at += frame.size();
                if (at >= s.size()) {
                    ++turn;
                    at = 0;
                }
            }
            listener.frame(frame);
        }
    });

    // The screen, 30 frames a second, into the video as it happens.
    std::filesystem::create_directories(out);
    const std::string silent = out + "/picture.mp4", sound_path = out + "/sound.wav", video = out + "/conversation.mp4";
    const std::string encode = "ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s " + std::to_string(width) + "x" +
                               std::to_string(height) + " -r 30 -i - -c:v libx264 -preset veryfast -pix_fmt yuv420p '" +
                               silent + "'";
    std::FILE* pipe = popen(encode.c_str(), "w");
    if (!pipe) return std::fprintf(stderr, "cannot start ffmpeg\n"), 1;
    host::Picture picture;
    picture.width = width;
    picture.height = height;
    picture.pixels.resize(static_cast<size_t>(width) * height);
    const double dt = 1.0 / 30.0;
    int64_t written = 0;
    for (int64_t k = 0; static_cast<double>(k) * dt < end; ++k) {
        std::this_thread::sleep_until(t0 + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(k * dt)));
        for (const std::string& l : lines.take()) {
            std::optional<float> when;
            std::vector<Command> commands;
            if (parse_command_line(l, when, commands, error))
                for (const Command& c : commands) stage.handle(c);
        }
        stage.tick(static_cast<float>(dt));
        Surface s{picture.pixels.data(), width, height, width};
        if (stage.dark()) {   // the screen dark at night: only what shows over the dark
            clear(s, rgba(0, 0, 0));
        } else {
            renderer.prepare(stage.pose(), Camera::fit(stage.view(), width, height), width, height);
            clear(s, background);
            stage.backdrop().draw(s, 0, width, height);
            renderer.draw(s, 0);
        }
        stage.overlays().draw(s, 0, width, height);
        // Behind time (a slow frame): the same picture for the frames missed, so the video keeps the clock's time.
        const int64_t due = static_cast<int64_t>(since(t0) / dt);
        do {
            std::fwrite(picture.pixels.data(), 4, picture.pixels.size(), pipe);
            ++written;
        } while (written <= due && static_cast<double>(written) * dt < end);
        k = std::max(k, written - 1);
    }
    done = true;
    microphone.join();
    conversation.interrupt();
    conversation.wait();
    pclose(pipe);
    if (!track.write_wav(sound_path, end)) return std::fprintf(stderr, "cannot write %s\n", sound_path.c_str()), 1;
    const std::string mux = "ffmpeg -loglevel error -y -i '" + silent + "' -i '" + sound_path +
                            "' -c:v copy -c:a aac -b:a 128k -shortest '" + video + "'";
    if (std::system(mux.c_str()) != 0) return std::fprintf(stderr, "cannot put the sound with the picture\n"), 1;
    std::printf("%s: %lld frames\n", video.c_str(), static_cast<long long>(written));
    return 0;
}
