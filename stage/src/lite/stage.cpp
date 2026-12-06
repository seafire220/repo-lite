#include "lite/stage.hpp"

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
            break;
        }
        case Command::Kind::Undefine:
            if (!motion_.undefine(c.name, error)) emit("{\"event\":\"error\",\"message\":" + json::quote(error) + "}");
            break;
        case Command::Kind::Describe: break;   // the library's description: with the core's settings page, later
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
        case Command::Kind::Quit: quit_ = true; break;
    }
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

void Stage::tick(float dt) {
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
    if (auto started = motion_.apply(dt, controls_, behaviour_.state(), !options_.still))
        emit("{\"event\":\"gesture\",\"name\":" + json::quote(started->first) + ",\"cause\":\"" + started->second + "\"}");
    speech_.apply(dt, behaviour_.state() == State::Speaking, controls_);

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
}

}  // namespace lite
