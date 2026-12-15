#include "lite/stage.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace lite {

namespace {

std::string number(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v));
    return buf;
}

}  // namespace

Stage::Stage(const Puppet& puppet, Library library, Options options)
    : puppet_(puppet),
      options_(options),
      mapper_(Mapper::automatic(puppet)),
      behaviour_(options.seed),
      motion_(std::move(library), [this](const char* key) { return mapper_.drives(key); }, options.seed),
      overrides_(puppet),
      physics_(puppet),
      pose_(puppet),
      animated_(puppet.defaults()),
      values_(puppet.defaults()) {
    behaviour_.set_idle_motion(!options.still);
    // Each gesture a little different every time (unless holding still, for comparisons).
    motion_.set_variation(!options.still);
    // Lite's puppets close their eyes by fading drawn lids, like Standard's Inochi2D puppets: no half-closed rest.
    behaviour_.set_smooth_eyelids(false);
    motion_.set_smooth_eyelids(false);
    pose_.update(values_);
}

bool Stage::set_mapping(const json::Value& spec, std::string& error) {
    Mapper m;
    if (!Mapper::with_overrides(puppet_, spec, m, error)) return false;
    mapper_ = std::move(m);
    return true;
}

void Stage::emit(const std::string& json) {
    if (on_event) on_event(json);
}

void Stage::ready(int width, int height) {
    screen_width_ = width;
    screen_height_ = height;
    auto list = [](const std::vector<std::string>& names) {
        std::string out = "[";
        for (size_t i = 0; i < names.size(); ++i) out += (i ? "," : "") + json::quote(names[i]);
        return out + "]";
    };
    auto pair = [](float x, float y) { return "[" + number(x) + "," + number(y) + "]"; };
    std::vector<std::string> names;
    for (const Param& p : puppet_.params) names.push_back(p.name);
    std::string out = "{\"event\":\"ready\",\"puppet\":" + json::quote(puppet_.name) + ",\"format\":\"lpup\",\"parts\":" +
                      std::to_string(puppet_.parts.size()) + ",\"params\":" + std::to_string(puppet_.params.size()) +
                      ",\"param_names\":" + list(names) + ",\"param_info\":[";
    for (size_t i = 0; i < puppet_.params.size(); ++i) {
        const Param& p = puppet_.params[i];
        out += std::string(i ? "," : "") + "{\"name\":" + json::quote(p.name) + ",\"vec2\":" + (p.two_axes ? "true" : "false") +
               ",\"min\":" + pair(p.min, p.y.min) + ",\"max\":" + pair(p.max, p.y.max) + ",\"default\":" + pair(p.def, p.y.def) + "}";
    }
    out += "],\"controls\":[";
    bool first = true;
    for (const auto& [control, target] : mapper_.targets()) {
        out += std::string(first ? "" : ",") + "{\"control\":\"" + control_key(control) + "\",\"param\":" +
               json::quote(puppet_.params[target.param].name) + ",\"axis\":\"" + (target.axis ? "y" : "x") + "\",\"min\":" +
               number(target.lo) + ",\"max\":" + number(target.hi) + ",\"rest\":" + number(target.mid) + "}";
        first = false;
    }
    out += "],\"emotions\":" + list(motion_.emotions()) + ",\"gestures\":" + list(motion_.gestures()) +
           ",\"actions\":" + list(motion_.actions()) + ",\"strokes\":{";
    first = true;
    for (const auto& [name, at] : motion_.strokes()) {
        out += std::string(first ? "" : ",") + json::quote(name) + ":" + number(at);
        first = false;
    }
    out += "},\"expressions\":[],\"width\":" + std::to_string(width) + ",\"height\":" + std::to_string(height) +
           ",\"renderer\":\"lite\"}";
    emit(out);
}

void Stage::react(std::span<const char* const> reactions) {
    for (const char* name : reactions)
        if (motion_.react(name)) emit("{\"event\":\"gesture\",\"name\":" + json::quote(name) + ",\"cause\":\"reaction\"}");
}

