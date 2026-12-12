// Timers, alarms and daily wake-ups (the device's part of core/src/lite/core/day.*, as Standard's device.py), with
// stand-in services and the ringing's waits made short: asked for in a reply, kept across a restart, said by the
// character in the model's words then in fixed lines, again until answered (by speaking, or the button), cancelled.
// And speaking first: someone heard in the room, greeted with good morning or after a while apart, as Standard's;
// and the clock over the character, captions, and the screen asleep at night, as Standard's device.py shows them;
// and the picture behind the character: by the time of day, the owner's photos in turn while nobody is talking, a
// special day's festive picture.
#include <algorithm>
#include <cmath>
#include <atomic>
#include <filesystem>

#include "check.hpp"
#include "fakes.hpp"
#include "image.hpp"
#include "lite/core/device.hpp"
#include "lite/core/overlays.hpp"
#include "lite/json.hpp"

using namespace fakes;
using lite::json::Value;

namespace {

struct AlarmRig {
    std::string folder;
    FakeNet net;
    Lines lines;
    StageLink stage;
    Speaker speaker{nullptr, kOutputLatency, false};
    std::unique_ptr<FileSecrets> secrets;
    std::unique_ptr<Device> device;
    std::mutex mutex;
    std::vector<std::pair<std::string, Value>> events;
    std::vector<std::string> prompts, spoken;
    std::atomic<double> now{1796626800};   // Monday 7 December 2026, 07:00 UTC (read by the device's threads)

    // The pictures over the character, for the clock, captions and the screen at night: the fonts and the shelf.
    std::vector<uint8_t> font, font_bold;
    OverlayShelf shelf;
    bool overlays = false;

