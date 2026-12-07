#include "lite/core/device.hpp"

#include <algorithm>
#include <ctime>

#include "lite/core/crypto.hpp"
#include "lite/core/files.hpp"
#include "lite/core/search.hpp"
#include "lite/core/speech_text.hpp"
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
      p_(std::move(parts)) {
    files::make_dirs(files::join(p_.data, "memory"));
}

Device::~Device() {
    stopping_ = true;
    {
        std::lock_guard lock(work_mutex_);
        closing_ = true;
    }
    work_cv_.notify_all();
    if (worker_.joinable()) worker_.join();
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
    why = active == "local" ? "Lite has no voice of its own yet: choose a voice service" : "no voice service is chosen yet";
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
    Talk* self = t.get();
    c.on_event = [this, self](std::string_view kind, const std::string& data) { conversation_event(self, kind, data); };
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
    t->listener->on_event = [this](std::string_view kind, const std::string& data) { emit(kind, data); };
    t->listener->notice = [this] {
        if (p_.speaker) p_.speaker->play(tone(), 24000);
    };
    if (clock) t->listener->clock = [this] { return now(); };
    t->listener->set_muted(s["microphone"]["muted"].boolean(false));
    talk_ = t;
    return t;
}

void Device::conversation_event(Talk* from, std::string_view kind, const std::string& data) {
    {
        std::lock_guard lock(from->listener_mutex);
        if (from->listener) from->listener->conversation_event(kind);
    }
    emit(kind, data);
    if (kind == "replied") keep_memory();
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
        work_cv_.wait_until(lock, watch, [&] { return closing_ || (!working_ && !wanted_.empty()); });
        if (closing_) break;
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
    std::unique_lock lock(work_mutex_);
    work_cv_.wait(lock, [&] { return closing_ || (wanted_.empty() && !working_); });
}

}  // namespace lite::core