void Stage::gesture_event(const std::string& name, const char* cause, const Start& s, bool report_skipped) {
    std::string base = "{\"event\":\"gesture\",\"name\":" + json::quote(name) + ",\"cause\":\"" + cause + "\"";
    switch (s.what) {
        case Start::What::Now: emit(base + "}"); break;
        case Start::What::Instead: emit(base + ",\"played\":" + json::quote(motion_.clip_name(s.clip)) + "}"); break;
        case Start::What::Queued: emit("{\"event\":\"gesture_waiting\",\"name\":" + json::quote(name) + "}"); break;
        case Start::What::Skipped:
            if (report_skipped)
                emit("{\"event\":\"gesture_skipped\",\"name\":" + json::quote(name) + ",\"cause\":\"" + cause +
                     "\",\"why\":" + json::quote(s.why) + "}");
            break;
    }
}

void Stage::handle(const Command& c) {
    std::string error;
    switch (c.kind) {
        case Command::Kind::Mouth: behaviour_.set_mouth(c.a); break;
        case Command::Kind::State:
            if (c.state != State::Speaking) speech_.stop();
            if (c.state != behaviour_.state()) {
                behaviour_.set_state(c.state);
                emit(std::string("{\"event\":\"state\",\"state\":\"") + state_name(c.state) + "\"}");
                auto reactions = director_.on_state(c.state);
                react(reactions);
            }
            break;
        case Command::Kind::Clock: director_.set_clock(c.a); break;
        case Command::Kind::Poke: {
            auto reactions = director_.poke();
            react(reactions);
            break;
        }
        case Command::Kind::Heard:
            heard_ = c.a;
            director_.hear(c.a);
            break;
        case Command::Kind::Temperament:
            director_.set_temperament(c.a, c.b);
            motion_.set_expressiveness(c.b);
            break;
        case Command::Kind::GesturesOff: motion_.set_disabled(c.names); break;
        case Command::Kind::Define: {
            std::string name;
            if (!motion_.define(c.entry, name, error)) emit("{\"event\":\"error\",\"message\":" + json::quote(error) + "}");
            else announce_library(false);
            break;
        }
        case Command::Kind::Undefine:
            if (!motion_.undefine(c.name, error)) emit("{\"event\":\"error\",\"message\":" + json::quote(error) + "}");
            else announce_library(false);
            break;
        case Command::Kind::Live: live_.set(c.live); break;
        case Command::Kind::Describe: announce_library(true); break;
        case Command::Kind::Look: behaviour_.set_look(c.a, c.b); break;
        case Command::Kind::Blink: behaviour_.blink_now(); break;
        case Command::Kind::Set:
            if (!overrides_.set(c.name, {c.a, c.b}, c.ease))
                emit("{\"event\":\"error\",\"message\":" + json::quote("this puppet has no parameter '" + c.name + "'") + "}");
            break;
        case Command::Kind::Unset: overrides_.clear(c.name, c.ease); break;
        case Command::Kind::ClearAll: overrides_.clear_all(c.ease); break;
        case Command::Kind::Emotion: {
            std::optional<std::string> started;
            if (!motion_.set_emotion(c.name, c.a, started, error)) {
                emit("{\"event\":\"error\",\"message\":" + json::quote(error) + "}");
                break;
            }
            emit("{\"event\":\"emotion\",\"emotion\":" + json::quote(c.name) + ",\"intensity\":" + number(c.a) + "}");
            if (started) emit("{\"event\":\"gesture\",\"name\":" + json::quote(*started) + ",\"cause\":\"emotion\"}");
            break;
        }
        case Command::Kind::Gesture: {
            Start s;
            if (!motion_.play(c.name, c.a, s, error)) emit("{\"event\":\"error\",\"message\":" + json::quote(error) + "}");
            else gesture_event(c.name, "command", s, true);
            break;
        }
        case Command::Kind::RandomGestures: motion_.set_random(c.on); break;
        case Command::Kind::Perform: speech_.start(c.perf); break;
        case Command::Kind::Syllable:
            for (const auto& [name, strength] : speech_.syllable(c.index)) {
                Start s;
                if (!motion_.suggest(name, strength, s, error)) continue;
                if (s.what != Start::What::Queued) gesture_event(name, "speech", s, true);
            }
            break;
        case Command::Kind::Background: set_background(c.background); break;
        case Command::Kind::Shot:
            shot_ = static_cast<Shot>(c.index);
            emit("{\"event\":\"shot\",\"shot\":" + json::quote(c.name) + "}");
            break;
        case Command::Kind::Overlay: {
            if (!c.image) {
                overlays_.hide(c.name);
                break;
            }
            auto picture = shelf ? shelf->take(*c.image) : nullptr;
            if (!shelf) emit("{\"event\":\"error\",\"message\":\"pictures cannot be shown over this character\"}");
            else if (!picture) emit("{\"event\":\"error\",\"message\":" + json::quote("no picture named " + *c.image + " was left for the stage") + "}");
            else overlays_.show(c.name, c.anchor, c.look, std::move(picture));
            break;
        }
        case Command::Kind::Screen:
            if (overlays_.screen() != c.screen) {
                overlays_.set_screen(c.screen);
                emit(std::string("{\"event\":\"screen\",\"screen\":\"") + overlay::screen_name(c.screen) + "\"}");
            }
            break;
        case Command::Kind::TouchConfig: {
            touch_.set_config(c.touch_config);
            const bool effects = c.touch_config.enabled && c.touch_config.effects;
            fx_.set_enabled(effects);
            update_regions();
            json::Value e = json::Value::make_object();
            e.set("event", json::Value::make_string("touch_config"));
            e.set("enabled", json::Value::make_bool(c.touch_config.enabled));
            e.set("character_touch", json::Value::make_bool(c.touch_config.character_touch));
            e.set("effects", json::Value::make_bool(effects));
            e.set("regions", touch_.regions().to_json());
            emit(json::dump(e));
            break;
        }
        case Command::Kind::TouchCapture: touch_.set_capture(c.touch_capture); break;
        case Command::Kind::TouchSim: on_touch(c.sample); break;
        case Command::Kind::TouchFx: fx_.spawn(c.name, c.a, c.b); break;
        case Command::Kind::Quit: quit_ = true; break;
    }
}

