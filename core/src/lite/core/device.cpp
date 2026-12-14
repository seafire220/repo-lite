#include "lite/core/device.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <set>
#include <tuple>
#if !defined(ESP_PLATFORM)
#include <unistd.h>
#endif

#include "lite/core/crypto.hpp"
#include "lite/core/files.hpp"
#include "lite/core/search.hpp"
#include "lite/core/speech_text.hpp"
#include "lite/core/temperament.hpp"
#include "lite/core/threads.hpp"
#include "lite/json.hpp"

namespace lite::core {

namespace {

struct Known {
    const char* name;
    const char* base_url;
    const char* secret;
};
// Standard's OpenAI-compatible services, so the owner only picks a name and pastes a key.
const Known kOpenAICompatible[] = {
    {"openai", "https://api.openai.com/v1", "openai"},
    {"groq", "https://api.groq.com/openai/v1", "groq"},
    {"openrouter", "https://openrouter.ai/api/v1", "openrouter"},
    {"gemini", "https://generativelanguage.googleapis.com/v1beta/openai", "openai_compatible"},
    {"custom", "", "openai_compatible"},
};
const Known* known(std::string_view name) {
    for (const auto& k : kOpenAICompatible)
        if (name == k.name) return &k;
    return nullptr;
}

struct LocalServer {
    const char* kind;
    int port;
    const char* path;
};
const LocalServer kLocalServers[] = {{"ollama", 11434, ""},  {"lmstudio", 1234, "/v1"}, {"llamacpp", 8080, "/v1"},
                                     {"vllm", 8000, "/v1"},   {"koboldcpp", 5001, "/v1"}, {"textgen", 5000, "/v1"},
                                     {"jan", 1337, "/v1"},    {"gpt4all", 4891, "/v1"}, {"openai", 0, "/v1"}};
constexpr int kLocalContext = 8192;
constexpr double kLocalPatience = 120.0;

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const json::Value& str_or_empty(const json::Value& v) {
    static const json::Value empty = json::Value::make_string("");
    return v.is_string() ? v : empty;
}

}  // namespace

bool local_address(std::string_view address, std::string_view kind, std::string& out, std::string& why) {
    const LocalServer* info = &kLocalServers[8];
    for (const auto& s : kLocalServers)
        if (kind == s.kind) info = &s;
    std::string text = py_strip(address);
    if (text.empty()) return why = "type the address of the computer the model runs on", false;
    const std::string low = lower(text);
    if (low.rfind("http://", 0) != 0 && low.rfind("https://", 0) != 0) text = "http://" + text;
    const size_t scheme_end = text.find("://");
    const std::string scheme = lower(text.substr(0, scheme_end));
    std::string rest = text.substr(scheme_end + 3);
    const size_t slash = rest.find('/');
    std::string hostport = rest.substr(0, slash), path = slash == std::string::npos ? "" : rest.substr(slash);
    if (const size_t q = path.find_first_of("?#"); q != std::string::npos) path.resize(q);
    if (const size_t at = hostport.rfind('@'); at != std::string::npos) hostport = hostport.substr(at + 1);
    std::string host;
    int port = 0;
    if (!hostport.empty() && hostport[0] == '[') {
        const size_t close = hostport.find(']');
        if (close == std::string::npos) return why = "that does not look like a computer's address: " + std::string(address), false;
        host = hostport.substr(1, close - 1);
        if (close + 1 < hostport.size() && hostport[close + 1] == ':') port = std::atoi(hostport.c_str() + close + 2);
    } else {
        const size_t colon = hostport.rfind(':');
        host = lower(hostport.substr(0, colon));
        if (colon != std::string::npos) {
            const std::string p = hostport.substr(colon + 1);
            if (p.empty() || p.find_first_not_of("0123456789") != std::string::npos || p.size() > 5)
                return why = "that does not look like a computer's address: " + std::string(address), false;
            port = std::atoi(p.c_str());
        }
    }
    if (host.empty() || port > 65535) return why = "that does not look like a computer's address: " + std::string(address), false;
    if (!port) port = info->port ? info->port : scheme == "https" ? 443 : 80;
    while (!path.empty() && path.back() == '/') path.pop_back();
    if (kind == "ollama") {
        for (const char* tail : {"/v1", "/api"})
            if (path.size() >= 3 && path.substr(path.size() - std::string_view(tail).size()) == tail) path.resize(path.size() - std::string_view(tail).size());
    } else if (path.empty()) {
        path = info->path;
    }
    const std::string shown = host.find(':') != std::string::npos ? "[" + host + "]" : host;
    out = scheme + "://" + shown + ":" + std::to_string(port) + path;
    return true;
}

Device::Device(Parts parts)
    : settings(files::join(parts.data, "settings")),
      characters(files::join(parts.data, "characters")),
      p_(std::move(parts)),
      motions_(files::join(files::join(p_.data, "settings"), "custom-motions.json")) {
    files::make_dirs(files::join(p_.data, "memory"));
    set_custom_gestures(motions_.words());   // the gestures added here, for the language model
    places_ = std::make_unique<weather::Places>(p_.places);
    weather_ = std::make_unique<weather::Weather>(p_.data, *p_.net, [this](const std::string& name) { return secrets().get(name); },
                                                  p_.zones, p_.version);
    // The pictures over the character, when the fonts and the stage's shelf are there.
    if (p_.shelf && p_.stage && fonts_.regular.load(p_.font) && fonts_.bold.load(p_.font_bold))
        overlays_ = std::make_unique<overlays::Manager>(
            fonts_, *p_.shelf, [this](const std::string& line) { return p_.stage->send(line); },
            [this] {
                const auto [w, h] = p_.stage->screen();
                return overlays::Screen{w, h};
            });
    backgrounds_ = std::make_unique<backgrounds::Store>(files::join(p_.data, "backgrounds"),
                                                        p_.card.empty() ? std::string() : files::join(p_.card, "backgrounds"));
    updates_ = std::make_unique<updates::Updates>(files::join(p_.data, "updates"), p_.version, p_.update_address,
                                                  p_.update_key, p_.net, p_.installer);
    applied_ = settings.get();
}

Device::~Device() {
    stopping_ = true;
    stop_hold();
    {
        std::lock_guard lock(update_mutex_);
        update_stop_ = true;
    }
    update_cv_.notify_all();
    if (update_thread_.joinable()) update_thread_.join();
    {
        std::lock_guard lock(network_mutex_);
        network_stop_ = true;
    }
    network_cv_.notify_all();
    if (network_thread_.joinable()) network_thread_.join();
    {
        std::lock_guard lock(work_mutex_);
        closing_ = true;
    }
    work_cv_.notify_all();
    {
        std::lock_guard lock(day_mutex_);   // (so no thread misses the news between looking and waiting)
    }
    day_cv_.notify_all();
    ring_cv_.notify_all();
    interrupt();
    if (worker_.joinable()) worker_.join();
    if (day_thread_.joinable()) day_thread_.join();
    if (ring_thread_.joinable()) ring_thread_.join();
    std::shared_ptr<Talk> going;
    {
        std::lock_guard lock(mutex_);
        going = std::move(talk_);
    }
}

Device::Talk::~Talk() {
    // The listener goes first, so nothing more is asked of the conversation; then the conversation (its reply ends,
    // and its last events reach no listener); then the voice and the model it used.
    if (conversation) conversation->interrupt();
    std::unique_ptr<Listener> going;
    {
        std::lock_guard lock(listener_mutex);
        going = std::move(listener);
    }
    going.reset();
    conversation.reset();
    voice.reset();
    llm.reset();
}

double Device::now() const { return clock ? clock() : static_cast<double>(std::time(nullptr)); }

namespace {
// Seconds on a clock that only goes forward, for how long something has waited: the time of day counts whole seconds,
// and the board's jumps when it is first set from the internet.
double steady_now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

void Device::emit(std::string_view kind, const std::string& data) {
    if (on_event) on_event(kind, data);
}

std::string Device::active_id() {
    const json::Value s = settings.get();
    const auto ids = characters.ids();
    const std::string chosen = str_or_empty(s["active_character"]).string();
    if (std::find(ids.begin(), ids.end(), chosen) != ids.end()) return chosen;
    return ids.empty() ? "" : ids.front();
}

bool Device::activate(const std::string& id, std::string& why) {
    const auto ids = characters.ids();
    if (std::find(ids.begin(), ids.end(), id) == ids.end()) return why = "no such character", false;
    interrupt();
    json::Value change = json::Value::make_object(), merged;
    change.set("active_character", json::Value::make_string(id));
    if (!settings.update(change, merged, why)) return false;
    changed();
    return true;
}

CharacterMemory& Device::memory(const std::string& id) {
    std::lock_guard lock(mutex_);
    auto& m = memories_[id];
    if (!m) {
        m = std::make_unique<CharacterMemory>(files::join(files::join(p_.data, "memory"), id.empty() ? "_none" : id));
        m->clock = [this] { return now(); };
    }
    return *m;
}

std::unique_ptr<LanguageModel> Device::build_llm(std::string& why, bool for_memory) {
    const json::Value s = settings.get();
    const json::Value& llm = s["llm"];
    const std::string provider = str_or_empty(llm["provider"]).string();
    const std::string model = str_or_empty(llm["model"]).string();
    double temperature = llm["temperature"].number(0.8);
    int max_tokens = static_cast<int>(llm["max_tokens"].number(400));
    if (for_memory) {   // careful note-taking, not lively talk: a low temperature, and room for a full answer
        temperature = std::min(temperature, kMemoryTemperature);
        max_tokens = std::max(max_tokens, kMemoryMaxTokens);
    }
    if (provider == "anthropic")
        return std::make_unique<Anthropic>(secrets().get("anthropic"), model, max_tokens,
                                           str_or_empty(llm["effort"]).string().empty() ? "low" : llm["effort"].string(),
                                           s["conversation"]["web_search"].boolean(true));
    if (provider == "selfhosted") {
        const std::string kind = str_or_empty(llm["server"]).string().empty() ? "ollama" : llm["server"].string();
        std::string base;
        if (!local_address(str_or_empty(llm["base_url"]).string(), kind, base, why)) return nullptr;
        // Ollama's own API is Standard's; Lite speaks to Ollama's OpenAI-compatible one, beside it.
        if (kind == "ollama") base += "/v1";
        auto m = std::make_unique<OpenAICompatible>(base, secrets().get("local_llm"), model, static_cast<float>(temperature),
                                                    max_tokens, "The model on your computer");
        const int context = static_cast<int>(llm["context"].number(0));
        m->set_context(context > 0 ? context : kLocalContext);
        m->set_patience(kLocalPatience);
        if (model.empty()) return why = "no model is chosen: press List models, or on that computer run: ollama pull <model>", nullptr;
        return m;
    }
    if (const Known* k = known(provider)) {
        const std::string base = str_or_empty(llm["base_url"]).string().empty() ? k->base_url : llm["base_url"].string();
        auto m = std::make_unique<OpenAICompatible>(base, secrets().get(k->secret), model, static_cast<float>(temperature), max_tokens);
        if (llm["context"].number(0) > 0) m->set_context(static_cast<int>(llm["context"].number()));
        return m;
    }
    why = "no language model is chosen yet";
    return nullptr;
}

std::unique_ptr<Voice> Device::build_voice(std::string& why, const std::string& voice, const std::string& provider) {
    const json::Value s = settings.get();
    const json::Value& tts = s["tts"];
    const std::string default_provider = str_or_empty(tts["provider"]).string();
    const std::string active = provider.empty() ? default_provider : provider;
    const bool same = active == default_provider;
    const std::string chosen = !voice.empty() ? voice : same ? str_or_empty(tts["voice"]).string() : "";
    std::string model = same ? str_or_empty(tts["model"]).string() : "";
    static const std::pair<const char*, const char*> kKeys[] = {
        {"elevenlabs", "elevenlabs"}, {"cartesia", "cartesia"}, {"fishaudio", "fishaudio"}, {"inworld", "inworld"},
        {"minimax", "minimax"},       {"deepgram", "deepgram"}, {"google", "google_tts"}};
    for (const auto& [name, secret] : kKeys)
        if (active == name) return make_voice(active, secrets().get(secret), chosen, model);
    if (const Known* k = known(active)) {
        const std::string base = (same ? str_or_empty(tts["base_url"]).string() : "").empty() ? k->base_url : tts["base_url"].string();
        if (model.empty() && active == "openai" && !same) model = "gpt-4o-mini-tts";
        return make_voice(active, secrets().get(k->secret), chosen, model, base);
    }
    if (active == "local") {
        // The board's own voice, at the settings' speed (Standard's LocalTTS: 1 when none is set).
        std::string problem;
        if (!pico_.open(p_.card + "/voice", problem)) return why = "the board's own voice could not be loaded: " + problem, nullptr;
        const double speed = tts["speed"].is_number() && tts["speed"].number() != 0 ? tts["speed"].number() : 1.0;
        return make_pico_voice(pico_, speed);
    }
    why = "no voice service is chosen yet";
    return nullptr;
}

Listener::Recognise Device::recogniser() {
    return [this](std::span<const int16_t> pcm, std::string& words, const std::atomic<bool>& stop) -> Outcome {
        const json::Value stt = settings.get()["stt"];
        const std::string provider = str_or_empty(stt["provider"]).string();
        if (provider == "local" || provider.empty()) {
            if (!p_.board || !p_.board->is_open()) return {false, "the board's listening model is not loaded", false};
            std::string why;
            if (!p_.board->transcribe(pcm, words, why)) return {false, why, false};
            return {};
        }
        const Known* k = known(provider);
        if (!k) return {false, "no speech recognition is chosen yet", false};
        auto t = make_transcriber(provider, secrets().get(k->secret), str_or_empty(stt["model"]).string(),
                                  str_or_empty(stt["base_url"]).string(), str_or_empty(stt["language"]).string());
        if (!t) return {false, "no speech recognition is chosen yet", false};
        Request request;
        Outcome why;
        if (!t->request(pcm, Listener::rate, request, why)) return why;
        std::string body;
        const Answer a = fetch(*p_.net, request, body, stop);
        if (a.status == 0) return {false, "speech recognition could not be reached (" + a.error + ")", true};
        return t->read(a.status, body, words);
    };
}

Outcome Device::test(std::string_view which, std::string& message) {
    std::string why;
    if (which == "llm") {
        auto llm = build_llm(why);
        if (!llm) return {false, why, false};
        std::string reply;
        const Outcome o = stream_reply(*p_.net, *llm, "Reply with the single word: ready", {{"user", "Are you there?"}},
                                       [&](std::string_view piece) { reply += piece; }, stopping_);
        if (!o.ok) return o;
        std::u32string shown = to_u32(py_strip(reply));
        if (shown.size() > 60) shown.resize(60);
        message = "replied: " + to_utf8(shown);
        return {};
    }
    if (which == "tts") {
        auto voice = build_voice(why);
        if (!voice) return {false, why, false};
        size_t samples = 0;
        const Outcome o = stream_voice(*p_.net, *voice, "Testing.", [&](std::span<const int16_t> pcm) { samples += pcm.size(); },
                                       stopping_);
        if (!o.ok) return o;
        char text[64];
        std::snprintf(text, sizeof text, "spoke %.1f seconds of audio", static_cast<double>(samples) / Voice::rate);
        message = text;
        return {};
    }
    if (which == "stt") {
        const std::vector<int16_t> silence(Listener::rate, 0);
        std::string words;
        const Outcome o = recogniser()(silence, words, stopping_);
        if (!o.ok) return o;
        const std::string provider = str_or_empty(settings.get()["stt"]["provider"]).string();
        message = provider == "local" || provider.empty() ? "the on-device model loaded and ran" : "accepted a test recording";
        return {};
    }
    return {false, "unknown test: " + std::string(which), false};
}

Outcome Device::models(std::vector<std::string>& names) {
    names.clear();
    std::string why;
    auto llm = build_llm(why);
    if (!llm) return {false, why, false};
    Request request;
    if (!llm->models_request(request)) return {false, llm->service() + " has no list of models: type the model's name", false};
    std::string body;
    const Answer a = fetch(*p_.net, request, body, stopping_);
    if (a.status == 0) return llm->unreachable(a.error);
    if (a.status != 200) return llm->refused(a.status, body);
    if (!llm->read_models(body, names)) return {false, llm->service() + " sent a list of models this device cannot read", false};
    return {};
}

Outcome Device::voices(const std::string& provider, std::vector<VoiceChoice>& found) {
    found.clear();
    std::string why;
    auto voice = build_voice(why, "", provider);
    if (!voice) return {false, why, false};
    const auto requests = voice->voice_list_requests();
    if (requests.empty()) return {false, "this voice service has no voice list", false};
    std::vector<std::string> replies;
    for (const auto& request : requests) {
        std::string body;
        const Answer a = fetch(*p_.net, request, body, stopping_);
        if (a.status == 0) return {false, voice->service() + " could not be reached (" + a.error + ")", true};
        if (a.status != 200) return status_error(voice->service(), a.status, body);
        replies.push_back(std::move(body));
    }
    found = voice->voice_list(replies);
    return {};
}

Outcome Device::clone_voice(const cloning::Service& service, std::string_view name, std::string_view sample,
                            std::string_view language, std::string& voice_id) {
    const auto send = [this](const Request& request, std::string& body) { return fetch(*p_.net, request, body, stopping_); };
    return cloning::clone_voice(service, secrets().get(service.secret), name, sample, language, send, voice_id);
}

std::shared_ptr<Device::Talk> Device::current() {
    std::lock_guard lock(mutex_);
    return talk_;
}

std::shared_ptr<Device::Talk> Device::talk(std::string& why) {
    std::lock_guard lock(mutex_);
    if (talk_) return talk_;
    if (!why_not_.empty()) return why = why_not_, nullptr;
    const std::string id = active_id();
    if (id.empty()) return why = "no character is installed yet", nullptr;
    const json::Value mine = characters.device_settings(id);
    const json::Value s = settings.get();
    auto t = std::make_shared<Talk>();
    t->llm = build_llm(why);
    if (t->llm) t->voice = build_voice(why, str_or_empty(mine["voice"]).string(), str_or_empty(mine["voice_provider"]).string());
    if (!t->llm || !t->voice) {
        why_not_ = why;
        return nullptr;
    }
    if (p_.speaker) p_.speaker->volume = static_cast<float>(s["volume"].number(0.8));
    uint8_t seed[8];   // from the board's random generator (std::random_device has none to use there)
    crypto::random_bytes(seed);
    uint64_t seed_value = 0;
    for (uint8_t b : seed) seed_value = seed_value << 8 | b;
    auto& m = memories_[id];
    if (!m) {
        m = std::make_unique<CharacterMemory>(files::join(files::join(p_.data, "memory"), id));
        m->clock = [this] { return now(); };
    }
    t->conversation = std::make_unique<Conversation>(
        Conversation::Services{p_.net, t->llm.get(), t->voice.get(), p_.speaker, p_.stage, m.get()}, characters.persona(id),
        seed_value);
    Conversation& c = *t->conversation;
    c.history_turns = static_cast<int>(s["conversation"]["history_turns"].number(12));
    if (!s["conversation"]["gestures"].boolean(true)) c.gestures = std::vector<std::string>{};
    c.family_safe = s["family_safe"]["on"].boolean(false);
    // A reserved character's words call for fewer gestures; an expressive one's for more.
    c.expressiveness = static_cast<float>(temperament::for_stage(characters.device_settings(id)["temperament"]).second);
    Talk* self = t.get();
    c.on_event = [this, self](std::string_view kind, const std::string& data) { conversation_event(self, kind, data); };
    c.on_caption = [this](const std::string& text) { caption(text); };
    c.on_action = [this](const Action& a) { action(a); };
    c.today = [this] { return today_text(now()); };
    if (s["conversation"]["web_search"].boolean(true) && str_or_empty(s["llm"]["provider"]).string() != "anthropic" &&
        !secrets().get("search").empty()) {
        c.search = [this](const std::string& query, std::vector<SearchResult>& found, const std::atomic<bool>& stop) {
            return tavily_search(*p_.net, secrets().get("search"), query, found, stop);
        };
    }
    if (clock) c.now = [this] {
        const std::time_t when = static_cast<std::time_t>(now());
        std::tm tm{};
        localtime_r(&when, &tm);
        return tm;
    };
    // Listening: the board's own model, or a service.
    const json::Value l = s["listening"];
    ListeningSettings ls;
    ls.mode = str_or_empty(l["mode"]).string().empty() ? "auto" : l["mode"].string();
    ls.end_silence = l["end_silence"].number(0.8);
    ls.max_turn = l["max_turn"].number(30.0);
    ls.voice_interrupt = l["voice_interrupt"].boolean(false);
    t->listener = std::make_unique<Listener>(c, *p_.stage, recogniser(), ls);
    t->listener->on_event = [this](std::string_view kind, const std::string& data) {
        emit(kind, data);
        if (kind == "state") clock_step(now());   // the clock goes while someone talks to the character, and comes back
    };
    t->listener->notice = [this] {
        if (p_.speaker) p_.speaker->play(tone(), 24000);
    };
    if (clock) t->listener->clock = [this] { return now(); };
    t->listener->set_muted(s["microphone"]["muted"].boolean(false));
    t->listener->on_presence = [this] { someone_near(); };
    t->listener->set_presence(day::truthy(s["speak_first"].find("on"), false));
    t->listener->on_wake = [this] { activity(); };   // someone is there: a sleeping screen wakes
    t->listener->set_wake(wake_spotter());
    talk_ = t;
    return t;
}

// ----- gestures changed or added on the device (Standard's use_custom_motions), and what the character is doing

void Device::use_custom_motions() {
    set_custom_gestures(motions_.words());
    if (!p_.stage) return;
    const json::Value all = motions_.all();
    for (const auto& [name, entry] : all.members()) p_.stage->define(name, entry);
}

std::string Device::stage_key(const std::string& id) {
    return id + "|" + characters.stamp(id, "visual/lite.lpup") + "|" + std::to_string(shown_again_.load());
}

json::Value Device::movement_map(const std::string& id, bool with_owners) {
    json::Value out = json::Value::make_object(), own;
    std::string text;
    if (characters.read(id, "visual/puppet.map.json", text) && json::parse(text, own) && own.is_object())
        for (const auto& [control, spec] : own.members()) out.set(control, spec);
    if (with_owners) {
        const json::Value saved = characters.device_settings(id)["controls"];
        if (saved.is_object())
            for (const auto& [control, spec] : saved.members()) out.set(control, spec);
    }
    return out;
}

void Device::show_again() { ++shown_again_; }

std::string Device::shot(const std::string& id) {
    const json::Value saved = id.empty() ? json::Value() : characters.device_settings(id)["shot"];
    if (saved.is_string() && std::find(kShots.begin(), kShots.end(), saved.string()) != kShots.end()) return saved.string();
    return "full";
}

void Device::use_character_motion(std::string id) {
    if (id.empty()) id = active_id();
    const json::Value saved = id.empty() ? json::Value::make_object() : characters.device_settings(id);
    const auto [energy, expressiveness] = temperament::for_stage(saved["temperament"]);
    std::set<std::string> off;
    for (const auto& g : saved["gestures_off"].items()) {
        if (off.size() >= 100) break;
        if (g.is_string()) off.insert(g.string().substr(0, 60));
    }
    if (p_.stage) {
        p_.stage->temperament(energy, expressiveness);
        p_.stage->gestures_off(off);
    }
    if (const auto t = current(); t && t->conversation) t->conversation->expressiveness = static_cast<float>(expressiveness);
}

void Device::tell_the_time(double t) {
    if (!p_.stage) return;
    const std::time_t when = static_cast<std::time_t>(t);
    std::tm local{};
    localtime_r(&when, &local);
    p_.stage->clock(local.tm_hour + local.tm_min / 60.0 + local.tm_sec / 3600.0);
}

json::Value Device::animation() {
    std::lock_guard lock(animation_mutex_);
    json::Value out = json::Value::make_object();
    out.set("status", animation_status_.is_null() ? json::Value::make_object() : animation_status_);
    json::Value log = json::Value::make_array();
    for (const auto& g : gesture_log_) log.push(g);
    out.set("log", std::move(log));
    return out;
}

// ----- the wake word (Standard's wake_words, wake_listener, _build_wake)

std::vector<std::string> Device::wake_words() {
    const json::Value w = settings.get()["wake_word"];
    const std::string id = active_id();
    if (!w["on"].boolean(false) || id.empty()) return {};
    json::Value m;
    characters.manifest(id, m);
    return wakeword::phrases(str_or_empty(m["name"]).string(), str_or_empty(w["phrase"]).string());
}

std::shared_ptr<wakeword::Spotter> Device::wake_spotter() {
    const std::vector<std::string> words = wake_words();
    const std::string sensitivity = str_or_empty(settings.get()["wake_word"]["sensitivity"]).string();
    std::string key = (p_.board && p_.board->is_open() ? "model|" : "none|") + sensitivity;
    for (const std::string& w : words) key += "|" + w;
    std::shared_ptr<wakeword::Spotter> made;
    {
        std::lock_guard lock(wake_mutex_);
        if (key == wake_key_) return words.empty() ? nullptr : wake_;
        wake_key_ = key;
        wake_.reset();
        if (words.empty()) return nullptr;
        made = wake_ = std::make_shared<wakeword::Spotter>(p_.board, words, sensitivity.empty() ? "normal" : sensitivity);
    }
    if (made->ready()) {
        std::string listed;
        for (const std::string& w : made->words()) listed += (listed.empty() ? "" : ", ") + wakeword::title(w);
        emit("device", "{\"wake_word\":" + json::quote("listening for " + listed) + "}");
    } else {
        emit("error", "{\"message\":" + json::quote("the wake word cannot listen: " + made->error()) + "}");
    }
    return made;
}

json::Value Device::wake_status() {
    json::Value v = json::Value::make_object();
    json::Value words = json::Value::make_array();
    for (const std::string& w : wake_words()) words.push(json::Value::make_string(wakeword::title(w)));
    const bool on = !words.items().empty();
    const auto spotter = on ? wake_spotter() : nullptr;
    v.set("words", std::move(words));
    v.set("ready", json::Value::make_bool(spotter && spotter->ready()));
    v.set("error", json::Value::make_string(spotter ? spotter->error() : ""));
    return v;
}

void Device::conversation_event(Talk* from, std::string_view kind, const std::string& data) {
    {
        std::lock_guard lock(from->listener_mutex);
        if (from->listener) from->listener->conversation_event(kind);
    }
    if (kind == "heard" || kind == "saying") activity();
    if (kind == "heard") stop_ringing("answered");   // they spoke to it: the alarm has done its job
    emit(kind, data);
    if (kind == "heard") {
        // What it heard, at the top of the screen, if the owner wants it; the clock makes room for it.
        const json::Value s = settings.get();
        json::Value d;
        if (overlays_ && s["captions"]["on"].boolean(false) && s["captions"]["heard"].boolean(false) && json::parse(data, d) &&
            d["text"].is_string() && !d["text"].string().empty())
            overlays_->heard(d["text"].string());
        clock_step(now());
    }
    if (kind == "replied") {
        if (overlays_) overlays_->caption_done();
        keep_memory();
    }
}

bool Device::say(std::string_view text, std::string& why) {
    const auto t = talk(why);
    if (!t) {
        emit("error", "{\"message\":" + json::quote(why) + "}");
        return false;
    }
    if (py_strip(text).empty()) return why = "nothing to say", false;
    t->listener->say(text);
    return true;
}

void Device::interrupt() {
    if (const auto t = current()) t->conversation->interrupt();
}

void Device::button() {
    activity();   // someone is there
    if (stop_ringing()) {
        // An alarm was ringing: it stops, and the character listens (to "five more minutes", say).
        emit("button", "{\"did\":\"alarm stopped\"}");
        const json::Value s = settings.get();
        const auto t = current();
        if (t && str_or_empty(s["listening"]["mode"]).string() != "push" && !s["microphone"]["muted"].boolean(false))
            t->listener->listen_for_answer(ring_timing.answer);
        return;
    }
    std::string why;
    const auto t = talk(why);
    if (!t) {
        emit("error", "{\"message\":" + json::quote(why) + "}");
        return;
    }
    t->listener->button();
}

void Device::frame(std::span<const int16_t> samples) {
    std::string why;
    if (const auto t = talk(why)) t->listener->frame(samples);
}

void Device::changed() {
    settings_changed();
    std::shared_ptr<Talk> going;
    {
        std::lock_guard lock(mutex_);
        going = std::move(talk_);
        talk_.reset();
        why_not_.clear();
        memory_retry_ = 0;   // the owner may have put right what failed
    }
    if (going) going->conversation->interrupt();
    // Let go of it here, or wherever the last one using it lets go.
}

bool Device::busy() {
    const auto t = current();
    return t && t->conversation->busy();
}

std::string Device::state() {
    if (const auto t = current()) return t->listener->state();
    return "idle";
}

void Device::keep_memory(const std::string& id, bool wait_for_it) {
    if (wait_for_it) {
        std::unique_lock lock(work_mutex_);
        work_cv_.wait(lock, [&] { return !working_; });
        working_ = true;
        lock.unlock();
        while (!memory_work(id) && !stopping_) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        lock.lock();
        working_ = false;
        work_cv_.notify_all();
        return;
    }
    {
        std::lock_guard lock(work_mutex_);
        if (closing_) return;
        if (std::find(wanted_.begin(), wanted_.end(), id) == wanted_.end()) wanted_.push_back(id);
        if (!worker_.joinable()) worker_ = start_thread("memory", kReplyStack, [this] { memory_loop(); });
    }
    work_cv_.notify_all();
}

void Device::memory_loop() {
    using std::chrono::steady_clock;
    constexpr auto kWatch = std::chrono::seconds(60);   // Standard's memory_watch
    auto watch = steady_clock::now() + kWatch;
    std::unique_lock lock(work_mutex_);
    while (true) {
        work_cv_.wait_until(lock, watch, [&] { return closing_ || weather_wanted_ || (!working_ && !wanted_.empty()); });
        if (closing_) break;
        if (weather_wanted_) {   // the forecast, asked for in the background (a reply is told the weather)
            weather_wanted_ = false;
            lock.unlock();
            weather_->refresh(settings.get(), timezone(), now(), stopping_);
            lock.lock();
            continue;
        }
        if (working_) {   // work asked for by someone waiting on it: after that
            work_cv_.wait(lock, [&] { return closing_ || !working_; });
            continue;
        }
        std::vector<std::string> ids;
        if (!wanted_.empty()) {
            ids.swap(wanted_);
        } else if (steady_clock::now() >= watch) {
            watch = steady_clock::now() + kWatch;
            lock.unlock();
            ids = characters.ids();
            lock.lock();
        } else {
            continue;
        }
        working_ = true;
        lock.unlock();
        std::vector<std::string> later;
        for (const auto& id : ids)
            if (!memory_work(id)) later.push_back(id);
        lock.lock();
        working_ = false;
        for (const auto& id : later)
            if (std::find(wanted_.begin(), wanted_.end(), id) == wanted_.end()) wanted_.push_back(id);
        work_cv_.notify_all();
        // Never while the character talks: look again in a moment.
        if (!later.empty()) work_cv_.wait_for(lock, std::chrono::milliseconds(500), [&] { return closing_; });
    }
}

bool Device::memory_work(const std::string& wanted) {
    const json::Value s = settings.get();
    if (!s["conversation"]["memory"].boolean(true)) return true;
    if (busy()) return false;
    {
        std::lock_guard lock(mutex_);
        if (now() < memory_retry_) return true;
    }
    const std::string id = wanted.empty() ? active_id() : wanted;
    if (id.empty()) return true;
    CharacterMemory& mem = memory(id);
    mem.close_stale(now());   // needs no model: a conversation ends on time even without one
    const int keep = static_cast<int>(s["conversation"]["history_turns"].number(12));
    if (!mem.needs_work(now(), keep)) return true;
    std::string why;
    auto llm = build_llm(why, true);
    if (!llm) return true;   // no model chosen: nothing can be done (the page says so when it is talked to)
    json::Value m;
    characters.manifest(id, m);
    const std::string name = str_or_empty(m["name"]).string();
    const std::string persona = split_persona(characters.persona(id)).first;
    const std::string rules = s["family_safe"]["on"].boolean(false) ? kFamilyMemoryRule : "";
    const auto done = mem.process(
        [&](const std::string& system, const std::string& prompt, std::string& answer) {
            answer.clear();
            return stream_reply(*p_.net, *llm, system, {{"user", prompt}}, [&](std::string_view piece) { answer += piece; },
                                stopping_);
        },
        now(), name, persona, 3, keep, rules);
    if (!done.outcome.ok) {
        {
            std::lock_guard lock(mutex_);
            memory_retry_ = now() + kMemoryRetry;
        }
        emit("error", "{\"message\":" + json::quote("the memory was not brought up to date: " + done.outcome.message) + "}");
    } else if (done.summed || !done.diary.empty()) {
        emit("memory", "{\"summed\":" + std::to_string(done.summed) + ",\"memories\":" + std::to_string(done.memories) +
                           ",\"diary\":" + (done.diary.empty() ? std::string("null") : json::quote(done.diary)) +
                           ",\"character\":" + json::quote(id) + "}");
    }
    return true;
}

void Device::wait() {
    if (const auto t = current()) {
        t->conversation->wait();
        t->listener->wait_heard();
        t->conversation->wait();   // what was heard may have started a reply
    }
    {
        std::unique_lock lock(work_mutex_);
        work_cv_.wait(lock, [&] { return closing_ || (wanted_.empty() && !working_); });
    }
    std::unique_lock lock(day_mutex_);
    ring_cv_.wait(lock, [&] { return stopping_ || (ring_queue_.empty() && !ring_running_ && !greet_wanted_ && !greeting_); });
}

void Device::start() {
    restore_timers();
    keep_memory();
    {
        std::lock_guard lock(screen_mutex_);
        last_activity_ = now();
    }
    if (overlays_ && settings.get()["microphone"]["muted"].boolean(false)) overlays_->microphone(true);
    show_background(true);
    updates_->started(now());   // an update that did not start properly is reported as such
    {
        std::lock_guard lock(update_mutex_);
        if (p_.installer && !update_thread_.joinable())
            update_thread_ = start_thread("updates", kNetStack, [this] { update_loop(); });
    }
    std::lock_guard lock(day_mutex_);
    if (!day_thread_.joinable()) day_thread_ = start_thread("day", kNetStack, [this] { day_loop(); });
}

// ----- software updates (Standard's device.py: install_update, update_step and update_watch)

std::string Device::updating() {
    const int u = updating_.load();
    return u == 1 ? "downloading" : u == 2 ? "installing" : "";
}

void Device::restart_soon() {
    {
        std::lock_guard lock(update_mutex_);
        restart_due_ = steady_now() + button_timing.restart_after;
        update_poked_ = true;   // (the updates' thread works out again how long to wait)
    }
    update_cv_.notify_all();
}

bool Device::install_update(std::string& why) {
    int idle = 0;
    if (!updating_.compare_exchange_strong(idle, 1)) {
        why = "an update is already under way";
        return false;
    }
    struct Done {
        std::atomic<int>& u;
        ~Done() { u = 0; }
    } done{updating_};
    auto failed = [&](const std::string& message) {
        why = message;
        emit("error", "{\"message\":" + json::quote("update: " + message) + "}");
        return false;
    };
    json::Value status = updates_->status();
    if (status["ready"].is_null()) {
        json::Value found = status["found"];
        if (found.is_null()) {
            if (!updates_->check(now(), found, why, stopping_)) return failed(why);
            if (found.is_null()) return failed("there is no newer version");
        }
        emit("update", "{\"did\":\"downloading\",\"version\":" + json::quote(found["version"].string()) + "}");
        updates::Checked checked;
        if (!updates_->download(found, stopping_, checked, why)) return failed(why);
        status = updates_->status();
    }
    updating_ = 2;
    const std::string version = status["ready"]["version"].string();
    emit("update", "{\"did\":\"installing\",\"version\":" + json::quote(version) + ",\"kind\":\"software\"}");
    show_card(cards::message_card("Updating", "Installing version " + version + "…"));
    std::string installed;
    if (!updates_->install(now(), installed, why)) {
        hide_card();
        return failed(why);
    }
    restart_soon();   // on the new version
    return true;
}

void Device::request_install() {
    {
        std::lock_guard lock(update_mutex_);
        install_wanted_ = true;
    }
    update_cv_.notify_all();
}

bool Device::go_back(std::string& why) {
    if (updating_.load() != 0) {
        why = "an update is under way; try again once it has finished";
        return false;
    }
    if (!updates_->go_back(now(), why)) return false;
    show_card(cards::message_card("Updating", "Going back to the previous version…"));
    restart_soon();
    return true;
}

std::string Device::update_step(double t) {
    const json::Value opts = settings.get()["updates"];
    const json::Value status = updates_->status();
    if (!opts["check"].boolean(true) || !status["online"].boolean(false) || updating_.load() != 0) return "";
    if (t < 1.6e9) return "";   // the board's clock is not set yet (it is, from the internet, once on Wi-Fi)
    std::string why;
    json::Value found = status["found"];
    if (t - status["checked"].number(0) >= updates::kCheckEvery) {
        if (!updates_->check(t, found, why, stopping_)) {
            emit("error", "{\"message\":" + json::quote("update: " + why) + "}");
            return "";
        }
        if (!found.is_null()) emit("update", "{\"did\":\"found\",\"version\":" + json::quote(found["version"].string()) + "}");
    }
    if (!opts["auto_install"].boolean(true) || (found.is_null() && status["ready"].is_null())) return found.is_null() ? "" : "found";
    // Unlike Standard, a version that did not start properly is not installed again by itself each night (the owner
    // can still install it from the page).
    const json::Value& waiting = status["ready"].is_null() ? found : status["ready"];
    const bool failed_before = status["installer"]["state"].string() == "rolled back" &&
                               status["installer"]["version"].string() == waiting["version"].string();
    bool quiet;
    {
        std::lock_guard lock(screen_mutex_);
        quiet = t - last_activity_ > 30 * 60;
    }
    quiet = quiet && state() == "idle" && !busy();
    if (day::within_hours(t, 2, 5) && quiet && !failed_before) return install_update(why) ? "installing" : "";
    if (!found.is_null() && status["ready"].is_null()) {
        updating_ = 1;
        updates::Checked checked;
        const bool ok = updates_->download(found, stopping_, checked, why);
        updating_ = 0;
        if (!ok) {
            emit("error", "{\"message\":" + json::quote("update: " + why) + "}");
            return "";
        }
        return "downloaded";
    }
    return "waiting";
}

void Device::update_loop() {
    // A new version is kept once it has run a while (until then, the board would go back to the one before at its
    // next start); the first look comes later, at a different time on each device, so devices sold together do not
    // all ask at once.
    uint8_t r[2];
    crypto::random_bytes(r);
    const double started = steady_now();
    const double keep_at = started + update_timing.healthy;
    double look_at = started + update_timing.first + update_timing.spread * ((r[0] << 8 | r[1]) / 65535.0);
    bool kept = false;
    for (;;) {
        bool install = false, restart_now = false;
        {
            std::unique_lock lock(update_mutex_);
            double due = kept ? look_at : std::min(keep_at, look_at);
            if (restart_due_ > 0) due = std::min(due, restart_due_);
            update_cv_.wait_for(lock, std::chrono::duration<double>(std::clamp(due - steady_now(), 0.0, 3600.0)),
                                [&] { return update_stop_ || install_wanted_ || update_poked_; });
            update_poked_ = false;
            if (update_stop_) return;
            install = std::exchange(install_wanted_, false);
            if (restart_due_ > 0 && steady_now() >= restart_due_) {
                restart_due_ = 0;
                restart_now = true;
            }
        }
        if (restart_now) {
            if (restart) restart();
            continue;
        }
        const double s = steady_now();
        if (!kept && s >= keep_at) {
            updates_->running(now());
            kept = true;
        }
        if (install) {
            std::string why;
            install_update(why);
            continue;
        }
        if (s >= look_at) {
            update_step(now());
            look_at = steady_now() + update_timing.every;
        }
    }
}

// ----- the owner's day: timers and alarms, daily wake-ups, ringing (Standard's device.py)

namespace {

std::string lower_text(std::string_view text) {
    std::u32string t = to_u32(text);
    for (auto& c : t) c = py_lower(c);
    return to_utf8(t);
}

std::string event_of(std::initializer_list<std::pair<const char*, json::Value>> fields) {
    json::Value v = json::Value::make_object();
    for (const auto& [name, value] : fields) v.set(name, value);
    return json::dump(v);
}

json::Value text_of(std::string_view t) { return json::Value::make_string(std::string(t)); }

}  // namespace

void Device::action(const Action& a) {
    const std::string label = a.label.empty() ? a.kind : a.label;
    if (a.kind == "timer") {
        schedule(label, now() + a.seconds, "timer");
    } else if (a.kind == "alarm") {
        const size_t colon = a.time.find(':');
        if (colon == std::string::npos) return;
        std::tm due = [&] {
            const std::time_t t = static_cast<std::time_t>(now());
            std::tm tm{};
            localtime_r(&t, &tm);
            return tm;
        }();
        due.tm_hour = std::atoi(a.time.c_str());
        due.tm_min = std::atoi(a.time.c_str() + colon + 1);
        due.tm_sec = 0;
        due.tm_isdst = -1;
        double when = static_cast<double>(std::mktime(&due));
        if (when <= now()) {
            due.tm_mday += 1;
            due.tm_isdst = -1;
            when = static_cast<double>(std::mktime(&due));
        }
        schedule(label, when, "alarm");
    } else if (a.kind == "cancel") {
        std::vector<std::string> gone;
        {
            std::lock_guard lock(day_mutex_);
            const std::string want = lower_text(label);
            for (auto it = timers_.begin(); it != timers_.end();) {
                if (lower_text(it->first).find(want) != std::string::npos) {
                    gone.push_back(it->first);
                    it = timers_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (const auto& g : gone) emit("timer", event_of({{"label", text_of(g)}, {"did", text_of("cancelled")}}));
    }
    save_timers();
}

void Device::schedule(const std::string& label, double due, const std::string& kind) {
    {
        std::lock_guard lock(day_mutex_);
        timers_[label] = Timer{label, due, kind};
    }
    emit("timer", event_of({{"label", text_of(label)}, {"due", json::Value::make_number(std::nearbyint(due))},
                            {"type", text_of(kind)}}));
    day_cv_.notify_all();
}

void Device::save_timers() {
    json::Value list = json::Value::make_array();
    {
        std::lock_guard lock(day_mutex_);
        for (const auto& [label, t] : timers_) {
            json::Value one = json::Value::make_object();
            one.set("label", text_of(label));
            one.set("due", json::Value::make_number(t.due));
            one.set("kind", text_of(t.kind));
            list.push(one);
        }
    }
    files::write(files::join(p_.data, "timers.json"), json::dump(list));
}

void Device::restore_timers() {
    std::string text;
    json::Value saved;
    if (!files::read(files::join(p_.data, "timers.json"), text) || !json::parse(text, saved) || !saved.is_array()) return;
    for (const auto& item : saved.items()) {
        if (!item["label"].is_string() || !item["due"].is_number()) continue;
        if (item["due"].number() > now() - 60)
            schedule(item["label"].string(), item["due"].number(), item["kind"].is_string() ? item["kind"].string() : "timer");
    }
}

std::vector<Device::Timer> Device::timers() {
    std::vector<Timer> out;
    {
        std::lock_guard lock(day_mutex_);
        for (const auto& [label, t] : timers_) out.push_back(t);
    }
    std::stable_sort(out.begin(), out.end(), [](const Timer& a, const Timer& b) { return a.due < b.due; });
    return out;
}

std::vector<std::string> Device::ringing() {
    std::lock_guard lock(day_mutex_);
    std::vector<std::string> out = rings_;
    std::sort(out.begin(), out.end());
    return out;
}

bool Device::cancel_timer(const std::string& label) {
    {
        std::lock_guard lock(day_mutex_);
        if (!timers_.erase(label)) return false;
    }
    save_timers();
    emit("timer", event_of({{"label", text_of(label)}, {"did", text_of("cancelled")}}));
    return true;
}

bool Device::try_wake_up() {
    if (!ringing().empty()) return false;
    ring("wake up", "wake", 1);
    return true;
}

void Device::day_step(double t) {
    std::vector<Timer> due;
    {
        std::lock_guard lock(day_mutex_);
        for (const auto& [label, timer] : timers_)
            if (timer.due <= t) due.push_back(timer);
    }
    std::stable_sort(due.begin(), due.end(), [](const Timer& a, const Timer& b) { return a.due < b.due; });
    for (const auto& d : due) ring(d.label, d.kind);
    const std::string path = files::join(p_.data, "wake-ups.json");
    std::string text;
    json::Value rung;
    if (!files::read(path, text) || !json::parse(text, rung) || !rung.is_object()) rung = json::Value::make_object();
    const auto labels = day::wake_ups_due(settings.get(), t, rung);
    if (labels.empty()) return;
    files::write(path, json::dump(rung));
    for (const auto& label : labels) ring(label, "wake");
}

void Device::day_loop() {
    std::unique_lock lock(day_mutex_);
    while (!stopping_) {
        lock.unlock();
        day_step(now());
        clock_step(now());
        screen_step(now());
        background_step(now());
        if (now() - told_time_ >= 600) {   // the stage's time of day, every ten minutes
            told_time_ = now();
            tell_the_time(told_time_);
        }
        lock.lock();
        double next = 5.0;   // the daily wake-ups are looked at every few seconds; a timer wakes it sooner
        for (const auto& [label, t] : timers_) next = std::min(next, std::max(0.05, t.due - now()));
        if (stopping_) break;
        day_cv_.wait_for(lock, std::chrono::duration<double>(next));
    }
}

void Device::ring(const std::string& label, std::string kind, int times) {
    {
        std::lock_guard lock(day_mutex_);
        timers_.erase(label);
    }
    save_timers();
    if (kind == "alarm" && lower_text(label).find("wake") != std::string::npos) kind = "wake";
    emit("timer", event_of({{"label", text_of(label)}, {"did", text_of("rang")}, {"type", text_of(kind)}}));
    {
        std::lock_guard lock(day_mutex_);
        if (std::find(rings_.begin(), rings_.end(), label) != rings_.end() || stopping_) return;
        rings_.push_back(label);
        ring_queue_.push_back(Ring{label, kind, times});
        if (!ring_thread_.joinable()) ring_thread_ = start_thread("ring", kReplyStack, [this] { ring_loop(); });
    }
    ring_cv_.notify_all();
}

void Device::ring_loop() {
    std::unique_lock lock(day_mutex_);
    while (!stopping_) {
        ring_cv_.wait(lock, [&] { return stopping_ || !ring_queue_.empty() || greet_wanted_; });
        if (stopping_) break;
        if (ring_queue_.empty()) {   // nothing rings: speaking first
            greet_wanted_ = false;
            greeting_ = true;
            lock.unlock();
            greet(now());
            lock.lock();
            greeting_ = false;
            ring_cv_.notify_all();
            continue;
        }
        const Ring r = ring_queue_.front();
        ring_queue_.pop_front();
        ring_running_ = true;
        answered_ = false;
        lock.unlock();
        ring_one(r);
        lock.lock();
        ring_running_ = false;
        rings_.erase(std::remove(rings_.begin(), rings_.end(), r.label), rings_.end());
        ring_cv_.notify_all();
    }
}

void Device::ring_one(const Ring& r) {
    const json::Value s = settings.get();
    const int times = r.times > 0 ? r.times : day::truthy(s["alarms"].find("repeat"), true) ? ring_timing.times(r.kind) : 1;
    auto answered = [&] {
        std::lock_guard lock(day_mutex_);
        return answered_ || stopping_.load();
    };
    bool done = false;
    for (int attempt = 0; attempt < times && !done; ++attempt) {
        activity();
        if (overlays_) overlays_->hint(day::ring_hint(r.label, r.kind));
        // Let a reply in progress end (for a while) before speaking over it.
        for (const auto until = Clock::now() + std::chrono::duration<double>(ring_timing.wait_quiet);
             busy() && !answered() && Clock::now() < until;)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (answered()) break;
        ring_call(r, attempt);
        const bool last = attempt + 1 == times;
        done = answered() || wait_answer(last ? ring_timing.answer : ring_timing.again(r.kind));
    }
    if (overlays_) overlays_->hide(overlays::kHint);
    if (!answered() && !done)
        emit("timer", event_of({{"label", text_of(r.label)}, {"did", text_of("not answered")}, {"type", text_of(r.kind)}}));
    if (p_.speaker) p_.speaker->volume = static_cast<float>(settings.get()["volume"].number(0.8));
}

void Device::ring_call(const Ring& r, int attempt) {
    const json::Value s = settings.get();
    const std::string name = py_words(str_or_empty(s["owner"]["name"]).string());
    const double t = now();
    const std::string weather_line = r.kind == "wake" && attempt == 0 ? weather::spoken(weather_now()) : "";
    const double louder = r.kind != "timer" ? ring_timing.louder * attempt : 0.0;
    std::string why;
    const auto talking = talk(why);
    if (!talking) emit("error", event_of({{"message", text_of("the alarm: " + why)}}));
    if (p_.speaker) p_.speaker->volume = static_cast<float>(std::min(1.0, s["volume"].number(0.8) + louder));
    if (attempt == 0 && talking) {
        const Reply reply = talking->conversation->start("", day::ring_prompt(r.kind, day::clock_words(t), r.label)).get();
        if (reply.interrupted || (!reply.spoken.empty() && reply.error.empty())) return;
    }
    if (say_fixed(day::ring_line(r.kind, r.label, t, name, attempt, weather_line))) return;
    for (int i = 0; i < 3 && p_.speaker; ++i) p_.speaker->play(tone(), 24000);   // no voice at all: tones
}

// ----- what shows over the character, and the screen at night (Standard's device.py)

namespace {

constexpr double kScreenIdle = 90.0;    // seconds of nothing before the screen sleeps in its hours
constexpr double kDimBacklight = 0.12;  // how bright a dimmed screen's backlight is

}  // namespace

bool Device::quiet() { return state() == "idle" && ringing().empty() && !busy(); }

void Device::caption(const std::string& text) {
    if (!overlays_ || text.empty()) return;
    const json::Value s = settings.get();
    if (!s["captions"]["on"].boolean(false)) return;
    const std::string size = s["captions"]["size"].is_string() ? s["captions"]["size"].string() : "normal";
    const double speed = s["tts"]["speed"].number(1.0);
    overlays_->caption(text, size, speed > 0 ? speed : 1.0);
}

std::string Device::clock_step(double t) {
    if (!overlays_) return "";
    const json::Value s = settings.get();
    const json::Value& opts = s["clock"];
    const std::string show = opts["show"].is_string() ? opts["show"].string() : "off";
    const auto talking = current();
    bool wanted = show == "always" || (show == "idle" && quiet() && !(talking && talking->listener->listening()));
    std::lock_guard lock(screen_mutex_);
    if (overlays_->shown(overlays::kHeard) || screen_mode_ == "off" || active_id().empty()) wanted = false;
    if (!wanted) {
        if (!clock_key_.empty()) overlays_->hide(overlays::kClock);
        clock_key_.clear();
        return "";
    }
    const std::time_t when = static_cast<std::time_t>(t);
    std::tm local{};
    localtime_r(&when, &local);
    const std::string hours = opts["hours"].is_string() ? opts["hours"].string() : "auto";
    const bool twelve = hours == "12" || (hours == "auto" && weather::guess_12_hour(timezone(), p_.zones));
    char shown_time[16], weekday[8], month[8];
    if (twelve) std::snprintf(shown_time, sizeof shown_time, "%d:%02d", (local.tm_hour + 11) % 12 + 1, local.tm_min);
    else std::snprintf(shown_time, sizeof shown_time, "%02d:%02d", local.tm_hour, local.tm_min);
    const std::string suffix = twelve ? (local.tm_hour < 12 ? "am" : "pm") : "";
    std::strftime(weekday, sizeof weekday, "%a", &local);
    std::strftime(month, sizeof month, "%b", &local);
    const std::string date = std::string(weekday) + " " + std::to_string(local.tm_mday) + " " + month;
    std::optional<overlays::Glance> glance;
    if (day::truthy(opts.find("weather"), true) && weather_->on(s)) {
        const json::Value got = weather_->now(s, timezone(), t);
        if (got.is_object() && got["now"]["icon"].is_string()) glance = overlays::Glance{got["now"]["icon"].string(), got["now"]["temp"].number()};
    }
    const auto [w, h] = p_.stage->screen();
    std::string key = std::string(shown_time) + "|" + suffix + "|" + date + "|" + std::to_string(w) + "x" + std::to_string(h);
    if (glance) key += "|" + glance->picture + "|" + json_number(glance->degrees, 2);
    if (key != clock_key_) {
        overlays_->clock(shown_time, suffix, date, glance);
        clock_key_ = key;
    }
    return key;
}

std::string Device::screen_step(double t) {
    const json::Value s = settings.get();
    const json::Value& opts = s["screen"];
    std::string want = "on";
    if (day::truthy(opts.find("sleep"), false) &&
        day::within_hours(t, static_cast<int>(opts["sleep_from"].number(23)), static_cast<int>(opts["sleep_to"].number(7)))) {
        const auto talking = current();
        const bool busy_now = state() != "idle" || (talking && talking->listener->listening()) || busy();
        double last;
        {
            std::lock_guard lock(screen_mutex_);
            if (last_activity_ == 0) last_activity_ = t;
            last = last_activity_;
        }
        if (!busy_now && t - last >= kScreenIdle) want = opts["how"].is_string() ? opts["how"].string() : "off";
    }
    if (want != screen_mode()) set_screen(want);
    return want;
}

std::string Device::screen_mode() {
    std::lock_guard lock(screen_mutex_);
    return screen_mode_;
}

void Device::set_screen(const std::string& mode) {
    {
        std::lock_guard lock(screen_mutex_);
        screen_mode_ = mode;
    }
    // The stage draws a veil; the backlight follows where it can be set.
    if (p_.stage) p_.stage->send("{\"screen\":" + json::quote(mode) + "}");
    const double brightness = settings.get()["screen"]["brightness"].number(100) / 100.0;
    if (backlight) backlight(mode == "on" ? brightness : mode == "dim" ? kDimBacklight : 0.0);
    emit("screen", "{\"screen\":" + json::quote(mode) + "}");
    clock_step(now());
}

void Device::activity() {
    bool asleep;
    {
        std::lock_guard lock(screen_mutex_);
        last_activity_ = now();
        asleep = screen_mode_ != "on";
    }
    if (asleep) set_screen("on");
}

void Device::stage_event(std::string_view line) {
    if (p_.stage) p_.stage->event(line);
    json::Value e;
    if (!json::parse(line, e) || !e.is_object() || !e["event"].is_string()) return;
    const std::string kind = e["event"].string();
    if (kind == "heartbeat") {
        // What the character is doing, for the settings page's live view (Standard's ANIMATION_FIELDS).
        json::Value status = json::Value::make_object();
        for (const char* k : {"fps", "state", "mood", "playing", "channels", "budget", "drives", "update_ms", "draw_ms", "touch"})
            status.set(k, e[k]);
        std::lock_guard lock(animation_mutex_);
        animation_status_ = std::move(status);
        return;
    }
    if (kind == "gesture" || kind == "gesture_skipped" || kind == "gesture_waiting" || kind == "emotion") {
        json::Value entry = json::Value::make_object();
        entry.set("t", json::Value::make_number(std::round(now() * 100.0) / 100.0));
        entry.set("event", json::Value::make_string(kind));
        const json::Value& name = e["name"].is_string() && !e["name"].string().empty() ? e["name"] : e["emotion"];
        entry.set("name", name);
        for (const char* k : {"cause", "played", "why"})
            if (day::truthy(e.find(k), false)) entry.set(k, e[k]);
        std::lock_guard lock(animation_mutex_);
        gesture_log_.push_back(std::move(entry));
        while (gesture_log_.size() > 60) gesture_log_.pop_front();
        return;
    }
    if (kind != "ready") return;
    // For the stage that started (again), as Standard's: whether it gestures by itself, the gestures changed or added
    // here, and the time of day.
    if (p_.stage) p_.stage->random_gestures(settings.get()["conversation"]["random_gestures"].boolean(true));
    use_custom_motions();
    use_character_motion();
    tell_the_time(now());
    // A stage that started again has nothing over the character and a lit screen.
    if (overlays_) {
        overlays_->forget();
        if (settings.get()["microphone"]["muted"].boolean(false)) overlays_->microphone(true);
        std::optional<cards::Card> card;
        {
            std::lock_guard lock(network_mutex_);
            if (card_shown_) card = card_;
        }
        if (card) show_card(*card);   // the setup card, say, while a character was sent through the hotspot
    }
    std::string mode;
    {
        std::lock_guard lock(screen_mutex_);
        clock_key_.clear();
        mode = screen_mode_;
    }
    if (mode != "on" && p_.stage) p_.stage->send("{\"screen\":" + json::quote(mode) + "}");
    show_background(true);
    clock_step(now());
}

void Device::settings_changed() {
    const json::Value s = settings.get();
    json::Value old;
    {
        std::lock_guard lock(screen_mutex_);
        old = applied_;
        applied_ = s;
    }
    auto differs = [&](const char* key) { return json::dump(old[key]) != json::dump(s[key]); };
    if (overlays_) {
        if (differs("microphone")) overlays_->microphone(s["microphone"]["muted"].boolean(false));
        if (!s["captions"]["on"].boolean(false)) {
            overlays_->hide(overlays::kCaption);
            overlays_->hide(overlays::kHeard);
        } else if (!s["captions"]["heard"].boolean(false)) {
            overlays_->hide(overlays::kHeard);
        }
    }
    if (differs("screen")) {
        if (backlight && screen_mode() == "on") backlight(s["screen"]["brightness"].number(100) / 100.0);
        screen_step(now());
    }
    if (differs("background") || differs("special_days") || differs("owner") || differs("active_character")) show_background();
    if (differs("conversation") && p_.stage &&
        old["conversation"]["random_gestures"].boolean(true) != s["conversation"]["random_gestures"].boolean(true))
        p_.stage->random_gestures(s["conversation"]["random_gestures"].boolean(true));
    if (differs("timezone")) apply_timezone();
    if (differs("active_character") && !active_id().empty()) {
        bool setting_up;
        {
            std::lock_guard lock(network_mutex_);
            setting_up = hotspot_.has_value();
        }
        if (!setting_up) hide_card();   // the character, now there is one
    }
    if (differs("clock") || differs("weather")) {
        if (differs("clock")) {
            std::lock_guard lock(screen_mutex_);
            clock_key_.clear();
        }
        clock_step(now());
    }
}

// ----- the picture behind the character (Standard's show_background, background_spec, _background_step)

json::Value Device::background_spec(const std::string& id, double t) {
    const json::Value s = settings.get();
    const json::Value own = characters.device_settings(id);
    const std::string festive = day::festive(specials(t, id), s);
    const std::time_t when = static_cast<std::time_t>(t);
    std::tm local{};
    localtime_r(&when, &local);
    return backgrounds_->stage_spec(s, own, local.tm_hour, festive, t);
}

bool Device::show_background(bool force) {
    const std::string id = active_id();
    if (id.empty() || !p_.stage) return false;
    const std::string spec = json::dump(background_spec(id, now()));
    {
        std::lock_guard lock(background_mutex_);
        if (background_sent_ && *background_sent_ == spec && !force) return false;
        background_sent_ = spec;
    }
    p_.stage->send("{\"background\":" + spec + "}");
    return true;
}

bool Device::background_step(double) {
    // Only while nobody is talking: the picture does not change under a conversation.
    return quiet() && show_background();
}

// ----- speaking first (Standard's greet)

void Device::someone_near() {
    {
        std::lock_guard lock(day_mutex_);
        if (stopping_ || greet_wanted_ || greeting_ || !rings_.empty()) return;
        greet_wanted_ = true;
        if (!ring_thread_.joinable()) ring_thread_ = start_thread("ring", kReplyStack, [this] { ring_loop(); });
    }
    ring_cv_.notify_all();
}

void Device::greet(double t) {
    const json::Value s = settings.get();
    if (!day::truthy(s["speak_first"].find("on"), false) || s["microphone"]["muted"].boolean(false)) return;
    if (const auto talking = current(); talking && (talking->listener->state() != "idle" || talking->conversation->busy())) return;
    const std::string id = active_id();
    if (id.empty() || !ringing().empty()) return;
    double last_greeting;
    {
        std::lock_guard lock(day_mutex_);
        last_greeting = last_greeting_;
    }
    const day::Greeting g = day::greeting(s, t, memory(id).last_turn_time(), last_greeting);
    if (!g.greet) return;
    std::string why;
    const auto talking = talk(why);
    if (!talking) return;
    {
        std::lock_guard lock(day_mutex_);
        last_greeting_ = t;
    }
    activity();
    emit("speaking first", event_of({{"apart", json::Value::make_number(std::nearbyint(g.apart))},
                                     {"morning", json::Value::make_bool(g.morning)}}));
    if (g.morning) {
        weather_now();   // the weather it mentions, fetched now if it is due
        if (talking->conversation->busy() || !ringing().empty()) return;   // someone started talking meanwhile
    }
    const Reply reply = talking->conversation->start("", g.prompt).get();
    // Listen a little while for an answer, so they can just reply.
    if (reply.error.empty() && !reply.interrupted && str_or_empty(settings.get()["listening"]["mode"]).string() != "push" &&
        !talking->listener->listening())
        talking->listener->listen_for_answer(answer_window);
}

bool Device::say_fixed(const std::string& line) {
    auto said = [&](const Reply& reply) {
        if (reply.spoken.empty() && !reply.interrupted) return false;
        emit("replied", event_of({{"text", text_of(reply.said())}, {"interrupted", json::Value::make_bool(reply.interrupted)},
                                  {"error", json::Value()}}));
        return true;
    };
    std::string why;
    if (const auto talking = talk(why)) {
        const Reply reply = talking->conversation->say_line(line, "happy");
        if (said(reply)) return true;
        if (!reply.error.empty()) emit("error", event_of({{"message", text_of("the alarm's voice: " + reply.error)}}));
        return false;
    }
    // No conversation (no language model chosen, say): the character's own voice alone.
    const std::string id = active_id();
    if (id.empty()) return false;
    const json::Value mine = characters.device_settings(id);
    auto voice = build_voice(why, str_or_empty(mine["voice"]).string(), str_or_empty(mine["voice_provider"]).string());
    if (!voice) return false;
    uint8_t seed[8];
    crypto::random_bytes(seed);
    uint64_t seed_value = 0;
    for (uint8_t b : seed) seed_value = seed_value << 8 | b;
    Conversation alone(Conversation::Services{p_.net, nullptr, voice.get(), p_.speaker, p_.stage, &memory(id)},
                       characters.persona(id), seed_value);
    const Reply reply = alone.say_line(line, "happy");
    if (said(reply)) return true;
    if (!reply.error.empty()) emit("error", event_of({{"message", text_of("the alarm's voice: " + reply.error)}}));
    return false;
}

bool Device::wait_answer(double seconds) {
    const json::Value s = settings.get();
    if (const auto t = current();
        t && str_or_empty(s["listening"]["mode"]).string() != "push" && !s["microphone"]["muted"].boolean(false) &&
        !t->listener->listening())
        t->listener->listen_for_answer(seconds);
    std::unique_lock lock(day_mutex_);
    ring_cv_.wait_for(lock, std::chrono::duration<double>(seconds), [&] { return answered_ || stopping_.load(); });
    return answered_;
}

bool Device::stop_ringing(std::string_view why) {
    std::vector<std::string> labels;
    {
        std::lock_guard lock(day_mutex_);
        if (rings_.empty()) return false;
        answered_ = true;
        labels = rings_;
        rings_.clear();
        ring_queue_.clear();
    }
    ring_cv_.notify_all();
    for (const auto& label : labels) emit("timer", event_of({{"label", text_of(label)}, {"did", text_of(why)}}));
    if (why != "answered") interrupt();
    return true;
}

void Device::want_weather() {
    {
        std::lock_guard lock(work_mutex_);
        if (closing_) return;
        weather_wanted_ = true;
        if (!worker_.joinable()) worker_ = start_thread("memory", kReplyStack, [this] { memory_loop(); });
    }
    work_cv_.notify_all();
}

json::Value Device::weather_now() {
    const json::Value s = settings.get();
    if (!weather_->on(s)) return json::Value();
    const std::string zone = timezone();
    weather_->refresh(s, zone, now(), stopping_);
    return weather_->now(s, zone, now());
}

namespace {

// The older names some browsers give (CLDR's), and the tables' names for them.
const std::pair<const char*, const char*> kZoneAliases[] = {
    {"Asia/Calcutta", "Asia/Kolkata"},          {"Asia/Katmandu", "Asia/Kathmandu"}, {"Asia/Saigon", "Asia/Ho_Chi_Minh"},
    {"Asia/Rangoon", "Asia/Yangon"},            {"Europe/Kiev", "Europe/Kyiv"},      {"Atlantic/Faeroe", "Atlantic/Faroe"},
    {"America/Buenos_Aires", "America/Argentina/Buenos_Aires"}, {"America/Indianapolis", "America/Indiana/Indianapolis"},
    {"America/Louisville", "America/Kentucky/Louisville"},      {"Pacific/Ponape", "Pacific/Pohnpei"},
    {"Pacific/Truk", "Pacific/Chuuk"},          {"Asia/Ulan_Bator", "Asia/Ulaanbaatar"}, {"America/Godthab", "America/Nuuk"},
    {"Africa/Asmera", "Africa/Asmara"},         {"Pacific/Enderbury", "Pacific/Kanton"}, {"Asia/Thimbu", "Asia/Thimphu"},
    {"Asia/Dacca", "Asia/Dhaka"},               {"Asia/Macao", "Asia/Macau"},        {"Asia/Chongqing", "Asia/Shanghai"},
    {"Australia/ACT", "Australia/Sydney"},      {"Etc/UTC", "UTC"},                 {"Etc/GMT", "UTC"}, {"GMT", "UTC"}};

bool zone_listed(std::string_view zone, const std::vector<std::string_view>& tables) {
    if (zone == "UTC") return true;
    for (std::string_view table : tables) {
        size_t at = 0;
        while (at < table.size()) {
            size_t end = table.find('\n', at);
            if (end == std::string_view::npos) end = table.size();
            const std::string_view line = table.substr(at, end - at);
            at = end + 1;
            if (line.empty() || line[0] == '#') continue;
            const size_t a = line.find('\t'), b = a == std::string_view::npos ? a : line.find('\t', a + 1);
            if (b == std::string_view::npos) continue;
            const size_t c = line.find('\t', b + 1);
            if (line.substr(b + 1, c == std::string_view::npos ? std::string_view::npos : c - b - 1) == zone) return true;
        }
    }
    return false;
}

}  // namespace

std::string Device::timezone() {
    const json::Value s = settings.get();
    if (s["timezone"].is_string() && !s["timezone"].string().empty()) return s["timezone"].string();
#if defined(ESP_PLATFORM)
    return "";
#else
    // On a computer: its own.
    if (const char* tz = std::getenv("TZ"); tz && *tz && *tz != ':' && std::string_view(tz).find('/') != std::string_view::npos)
        return tz;
    std::string text;
    if (files::read("/etc/timezone", text)) {
        const std::string zone = py_strip(text.substr(0, text.find('\n')));
        if (!zone.empty()) return zone;
    }
    char link[512];
    const ssize_t n = readlink("/etc/localtime", link, sizeof link - 1);
    if (n > 0) {
        const std::string target(link, static_cast<size_t>(n));
        if (const size_t at = target.find("zoneinfo/"); at != std::string::npos) return target.substr(at + 9);
    }
    return "";
#endif
}

// ----- the button held (Standard's button_down, _hold_hints, button_up and setup_reset)

bool Device::hold_wait(double seconds) {
    std::unique_lock lock(hold_mutex_);
    return !hold_cv_.wait_for(lock, std::chrono::duration<double>(seconds), [this] { return hold_cancel_; });
}

void Device::stop_hold() {
    {
        std::lock_guard lock(hold_mutex_);
        hold_cancel_ = true;
    }
    hold_cv_.notify_all();
    if (hold_thread_.joinable()) hold_thread_.join();
    std::lock_guard lock(hold_mutex_);
    hold_cancel_ = false;
}

void Device::button_down() {
    activity();
    stop_hold();
    const bool muted = settings.get()["microphone"]["muted"].boolean(false);
    const ButtonTiming t = button_timing;
    hold_thread_ = start_thread("button", kSmallStack, [this, muted, t] {
        if (!hold_wait(t.mute)) return;
        if (overlays_) overlays_->hint(std::string("Let go to turn the microphone ") + (muted ? "on" : "off"));
        if (!hold_wait(t.warn - t.mute)) return;
        if (overlays_) overlays_->hint("Keep holding to forget the Wi-Fi and the settings-page password");
        if (!hold_wait(t.reset - t.warn)) return;
        if (overlays_) overlays_->hint("Let go now to forget the Wi-Fi and the settings-page password");
    });
}

void Device::button_up(double held) {
    stop_hold();
    const ButtonTiming t = button_timing;
    if (held < t.mute) {
        if (overlays_) overlays_->hide(overlays::kHint);
        button();
    } else if (held < t.warn) {
        if (overlays_) overlays_->hide(overlays::kHint);
        const bool muted = !settings.get()["microphone"]["muted"].boolean(false);
        json::Value change = json::Value::make_object(), group = json::Value::make_object(), merged;
        group.set("muted", json::Value::make_bool(muted));
        change.set("microphone", group);
        std::string why;
        if (settings.update(change, merged, why)) changed();
        if (overlays_) overlays_->hint(muted ? "Microphone off" : "Microphone on", 2.0);
    } else if (held < t.reset) {
        if (overlays_) overlays_->hint("Nothing was changed", 2.0);
    } else {
        if (overlays_) overlays_->hide(overlays::kHint);
        setup_reset();
    }
}

void Device::setup_reset() {
    // The settings-page password and the Wi-Fi forgotten; characters, keys and memories kept. Then it starts again.
    interrupt();
    files::remove(files::join(p_.data, "console-password"));
    if (p_.wifi) p_.wifi->forget();
    emit("device", "{\"did\": \"setup reset\"}");
    show_card(cards::message_card("Setup reset", "The settings-page password and Wi-Fi were forgotten. Starting again\u2026"));
    stop_hold();
    const double wait = button_timing.restart_after;
    hold_thread_ = start_thread("reset", kSmallStack, [this, wait] {
        if (hold_wait(wait) && restart) restart();
    });
}

// ----- Wi-Fi (Standard's network_watch, _connected and join_wifi)

void Device::used() { last_use_ = steady_now(); }

void Device::show_card(const cards::Card& card) {
    {
        std::lock_guard lock(network_mutex_);
        card_shown_ = true;
        card_ = card;
    }
    if (overlays_) overlays_->picture(overlays::kCard, [this, card](overlays::Screen s) { return cards::picture(fonts_.regular, card, s); });
}

void Device::hide_card() {
    {
        std::lock_guard lock(network_mutex_);
        if (!card_shown_) return;
        card_shown_ = false;
    }
    if (overlays_) overlays_->hide(overlays::kCard);
}

bool Device::network_wait(double seconds) {
    std::unique_lock lock(network_mutex_);
    return !network_cv_.wait_for(lock, std::chrono::duration<double>(seconds), [this] { return network_stop_; });
}

void Device::start_network() {
    if (!p_.wifi || network_thread_.joinable()) return;
    if (active_id().empty()) show_card(cards::setup_card());   // "I'm starting up", until there is an address
    network_thread_ = start_thread("network", kNetStack, [this] { network_watch(); });
}

bool Device::open_hotspot(std::string& why) {
    const std::string ssid = hotspot_name(p_.serial), password = hotspot_password();
    if (!p_.wifi->open_hotspot(ssid, password, why)) return false;
    {
        std::lock_guard lock(network_mutex_);
        hotspot_ = std::make_pair(ssid, password);
    }
    json::Value e = json::Value::make_object();
    e.set("hotspot", json::Value::make_string(ssid));
    emit("network", json::dump(e));
    show_card(cards::hotspot_card(ssid, password));
    return true;
}

void Device::network_connected() {
    const std::string address = p_.wifi->address();
    json::Value e = json::Value::make_object();
    e.set("connected", json::Value::make_bool(true));
    e.set("address", json::Value::make_string(address));
    emit("network", json::dump(e));
    if (active_id().empty()) show_card(cards::setup_card(address));
    else hide_card();
}

void Device::network_watch() {
    // With no network a while after starting, the setup hotspot opens. With a network joined before (the usual case
    // after a power cut, when the router starts more slowly than the device), the hotspot closes every few minutes to
    // try that network again, unless someone is using the settings page through the hotspot right now.
    const NetworkTiming t = network_timing;
    for (;;) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(t.wait);
        while (std::chrono::steady_clock::now() < deadline) {
            if (p_.wifi->connected()) return network_connected();
            if (!network_wait(t.poll)) return;
        }
        const std::vector<std::string> saved = p_.wifi->saved_networks();
        bool open;
        {
            std::lock_guard lock(network_mutex_);
            open = hotspot_.has_value();
        }
        if (!open) {
            std::string why;
            if (!open_hotspot(why)) {
                json::Value e = json::Value::make_object();
                e.set("message", json::Value::make_string("could not open the setup hotspot: " + why));
                emit("error", json::dump(e));
                return;
            }
        }
        if (saved.empty()) return;   // a new device: it waits in the hotspot for the owner
        for (;;) {
            if (!network_wait(t.retry)) return;
            {
                std::lock_guard lock(network_mutex_);
                if (!hotspot_) return;   // the owner joined a network meanwhile
            }
            if (steady_now() - last_use_.load() > t.busy) break;
        }
        {
            std::lock_guard lock(network_mutex_);
            hotspot_.reset();
        }
        p_.wifi->close_hotspot();   // the board tries the saved networks again
        json::Value e = json::Value::make_object(), names = json::Value::make_array();
        for (const auto& n : saved) names.push(json::Value::make_string(n));
        e.set("retrying", names);
        emit("network", json::dump(e));
    }
}

json::Value Device::wifi_status() {
    json::Value out = json::Value::make_object();
    out.set("available", json::Value::make_bool(p_.wifi != nullptr));
    if (!p_.wifi) return out;
    const bool connected = p_.wifi->connected();
    std::vector<WifiNetwork> found;
    std::string why;
    if (!p_.wifi->scan(found, why)) {
        out.set("error", json::Value::make_string(why));
        out.set("networks", json::Value::make_array());
        return out;
    }
    out.set("connected", json::Value::make_bool(connected));
    out.set("address", json::Value::make_string(connected ? p_.wifi->address() : ""));
    {
        std::lock_guard lock(network_mutex_);
        out.set("hotspot", json::Value::make_bool(hotspot_.has_value()));
    }
    json::Value list = json::Value::make_array();
    for (const WifiNetwork& n : best_networks(found)) {
        json::Value v = json::Value::make_object();
        v.set("ssid", json::Value::make_string(n.ssid));
        v.set("signal", json::Value::make_number(n.signal));
        v.set("secure", json::Value::make_bool(n.secure));
        list.push(std::move(v));
    }
    out.set("networks", list);
    return out;
}

bool Device::join_wifi(const std::string& ssid, const std::string& password, std::string& why) {
    if (!p_.wifi) return why = "this device has no Wi-Fi control", false;
    show_card(cards::message_card("Joining Wi-Fi", "Connecting to " + ssid + "\u2026"));
    if (!wifi_join_allowed(ssid, password, why) || !p_.wifi->connect(ssid, password, why)) {
        // The setup hotspot again, and its card (Standard opens a new one with a new password; Lite keeps one that
        // is open, so a phone on it stays on it).
        std::optional<std::pair<std::string, std::string>> open;
        {
            std::lock_guard lock(network_mutex_);
            open = hotspot_;
        }
        std::string problem;
        if (open) show_card(cards::hotspot_card(open->first, open->second));
        else open_hotspot(problem);
        return false;
    }
    bool close = false;
    {
        std::lock_guard lock(network_mutex_);
        close = hotspot_.has_value();
        hotspot_.reset();
    }
    if (close) p_.wifi->close_hotspot();
    network_cv_.notify_all();
    network_connected();
    return true;
}

void Device::apply_timezone() {
    if (set_clock_zone) set_clock_zone(posix_zone(timezone()));
}

bool Device::set_timezone(const std::string& wanted, std::string& why) {
    std::string zone = wanted;
    for (const auto& [old_name, name] : kZoneAliases)
        if (zone == old_name) zone = name;
    bool ok = !zone.empty() && zone.size() <= 64;
    int slashes = 0;
    for (char c : zone) {
        slashes += c == '/';
        ok = ok && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '+' || c == '-' || c == '/');
    }
    if (!ok || slashes > 2 || !zone_listed(zone, p_.zones)) return why = "unknown time zone: " + wanted, false;
    json::Value change = json::Value::make_object(), merged;
    change.set("timezone", json::Value::make_string(zone));
    return settings.update(change, merged, why);
}

json::Value Device::day_status() {
    const json::Value s = settings.get();
    const std::string zone = timezone();
    const std::string id = active_id();
    const double t = now();
    const auto found = specials(t, id);
    const json::Value w = weather_->now(s, zone, t);
    const std::string provider = weather::Weather::provider(s);
    auto text = [](std::string_view v) { return json::Value::make_string(std::string(v)); };
    json::Value out = json::Value::make_object();
    out.set("timezone", text(zone));
    out.set("place", weather_->place(s, zone));
    out.set("units", text(weather_->units(s, zone)));
    out.set("provider", text(provider));
    out.set("key_set", json::Value::make_bool(!provider.empty() && !secrets().get(provider).empty()));
    json::Value providers = json::Value::make_object();
    for (const auto& [key, name, site, credit] :
         {std::tuple{"openweather", "OpenWeather", "https://openweathermap.org", "Weather data provided by OpenWeather"},
          std::tuple{"weatherapi", "WeatherAPI.com", "https://www.weatherapi.com", "Powered by WeatherAPI.com"}}) {
        json::Value one = json::Value::make_object();
        one.set("name", text(name));
        one.set("site", text(site));
        one.set("credit", text(credit));
        providers.set(key, one);
    }
    out.set("providers", providers);
    out.set("weather", w);
    out.set("weather_said", text(weather::describe(w)));
    out.set("problem", text(weather_->problem(s, zone)));
    out.set("credit", text("Towns from GeoNames (geonames.org), CC BY 4.0."));
    json::Value list = json::Value::make_array();
    for (const auto& x : found) {
        json::Value one = json::Value::make_object();
        one.set("kind", text(x.kind));
        one.set("what", text(x.what));
        list.push(one);
    }
    out.set("specials", list);
    const std::string festive = day::festive(found, s);
    out.set("festive", festive.empty() ? json::Value() : text(festive));
    const json::Value mine = id.empty() ? json::Value() : characters.device_settings(id);
    out.set("arrived", mine["arrived"].is_string() ? mine["arrived"] : json::Value());
    if (const auto next = day::next_wake_up(s, t)) {
        json::Value one = json::Value::make_object();
        one.set("label", text(next->label));
        one.set("at", json::Value::make_number(std::nearbyint(next->at)));
        out.set("next_wake_up", one);
    } else {
        out.set("next_wake_up", json::Value());
    }
    json::Value timers_v = json::Value::make_array();
    for (const auto& timer : timers()) {
        json::Value one = json::Value::make_object();
        one.set("label", text(timer.label));
        one.set("due", json::Value::make_number(std::nearbyint(timer.due)));
        one.set("kind", text(timer.kind));
        timers_v.push(one);
    }
    out.set("timers", timers_v);
    json::Value rings = json::Value::make_array();
    for (const auto& r : ringing()) rings.push(text(r));
    out.set("ringing", rings);
    out.set("twelve_hour", json::Value::make_bool(weather::guess_12_hour(zone, p_.zones)));
    return out;
}

std::vector<day::Special> Device::specials(double t, const std::string& id) {
    std::optional<Date> arrived;
    if (!id.empty()) {
        const json::Value mine = characters.device_settings(id);
        if (mine["arrived"].is_string()) arrived = Date::parse(mine["arrived"].string());
    }
    return day::specials(Date::of(t), settings.get(), arrived);
}

std::string Device::today_text(double t) {
    const json::Value s = settings.get();
    std::vector<std::string> lines;
    const std::string name = py_words(str_or_empty(s["owner"]["name"]).string());
    if (!name.empty()) lines.push_back("The person you live with is called " + name + ".");
    const std::string id = active_id();
    for (const auto& special : specials(t, id)) lines.push_back(special.line);
    if (weather_->on(s)) {
        const std::string zone = timezone();
        const std::string said = weather::describe(weather_->now(s, zone, t));
        if (!said.empty()) lines.push_back(said);
        if (weather_->due(s, zone, t)) want_weather();   // fetched again in the background, for next time
    }
    if (!id.empty()) {
        auto plans = memory(id).plans_on(Date::of(t));
        if (!plans.empty()) {
            if (plans.size() > 6) plans.resize(6);
            std::string joined;
            for (size_t i = 0; i < plans.size(); ++i) joined += (i ? "; " : "") + plans[i];
            lines.push_back("Their plans for today, from what they told you: " + joined + ".");
        }
    }
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) out += (i ? "\n" : "") + lines[i];
    return out;
}

}  // namespace lite::core