    explicit AlarmRig(const std::string& name, bool model = true, bool with_overlays = false)
        : folder(check::scratch(name)), overlays(with_overlays) {
        if (overlays) {
            host::read_file(check::fixture("../third_party/dejavu/DejaVuSans.ttf"), font);
            host::read_file(check::fixture("../third_party/dejavu/DejaVuSans-Bold.ttf"), font_bold);
        }
        setenv("TZ", "UTC0", 1);
        tzset();
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        open();
        std::string data, id, why;
        host::read_text(check::fixture("characters/good.char"), data);
        device->characters.install(data, false, id, why, "2026-12-01");
        Value change, merged;
        json::parse(std::string("{\"llm\":{\"provider\":\"") + (model ? "openai" : "") +
                        "\",\"model\":\"m\"},\"tts\":{\"provider\":\"openai\",\"voice\":\"alloy\"},\"owner\":{\"name\":\"Sam\"}}",
                    change);
        device->settings.update(change, merged, why);
        set_secret(*secrets, "openai", "sk-test-not-real-0123456789", why);
        net.set([this](const Request& r) -> FakeNet::Canned {
            if (is_model(r)) {
                Value body;
                json::parse(r.body, body);
                const auto& messages = body["messages"];
                const std::string last = messages[messages.size() - 1]["content"].string();
                if (last.rfind("(", 0) == 0) {   // what the device tells the model: an alarm rang, someone came back
                    std::lock_guard lock(mutex);
                    prompts.push_back(last);
                    return {200, sse("[happy] Time's up, Sam!")};
                }
                if (last.find("pasta") != std::string::npos) return {200, sse("[happy] Sure! [timer 5m pasta] Five minutes.")};
                if (last.find("alarm") != std::string::npos) return {200, sse("Done. [alarm 07:30 the bins] I'll tell you.")};
                if (last.find("never mind") != std::string::npos) return {200, sse("Alright. [cancel pasta]")};
                return {200, sse("Good morning!")};
            }
            Value body;
            json::parse(r.body, body);
            if (body["input"].is_string()) {
                std::lock_guard lock(mutex);
                spoken.push_back(body["input"].string());
            }
            return {200, cut(bursts(3), 4800)};
        });
    }
    void open() {
        stage.set_send(lines.sender());
        secrets = std::make_unique<FileSecrets>(folder + "/secrets.json");
        Device::Parts parts{folder + "/data", secrets.get(), &net, &speaker, &stage, nullptr};
        parts.card = check::fixture("../card");   // the built-in backgrounds, as on the card
        if (overlays) {
            parts.font = font;
            parts.font_bold = font_bold;
            parts.shelf = &shelf;
        }
        device = std::make_unique<Device>(std::move(parts));
        device->clock = [this] { return now.load(); };
        device->ring_timing.again_timer = device->ring_timing.again_alarm = device->ring_timing.again_wake = 0.3;
        device->ring_timing.answer = 0.3;
        device->ring_timing.wait_quiet = 2;
        device->on_event = [this](std::string_view kind, const std::string& data) {
            Value v;
            json::parse(data, v);
            std::lock_guard lock(mutex);
            events.emplace_back(std::string(kind), v);
        };
    }
    ~AlarmRig() {
        device.reset();
        std::filesystem::remove_all(folder);
    }
    std::vector<std::pair<std::string, Value>> all_events() {
        std::lock_guard lock(mutex);
        return events;
    }
    std::vector<Value> timer_events(std::string_view did = "") {
        std::lock_guard lock(mutex);
        std::vector<Value> out;
        for (const auto& [kind, v] : events)
            if (kind == "timer" && (did.empty() || (v["did"].is_string() && v["did"].string() == did))) out.push_back(v);
        return out;
    }
    // What the model was told when an alarm rang, read under the lock the stand-in network writes it with.
    std::vector<std::string> told() {
        std::lock_guard lock(mutex);
        return prompts;
    }
    void wait_told(size_t n) {
        for (int i = 0; i < 300 && told().size() < n; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    size_t count_spoken(std::string_view text) {
        std::lock_guard lock(mutex);
        return static_cast<size_t>(std::count(spoken.begin(), spoken.end(), std::string(text)));
    }
};

}  // namespace

TEST(alarms_a_timer_asked_for_rings_until_its_calls_run_out) {
    AlarmRig rig("lite-alarms-timer");
    std::string why;
    REQUIRE(rig.device->say("Can you time my pasta?", why));
    rig.device->wait();
    auto timers = rig.device->timers();
    REQUIRE(timers.size() == 1);
    CHECK(timers[0].label == "pasta" && timers[0].kind == "timer" && timers[0].due == rig.now + 300);
    CHECK(rig.timer_events().size() == 1 && rig.timer_events()[0]["due"].number() == rig.now + 300);
    // Not yet; then its time comes.
    rig.device->day_step(rig.now + 299);
    CHECK(rig.device->ringing().empty());
    rig.now += 300;
    rig.device->day_step(rig.now);
    CHECK(rig.timer_events("rang").size() == 1 && rig.timer_events("rang")[0]["type"].string() == "timer");
    rig.device->wait();
    // The first call in the model's words, told what happened; the others in Standard's fixed lines.
    REQUIRE(rig.told().size() == 1);
    CHECK(rig.told()[0] == "(The \"pasta\" timer they asked you to set has just finished. Tell them, briefly, in one short sentence.)");
    CHECK(rig.count_spoken("Time's up, Sam!") == 1);
    CHECK(rig.count_spoken("Sam! Your pasta timer has finished!") == 2);
    CHECK(rig.timer_events("not answered").size() == 1);
    CHECK(rig.device->timers().empty() && rig.device->ringing().empty());
}

TEST(alarms_an_alarm_is_answered_by_speaking_and_a_wake_up_by_the_button) {
    AlarmRig rig("lite-alarms-answer");
    std::string why;
    REQUIRE(rig.device->say("Set an alarm for the bins", why));
    rig.device->wait();
    auto timers = rig.device->timers();
    REQUIRE(timers.size() == 1);
    CHECK(timers[0].label == "the bins" && timers[0].kind == "alarm" && timers[0].due == rig.now + 1800);
    rig.now += 1800;
    rig.device->ring_timing.again_alarm = 5;   // a long wait for an answer, which comes
    rig.device->day_step(rig.now);
    rig.wait_told(1);
    REQUIRE(rig.told().size() == 1);
    CHECK(rig.told()[0].find("set for 7:30 am, \"the bins\", has just gone off") != std::string::npos);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    REQUIRE(rig.device->say("Thanks, I'm on it", why));   // they answer
    rig.device->wait();
    CHECK(rig.timer_events("answered").size() == 1);
    CHECK(rig.timer_events("not answered").empty());
    CHECK(rig.count_spoken("Sam! It's half past seven: time for the bins.") == 0);   // no second call
    // A daily wake-up, stopped with the button.
    Value change, merged;
    json::parse("{\"alarms\":{\"wake_ups\":[{\"id\":\"w1\",\"time\":\"08:00\",\"label\":\"work\"}]}}", change);
    REQUIRE(rig.device->settings.update(change, merged, why));
    rig.now = 1796630400 + 30;   // 08:00:30
    rig.device->ring_timing.again_wake = 5;
    rig.device->day_step(rig.now);
    rig.device->day_step(rig.now + 60);   // once a day
    rig.wait_told(2);
    REQUIRE(rig.told().size() == 2);
    CHECK(rig.told()[1].rfind("(The wake-up alarm they set for 8 am has just gone off", 0) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    rig.device->button();
    rig.device->wait();
    CHECK(rig.timer_events("stopped").size() == 1 && rig.timer_events("stopped")[0]["label"].string() == "work");
    CHECK(rig.timer_events("rang").size() == 2);
    bool alarm_stopped = false;
    for (const auto& [kind, v] : rig.all_events()) alarm_stopped = alarm_stopped || (kind == "button" && v["did"].string() == "alarm stopped");
    CHECK(alarm_stopped);
}

TEST(alarms_cancelled_kept_across_a_restart_and_said_without_a_model) {
    AlarmRig rig("lite-alarms-keep");
    std::string why;
    REQUIRE(rig.device->say("Can you time my pasta?", why));
    rig.device->wait();
    REQUIRE(rig.device->say("Oh never mind", why));
    rig.device->wait();
    CHECK(rig.device->timers().empty() && rig.timer_events("cancelled").size() == 1);
    // Kept across a restart.
    REQUIRE(rig.device->say("Can you time my pasta?", why));
    rig.device->wait();
    rig.device.reset();
    rig.events.clear();
    rig.open();
    rig.device->start();
    REQUIRE(rig.device->timers().size() == 1);
    CHECK(rig.device->timers()[0].label == "pasta" && rig.device->cancel_timer("pasta") && !rig.device->cancel_timer("pasta"));
    // No model chosen: the alarm says why, then its fixed line in the character's own voice.
    Value change, merged;
    json::parse("{\"llm\":{\"provider\":\"\"}}", change);
    REQUIRE(rig.device->settings.update(change, merged, why));
    rig.device->changed();
    CHECK(rig.device->try_wake_up());
    CHECK(!rig.device->try_wake_up());   // one is ringing already
    rig.device->wait();
    CHECK(rig.count_spoken("Good morning, Sam! It's seven o'clock, time to get up.") == 1);
    bool told = false;
    for (const auto& [kind, v] : rig.all_events())
        told = told || (kind == "error" && v["message"].string() == "the alarm: no language model is chosen yet");
    CHECK(told);
}

namespace {

// The microphone at 16 kHz, 20 ms at a time: a quiet room, and someone speaking.
void hear(Device& d, double seconds, bool speech) {
    std::vector<int16_t> s(320);
    const int frames = static_cast<int>(seconds / 0.02);
    for (int f = 0; f < frames; ++f) {
        for (size_t i = 0; i < s.size(); ++i) {
            const double n = static_cast<double>(f * 320 + static_cast<int>(i));
            s[i] = speech ? static_cast<int16_t>(7000 * (0.55 + 0.45 * std::sin(n / 509.0)) * std::sin(n * 0.0746))
                          : static_cast<int16_t>(20 * std::sin(n * 0.37));
        }
        d.frame(s);
    }
}

}  // namespace

TEST(alarms_speaking_first_greets_whoever_comes_back) {
    AlarmRig rig("lite-alarms-greet");
    std::string why;
    Value change, merged;
    // Off (as it comes): someone heard, nothing said.
    rig.now = 1796632200;   // Monday 08:30 (quiet hours, as they come, last until 8)
    hear(*rig.device, 0.5, false);
    hear(*rig.device, 1.2, true);
    hear(*rig.device, 1.0, false);
    rig.device->wait();
    CHECK(rig.told().empty());
    // On: the first time it hears anyone this morning, good morning (and then it listens for an answer).
    REQUIRE(json::parse("{\"speak_first\":{\"on\":true}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    hear(*rig.device, 0.5, false);
    hear(*rig.device, 0.3, true);   // a cough: not someone there
    hear(*rig.device, 1.0, false);
    rig.device->wait();
    CHECK(rig.told().empty());
    hear(*rig.device, 1.2, true);
    hear(*rig.device, 1.0, false);
    rig.wait_told(1);
    rig.device->wait();
    REQUIRE(rig.told().size() == 1);
    CHECK(rig.told()[0].rfind("(Nothing has been said yet. It is morning, and you hear someone nearby", 0) == 0);
    bool said = false;
    for (const auto& [kind, v] : rig.all_events())
        said = said || (kind == "speaking first" && v["morning"].boolean() && v["apart"].number() == rig.now);
    CHECK(said);   // nothing said ever before: apart since 1970, as Standard counts it
    CHECK(rig.device->state() == "listening");
    // A minute later, heard again: once is enough.
    rig.now += 60;
    hear(*rig.device, 0.1, false);
    hear(*rig.device, 1.2, true);
    hear(*rig.device, 1.0, false);
    rig.device->wait();
    CHECK(rig.told().size() == 1);
    // The afternoon, hours after the greeting it said: greeted after a while apart.
    rig.now = 1796659200;   // 16:00
    hear(*rig.device, 0.1, false);   // (the time to answer ran out long ago)
    CHECK(rig.device->state() == "idle");
    hear(*rig.device, 1.2, true);
    hear(*rig.device, 1.0, false);
    rig.wait_told(2);
    rig.device->wait();
    REQUIRE(rig.told().size() == 2);
    CHECK(rig.told()[1] == "(Nothing has been said yet. You hear someone nearby, most likely them, after about 8 hours without "
                           "talking. Speak first: greet them warmly and briefly, one or two short sentences, in your own way. "
                           "If a plan of theirs has had its day, you may ask how it went.)");
    // Late at night (quiet hours), and with the microphone off: nothing.
    rig.now = 1796686200;   // 23:30
    hear(*rig.device, 0.1, false);
    hear(*rig.device, 1.2, true);
    hear(*rig.device, 1.0, false);
    rig.device->wait();
    CHECK(rig.told().size() == 2);
    rig.now = 1796742000 + 3600;   // Tuesday 15:00
    REQUIRE(json::parse("{\"microphone\":{\"muted\":true}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    rig.device->someone_near();
    rig.device->wait();
    CHECK(rig.told().size() == 2);
}

namespace {

// The overlay commands sent to the stage so far, for a slot (the picture's name, or "" for one that fades out).
std::vector<std::string> overlay_lines(AlarmRig& rig, const std::string& slot) {
    std::vector<std::string> out;
    for (const auto& line : rig.lines.all()) {
        Value v;
        if (!json::parse(line, v) || !v.find("overlay") || v["overlay"]["slot"].string() != slot) continue;
        out.push_back(v["overlay"]["image"].is_string() ? v["overlay"]["image"].string() : "");
    }
    return out;
}

void settle(AlarmRig& rig) {
    rig.device->wait();
    rig.device->overlays()->poke();
    rig.device->overlays()->wait();
}

}  // namespace

TEST(alarms_the_clock_captions_and_the_screen_at_night) {
    AlarmRig rig("lite-alarms-overlays", true, true);
    REQUIRE(rig.device->overlays());
    rig.device->overlays()->set_time([&rig] { return rig.now.load(); });
    std::string why;
    Value change, merged;
    rig.now = 1796637600;   // Monday 7 December 2026, 10:00 UTC
    REQUIRE(json::parse("{\"clock\":{\"show\":\"idle\",\"hours\":\"24\"},\"captions\":{\"on\":true,\"heard\":true},"
                        "\"screen\":{\"sleep\":true,\"sleep_from\":23,\"sleep_to\":7,\"how\":\"dim\"}}", change) &&
            rig.device->settings.update(change, merged, why));
    rig.device->changed();
    // The clock while nobody is talking (shown as the setting changed), drawn as Standard draws it, changed each minute.
    CHECK(rig.device->clock_step(rig.now) == "10:00||Mon 7 Dec|1024x600");
    settle(rig);
    auto clocks = overlay_lines(rig, "clock");
    REQUIRE(clocks.size() == 1);
    const auto picture = rig.shelf.take(clocks[0]);
    REQUIRE(picture);
    const auto want = overlays::clock(*[&] {
        static overlays::Fonts f;
        f.regular.load(rig.font);
        f.bold.load(rig.font_bold);
        return &f;
    }(), "10:00", "", "Mon 7 Dec", std::nullopt, {1024, 600});
    CHECK(picture->width == want.width && picture->height == want.height && picture->pixels == want.premultiplied());
    rig.now += 30;
    rig.device->clock_step(rig.now);
    settle(rig);
    CHECK(overlay_lines(rig, "clock").size() == 1);   // the same minute: nothing new
    rig.now += 31;
    CHECK(rig.device->clock_step(rig.now) == "10:01||Mon 7 Dec|1024x600");
    settle(rig);
    CHECK(overlay_lines(rig, "clock").size() == 2);
    // Talking: what it heard at the top, the clock gone to make room, the reply's sentences as captions; after the
    // reply, the caption stays three seconds, then the clock comes back.
    REQUIRE(rig.device->say("Hello there", why));
    settle(rig);
    CHECK(!overlay_lines(rig, "heard").empty());
    CHECK(overlay_lines(rig, "clock").back().empty());
    const auto captions = overlay_lines(rig, "caption");
    CHECK(!captions.empty() && !captions[0].empty());
    CHECK(rig.device->overlays()->shown("caption"));
    rig.now += 3.1;
    settle(rig);
    CHECK(!rig.device->overlays()->shown("caption") && !rig.device->overlays()->shown("heard"));
    CHECK(!rig.device->clock_step(rig.now).empty());
    settle(rig);
    CHECK(!overlay_lines(rig, "clock").back().empty());
    // The screen at night: dimmed in its hours once nothing has happened for 90 seconds; lit again by the button.
    rig.now = 1796686200;   // 23:30
    CHECK(rig.device->screen_step(rig.now) == "dim");
    bool veiled = false;
    for (const auto& line : rig.lines.all()) veiled = veiled || line == "{\"screen\":\"dim\"}";
    CHECK(veiled);   // the stage told
    bool told = false;
    for (const auto& [kind, v] : rig.all_events()) told = told || (kind == "screen" && v["screen"].string() == "dim");
    CHECK(told && rig.device->screen_mode() == "dim");
    CHECK(!rig.device->clock_step(rig.now).empty());   // a dimmed screen keeps the clock
    rig.device->button();   // listening, too
    CHECK(rig.device->screen_mode() == "on");
    CHECK(rig.device->screen_step(rig.now + 200) == "on");   // not while it listens
    rig.device->button();   // listening off
    CHECK(rig.device->screen_step(rig.now + 60) == "on");    // just now: not yet
    CHECK(rig.device->screen_step(rig.now + 91) == "dim");   // 90 seconds of nothing
    // Dark ("off"): the clock goes too.
    REQUIRE(json::parse("{\"screen\":{\"how\":\"off\"}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    CHECK(rig.device->screen_step(rig.now + 92) == "off" && rig.device->screen_mode() == "off");
    CHECK(rig.device->clock_step(rig.now + 92).empty());
    // The microphone turned off: its sign; on again: gone.
    REQUIRE(json::parse("{\"microphone\":{\"muted\":true},\"screen\":{\"sleep\":false}}", change) &&
            rig.device->settings.update(change, merged, why));
    rig.device->changed();
    settle(rig);
    CHECK(rig.device->screen_mode() == "on" && rig.device->overlays()->shown("mic-off") && !overlay_lines(rig, "mic-off").back().empty());
    // A stage that starts again shows nothing over the character: the sign, still wanted, is sent again.
    const size_t signs = overlay_lines(rig, "mic-off").size();
    rig.device->stage_event("{\"event\":\"ready\",\"width\":600,\"height\":1024}");
    settle(rig);
    CHECK(overlay_lines(rig, "mic-off").size() == signs + 1);
    REQUIRE(json::parse("{\"microphone\":{\"muted\":false}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    settle(rig);
    CHECK(!rig.device->overlays()->shown("mic-off") && overlay_lines(rig, "mic-off").back().empty());
}

namespace {

// The picture the stage was last told to draw behind the character (its file's name), and the whole of it.
Value last_background(AlarmRig& rig) {
    Value last;
    for (const auto& line : rig.lines.all()) {
        Value v;
        if (json::parse(line, v) && v.find("background")) last = v["background"];
    }
    return last;
}
std::string picture_of(const Value& spec) {
    if (!spec.is_object()) return "";
    const std::string p = spec["path"].string();
    const size_t slash = p.rfind('/'), dot = p.rfind('.');
    return p.substr(slash + 1, dot - slash - 1);
}

}  // namespace

TEST(alarms_the_picture_behind_and_the_photo_frame) {
    AlarmRig rig("lite-alarms-backgrounds");
    std::string why;
    Value change, merged;
    // As it comes: by the time of day (07:00, morning: the soft morning picture), told to the stage as Standard tells it.
    CHECK(rig.device->show_background(true));
    Value spec = last_background(rig);
    CHECK(picture_of(spec) == "dawn" && spec["dim"].number() == 0 && spec["parallax"].number() == 1);
    CHECK(!rig.device->show_background());   // the same picture: not told again
    rig.now = 1796659200;   // 16:00: the afternoon's clear sky, at the next step while nobody is talking
    CHECK(rig.device->background_step(rig.now) && picture_of(last_background(rig)) == "day");
    // The owner's pictures, one after another (every five minutes), only while nobody is talking.
    std::vector<uint8_t> px(640 * 480 * 3, 100);
    std::string jpeg, first, second;
    REQUIRE(host::write_jpeg_bytes(640, 480, px, jpeg));
    REQUIRE(rig.device->backgrounds().add(jpeg, "Beach", 1, first, why));
    REQUIRE(rig.device->backgrounds().add(jpeg, "Garden", 2, second, why));
    REQUIRE(json::parse("{\"background\":{\"choice\":\"photos\",\"every\":5}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    const std::string shown = picture_of(last_background(rig));
    CHECK(shown == first || shown == second);
    rig.now += 300;
    CHECK(rig.device->background_step(rig.now));
    const std::string next = picture_of(last_background(rig));
    CHECK((next == first || next == second) && next != shown);
    rig.device->button();   // listening: someone is talking with it
    rig.now += 300;
    CHECK(!rig.device->background_step(rig.now) && picture_of(last_background(rig)) == next);
    rig.device->button();
    CHECK(rig.device->background_step(rig.now) && picture_of(last_background(rig)) == shown);
    // A special day (the owner's birthday): its festive picture all day; none at all if the owner chose none.
    REQUIRE(json::parse("{\"owner\":{\"birthday\":\"12-07\"}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    CHECK(picture_of(last_background(rig)) == "party");
    REQUIRE(json::parse("{\"background\":{\"choice\":\"none\"}}", change) && rig.device->settings.update(change, merged, why));
    rig.device->changed();
    CHECK(last_background(rig).is_null());
    // A character's own choice wins over the device's.
    REQUIRE(json::parse("{\"background\":{\"choice\":\"room\",\"dim\":0.3},\"special_days\":{\"festive\":false}}", change));
    Value own = Value::make_object();
    own.set("background", change["background"]);
    rig.device->characters.set_device_settings(rig.device->active_id(), own);
    REQUIRE(json::parse("{\"background\":{\"choice\":\"auto\"},\"special_days\":{\"festive\":false}}", change) &&
            rig.device->settings.update(change, merged, why));
    rig.device->changed();
    spec = last_background(rig);
    CHECK(picture_of(spec) == "room" && std::abs(spec["dim"].number() - 0.3) < 1e-12);   // (near: x87 builds)
}