void Stage::on_touch(const TouchSample& sample) {
    const bool sleeping = overlays_.screen() != overlay::Screen::On;
    touch_output(touch_.on_sample(sample, sleeping, fx_));
}

void Stage::touch_output(const TouchOutput& out) {
    // Light the screen, wake the character, play its reaction, tell the core (Standard's touch_output).
    if (out.wake_screen && overlays_.screen() != overlay::Screen::On) {
        overlays_.set_screen(overlay::Screen::On);
        emit("{\"event\":\"screen\",\"screen\":\"on\",\"cause\":\"touch\"}");
    }
    if (out.poke_director) {
        auto reactions = director_.poke();
        react(reactions);
    }
    for (const char* name : out.reactions)
        if (motion_.react(name)) emit("{\"event\":\"gesture\",\"name\":" + json::quote(name) + ",\"cause\":\"touch\"}");
    if (out.blink) behaviour_.blink_now();
    for (const auto& e : out.events) emit(json::dump(e));
}

std::optional<std::array<Rect, 3>> Stage::touch_boxes() const {
    const auto& b = puppet_.bounds;
    const auto h = head();
    if (!h || !(b[2] > b[0] && b[3] > b[1])) return std::nullopt;
    const Rect head_box = *h;
    const float w = head_box[2] - head_box[0], ht = head_box[3] - head_box[1];
    const Rect face = puppet_.face ? Rect{(*puppet_.face)[0], (*puppet_.face)[1], (*puppet_.face)[2], (*puppet_.face)[3]}
                                   : Rect{head_box[0] + 0.15f * w, head_box[1] + 0.4f * ht, head_box[2] - 0.15f * w, head_box[3]};
    const float bw = w * 1.4f, cx = (head_box[0] + head_box[2]) * 0.5f;
    const Rect body{std::max(cx - bw, b[0]), head_box[3], std::min(cx + bw, b[2]), b[3]};
    return std::array<Rect, 3>{head_box, face, body};
}

void Stage::update_regions() {
    // Where the head, face and body are on the screen now: the puppet's boxes through the camera that draws it
    // (Camera::fit: 0.94 of the screen for the view, centred).
    if (!touch_.config().enabled) return;
    const auto boxes = touch_boxes();
    const auto v = view();
    if (!boxes || !(v[2] > v[0] && v[3] > v[1])) return;
    const float w = static_cast<float>(std::max(screen_width_, 1)), h = static_cast<float>(std::max(screen_height_, 1));
    const float scale = 0.94f * std::min(w / (v[2] - v[0]), h / (v[3] - v[1]));
    const std::pair<float, float> centre{(v[0] + v[2]) * 0.5f, (v[1] + v[3]) * 0.5f};
    touch_.set_regions(Regions::from_boxes((*boxes)[0], (*boxes)[1], (*boxes)[2], centre, scale, w, h).clamped());
}

void Stage::set_background(const std::optional<BackdropSpec>& spec) {
    std::shared_ptr<const Image> picture;
    const bool same_picture = spec && backdrop_.spec() && spec->path == backdrop_.spec()->path;
    if (spec && !same_picture) {
        // A picture that cannot be read leaves the one shown, and says why (as Standard's stage).
        Image image;
        std::string why;
        if (!load_picture) {
            why = "this stage cannot show pictures";
        } else if (!load_picture(spec->path, image, why)) {
            if (why.empty()) why = "cannot read the background " + spec->path;
        } else if (image.width <= 0 || image.height <= 0 || image.width > kLargestPicture || image.height > kLargestPicture ||
                   image.pixels.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height)) {
            why = "the background is " + std::to_string(image.width) + " x " + std::to_string(image.height) +
                  " pixels; at most " + std::to_string(kLargestPicture) + " on a side";
        }
        if (!why.empty()) {
            emit("{\"event\":\"error\",\"message\":" + json::quote(why) + "}");
            return;
        }
        picture = std::make_shared<const Image>(fit_for_screen(std::move(image), screen_width_, screen_height_));
    }
    backdrop_.set(spec, std::move(picture));
    emit(std::string("{\"event\":\"background\",\"shown\":") + (backdrop_.spec() ? "true" : "false") + "}");
}

void Stage::announce_library(bool clips) {
    // What the character can do now (after the library changed), and with `clips` the whole library (Standard's).
    json::Value e = json::Value::make_object();
    e.set("event", json::Value::make_string("library"));
    const auto names = [](const std::vector<std::string>& list) {
        json::Value out = json::Value::make_array();
        for (const auto& n : list) out.push(json::Value::make_string(n));
        return out;
    };
    e.set("gestures", names(motion_.gestures()));
    e.set("actions", names(motion_.actions()));
    json::Value strokes = json::Value::make_object();
    for (const auto& [name, at] : motion_.strokes()) strokes.set(name, json::Value::make_number(at));
    e.set("strokes", std::move(strokes));
    if (clips) {
        e.set("clips", motion_.describe());
        json::Value controls = json::Value::make_array();
        for (const char* k : kKeyNames) controls.push(json::Value::make_string(k));
        e.set("controls", std::move(controls));
    }
    emit(json::dump(e));
}

void Stage::heartbeat(float dt) {
    ++frames_since_beat_;
    beat_seconds_ += dt;
    if (beat_seconds_ < 1.0) return;
    const double frames = std::max(frames_since_beat_, 1);
    const auto per_frame = [&](double total) { return std::round(total * 1000.0 / frames * 100.0) / 100.0; };
    const auto hundredths = [](double x) { return json::Value::make_number(std::round(x * 100.0) / 100.0); };
    json::Value e = json::Value::make_object();
    e.set("event", json::Value::make_string("heartbeat"));
    e.set("fps", json::Value::make_number(std::round(frames_since_beat_ / beat_seconds_ * 10.0) / 10.0));
    e.set("state", json::Value::make_string(state_name(behaviour_.state())));
    e.set("mood", json::Value::make_string(motion_.mood()));
    json::Value playing = json::Value::make_array();
    for (const auto& n : motion_.playing()) playing.push(json::Value::make_string(n));
    e.set("playing", std::move(playing));
    json::Value channels = json::Value::make_object();
    for (const auto& [channel, name] : motion_.holders()) channels.set(channel, json::Value::make_string(name));
    e.set("channels", std::move(channels));
    const auto used = motion_.budget_used();
    json::Value budget = json::Value::make_object();
    budget.set("own", json::Value::make_number(used[0]));
    budget.set("big", json::Value::make_number(used[1]));
    budget.set("mood", json::Value::make_number(used[2]));
    budget.set("idle", json::Value::make_number(used[3]));
    e.set("budget", std::move(budget));
    json::Value drives = json::Value::make_object();
    drives.set("hour", hundredths(director_.hour()));
    drives.set("energy", hundredths(director_.energy));
    drives.set("attention", hundredths(director_.attention));
    drives.set("boredom", hundredths(director_.boredom));
    drives.set("sleepiness", hundredths(director_.sleepiness));
    drives.set("dozing", json::Value::make_bool(director_.dozing));
    e.set("drives", std::move(drives));
    // Average milliseconds per frame: moving the character, and drawing it (told by the platform).
    e.set("update_ms", json::Value::make_number(per_frame(update_time_)));
    e.set("draw_ms", json::Value::make_number(per_frame(draw_time_)));
    e.set("screen", json::Value::make_string(overlay::screen_name(overlays_.screen())));
    json::Value showing = json::Value::make_array();
    for (const auto& slot : overlays_.showing()) showing.push(json::Value::make_string(slot));
    e.set("overlays", std::move(showing));
    // The touch edition: where the character is on the screen, and whether a finger is on it.
    if (touch_.config().enabled) {
        json::Value t = json::Value::make_object();
        t.set("regions", touch_.regions().to_json());
        t.set("touching", json::Value::make_bool(touch_.touching()));
        t.set("effects", json::Value::make_number(static_cast<double>(fx_.count())));
        e.set("touch", std::move(t));
    } else {
        e.set("touch", json::Value());
    }
    emit(json::dump(e));
    frames_since_beat_ = 0;
    beat_seconds_ = update_time_ = draw_time_ = 0;
}

void Stage::tick(float dt) {
    // The time this frame takes to move the character, for the heartbeat (however the frame ends).
    struct Timed {
        double& total;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        ~Timed() { total += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); }
    } timed{update_time_};
    heartbeat(dt);
    touch_output(touch_.tick(dt, fx_));
    overlays_.update(dt);
    if (overlays_.dark()) return;   // the screen is dark: nothing is moved (Standard's stage, its frame)
    Direction direction = director_.update(dt);
    react(direction.reactions);
    for (const auto& [name, strength] : direction.responses) {
        Start s;
        std::string error;
        if (!motion_.suggest(name, strength, s, error)) continue;
        if (s.what == Start::What::Now || s.what == Start::What::Instead) {
            emit("{\"event\":\"gesture\",\"name\":" + json::quote(name) + ",\"cause\":\"listening\"}");
        } else if (s.what == Start::What::Skipped) {
            emit("{\"event\":\"gesture_skipped\",\"name\":" + json::quote(name) + ",\"cause\":\"listening\",\"why\":" +
                 json::quote(s.why) + "}");
        }
    }
    motion_.set_idle(direction.idle, direction.mood_share);
    motion_.set_pace(direction.pace);
    motion_.set_resting(direction.resting);
    auto [energy, beats] = motion_.style();
    behaviour_.set_style(energy * direction.liveliness, beats);
    behaviour_.set_drowsy(direction.drowsy);
    controls_ = behaviour_.update(dt);
    // While a person moves it live, the character starts no gestures or idle actions of its own.
    if (auto started = motion_.apply(dt, controls_, behaviour_.state(), !options_.still && !live_.is_on()))
        emit("{\"event\":\"gesture\",\"name\":" + json::quote(started->first) + ",\"cause\":\"" + started->second + "\"}");
    speech_.apply(dt, behaviour_.state() == State::Speaking, controls_);
    // The eyes following a finger, and the look of being stroked (the touch edition).
    touch_.apply_pose(controls_);
    live_.apply(dt, controls_);
    if (fx_.enabled()) {
        const float level = behaviour_.state() == State::Listening ? heard_ : controls_.mouth_open;
        fx_.update(dt, behaviour_.state(), level, touch_.ui_covering_bottom());
    }

    // The puppet's settings: its defaults, what the controls reach, the overrides on top.
    animated_ = puppet_.defaults();
    mapper_.resolve(controls_, animated_);
    overrides_.apply(dt, animated_);
    // Then, as Standard's renderer does: the joints at these settings, the hair swinging from them (its settings
    // replaced), and every part at the result.
    values_ = animated_;
    pose_.update_nodes(values_);
    physics_.step(pose_, values_, dt);
    pose_.update(values_);
    // The picture behind follows the head's turn and nod, as on Standard.
    backdrop_.update(dt, controls_.head_yaw, controls_.head_pitch);
    // The camera eases to the shot asked for (a fifth of a second to come most of the way), and settles there.
    const auto target = view_target();
    const auto now = view();
    if (now != target) {
        const float k = 1.0f - std::exp(-dt / 0.2f);
        std::array<float, 4> next{};
        bool close = true;
        for (int i = 0; i < 4; ++i) {
            next[i] = now[i] + (target[i] - now[i]) * k;
            close = close && std::fabs(target[i] - next[i]) < 0.5f;
        }
        view_now_ = close ? target : next;
    }
    update_regions();
}

bool Stage::set_shot(std::string_view name) {
    static constexpr std::string_view names[] = {"full", "upper", "bust"};   // as the "shot" command reads them
    const auto* found = std::find(std::begin(names), std::end(names), name);
    if (found == std::end(names)) return false;
    shot_ = static_cast<Shot>(found - std::begin(names));
    if (*shot_ == Shot::Full) view_now_.reset();   // the whole figure (or the platform's own view), as at the start
    else view_now_ = view_target();
    return true;
}

std::array<float, 4> Stage::view() const {
    if (view_now_) return *view_now_;
    return base_view_ ? *base_view_ : puppet_.bounds;
}

std::optional<std::array<float, 4>> Stage::head() const {
    const auto& b = puppet_.bounds;
    if (!(b[2] > b[0] && b[3] > b[1])) return std::nullopt;
    if (puppet_.face) {
        const auto& f = *puppet_.face;
        const float w = f[2] - f[0], h = f[3] - f[1];
        return std::array<float, 4>{f[0] - 0.5f * w, std::max(f[1] - 0.75f * h, b[1]), f[2] + 0.5f * w, f[3] + 0.1f * h};
    }
    const float size = (b[3] - b[1]) * 0.2f, cx = (b[0] + b[2]) * 0.5f;
    return std::array<float, 4>{cx - size * 0.55f, b[1], cx + size * 0.55f, b[1] + size};
}

std::array<float, 4> Stage::view_target() const {
    const std::array<float, 4> whole = base_view_ ? *base_view_ : puppet_.bounds;
    const auto h = head();
    if (!shot_ || *shot_ == Shot::Full || !h) return whole;
    const auto& head_box = *h;
    const auto& b = puppet_.bounds;
    const float w = head_box[2] - head_box[0], ht = head_box[3] - head_box[1];
    const float half = *shot_ == Shot::Upper ? 1.5f * w : 0.9f * w, below = *shot_ == Shot::Upper ? 2.6f * ht : 1.15f * ht;
    const float cx = (head_box[0] + head_box[2]) * 0.5f;
    const std::array<float, 4> view{std::max(cx - half, b[0]), std::max(head_box[1] - 0.08f * ht, b[1]),
                                    std::min(cx + half, b[2]), std::min(head_box[3] + below, b[3])};
    if (view[2] - view[0] < 1.0f || view[3] - view[1] < 1.0f) return whole;
    return view;
}

}  // namespace lite
