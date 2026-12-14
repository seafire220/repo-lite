// The settings page's server side (core/src/lite/core/web.*) and the device behind it (device.*), with stand-in
// services: the cryptography against published test vectors; the rules (home network only, the X-Companion header,
// a login, the lockout, keys never read back); Character Studio's own "Send to device" (log in, then the character
// file); a conversation typed on the page, kept in memory and summed up by the model afterwards; and backups (one
// device's characters, memory and settings onto another, never its keys or password; tampered ones refused).
#include <cmath>
#include <filesystem>
#include <map>

#include "check.hpp"
#include "fakes.hpp"
#include "image.hpp"
#include "lite/core/cloning.hpp"
#include "lite/core/crypto.hpp"
#include "lite/core/device.hpp"
#include "lite/core/files.hpp"
#include "lite/core/web.hpp"
#include "lite/core/zip_write.hpp"
#include "lite/json.hpp"
#include "lite/stage.hpp"
#include "miniz/miniz.h"

using namespace fakes;
using lite::json::Value;

namespace {

std::string character_file(const std::string& name) {
    std::string data;
    host::read_text(check::fixture("characters/" + name), data);
    return data;
}

// Whether a number in a reply is written as `text` (as Standard's JSON writes it): exact on every computer, where a
// decimal literal is not (32-bit x86 keeps it with extra precision).
bool written_as(const Value& v, const char* text) { return v.is_number() && json::number_text(v.number()) == text; }

// A device and its page, with stand-ins for the network, the speaker and the stage.
struct Bench {
    std::string folder;
    FakeNet net;
    Lines lines;
    StageLink stage;
    Speaker speaker{nullptr, kOutputLatency, false};
    std::unique_ptr<FileSecrets> secrets;
    std::unique_ptr<Device> device;
    std::unique_ptr<Web> web;
    std::string cookie;
    double now = 1793610000;   // Monday 2 November 2026, 08:20 UTC

    explicit Bench(const std::string& name) : folder(check::scratch(name)) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        stage.set_send(lines.sender());
        secrets = std::make_unique<FileSecrets>(folder + "/secrets.json");
        device = std::make_unique<Device>(Device::Parts{folder + "/data", secrets.get(), &net, &speaker, &stage, nullptr});
        device->clock = [this] { return now; };
        web = std::make_unique<Web>(*device, folder + "/data", [](const std::string& n, std::string& body) {
            if (n != "index.html") return false;
            body = "<!doctype html><title>Lite</title>";
            return true;
        });
        web->clock = [this] { return now; };
        device->on_event = [this](std::string_view kind, const std::string& data) { web->event(kind, data); };
    }
    ~Bench() {
        device.reset();
        std::filesystem::remove_all(folder);
    }
    HttpResponse call(const std::string& method, const std::string& target, const std::string& body = "",
                      bool header = true, const std::string& remote = "192.168.1.20") {
        HttpRequest r;
        r.method = method;
        const size_t q = target.find('?');
        r.path = target.substr(0, q);
        r.query = q == std::string::npos ? "" : target.substr(q + 1);
        r.body = body;
        r.remote = remote;
        if (header) r.headers["x-companion"] = "1";
        if (!cookie.empty()) r.headers["cookie"] = std::string(Web::kSessionCookie) + "=" + cookie;
        HttpResponse out = web->handle(r);
        if (out.stream) out.stream([&](std::string_view piece) {   // as the servers send it, gathered
            out.body += piece;
            return true;
        });
        for (const auto& [name, value] : out.headers) {
            if (name != "Set-Cookie") continue;
            const size_t eq = value.find('='), semi = value.find(';');
            cookie = value.substr(eq + 1, semi - eq - 1);
        }
        return out;
    }
    Value json_of(const HttpResponse& r) {
        Value v;
        json::parse(r.body, v);
        return v;
    }
};

}  // namespace

TEST(web_cryptography_matches_published_vectors) {
    using namespace lite::core::crypto;
    CHECK(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hex(sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hex(sha256(std::string(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    // RFC 4231, test case 2.
    CHECK(hex(hmac_sha256("Jefe", "what do ya want for nothing?")) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    // RFC 7914, section 11 (PBKDF2-HMAC-SHA256).
    CHECK(hex(pbkdf2_sha256("passwd", "salt", 1, 64)) ==
          "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");
    CHECK(random_token(16).size() == 32 && random_token(16) != random_token(16));
    CHECK(same("abc", "abc") && !same("abc", "abd") && !same("abc", "abcd"));
}

TEST(web_answers_only_the_home_network_and_its_owner) {
    Bench b("lite-web-rules");
    CHECK(Web::local_address("192.168.1.20") && Web::local_address("10.0.0.5") && Web::local_address("172.20.1.1") &&
          Web::local_address("127.0.0.1") && Web::local_address("::1") && Web::local_address("fe80::1%wlan0") &&
          Web::local_address("::ffff:192.168.0.9") && Web::local_address("fd12:3456::1"));
    CHECK(!Web::local_address("8.8.8.8") && !Web::local_address("172.32.0.1") && !Web::local_address("2001:db8::1") &&
          !Web::local_address("::ffff:8.8.8.8") && !Web::local_address("") && !Web::local_address("example.com"));
    CHECK(b.call("GET", "/api/hello", "", true, "203.0.113.7").status == 403);
    // The page, and its first question: is a password set?
    CHECK(b.call("GET", "/").status == 200 && b.call("GET", "/").body.find("Lite") != std::string::npos);
    CHECK(b.json_of(b.call("GET", "/api/hello"))["needs_setup"].boolean());
    CHECK(b.call("GET", "/api/settings").status == 401);
    CHECK(b.call("POST", "/api/setup", "{\"password\":\"short\"}").status == 400);
    CHECK(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}", false).status == 403);   // no X-Companion
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    CHECK(!b.cookie.empty() && b.call("GET", "/api/settings").status == 200);
    CHECK(b.call("POST", "/api/setup", "{\"password\":\"another one\"}").status == 409);
    // Keys: set, never read back.
    const auto keys = b.call("PUT", "/api/keys/openai", "{\"value\":\"sk-test-not-real-0123456789\"}");
    CHECK(keys.status == 200 && b.json_of(keys)["openai"].boolean() && keys.body.find("sk-test") == std::string::npos);
    for (const char* path : {"/api/settings", "/api/status", "/api/keys"})
        CHECK(b.call("GET", path).body.find("sk-test-not-real") == std::string::npos);
    CHECK(b.call("PUT", "/api/keys/nope", "{\"value\":\"x\"}").body == "unknown key name: nope");
    // Settings checked as Standard's store checks them.
    const auto bad = b.call("PUT", "/api/settings", "{\"clock\":{\"show\":\"sometimes\"}}");
    CHECK(bad.status == 400 && bad.body == "clock.show must be one of: off, idle, always");
    CHECK(b.call("PUT", "/api/settings", "{\"volume\":0.5}").status == 200);
    // Family-safe mode: off only with the password again.
    CHECK(b.call("POST", "/api/family-safe", "{\"on\":true}").status == 200);
    CHECK(b.call("PUT", "/api/settings", "{\"family_safe\":{\"on\":false}}").status == 403);
    CHECK(b.call("POST", "/api/family-safe", "{\"on\":false,\"password\":\"wrong one\"}").status == 401);
    CHECK(b.call("POST", "/api/family-safe", "{\"on\":false,\"password\":\"long enough\"}").status == 200);
    // Logging out, and in again; five wrong passwords, and the next must wait.
    CHECK(b.call("POST", "/api/logout").status == 200 && b.call("GET", "/api/settings").status == 401);
    b.cookie.clear();
    for (int i = 0; i < 5; ++i) CHECK(b.call("POST", "/api/login", "{\"password\":\"guess\"}").status == 401);
    const auto locked = b.call("POST", "/api/login", "{\"password\":\"long enough\"}");
    CHECK(locked.status == 429 && locked.body.find("too many attempts") == 0);
    b.now += 31;
    CHECK(b.call("POST", "/api/login", "{\"password\":\"long enough\"}").status == 200);
    // Changing the password ends every other session.
    const std::string before = b.cookie;
    const auto changed = b.call("POST", "/api/password", "{\"old\":\"long enough\",\"new\":\"even longer one\"}");
    CHECK(changed.status == 200);
    if (changed.status != 200) std::printf("  the password change answered %d: %s\n", changed.status, changed.body.c_str());
    CHECK(b.cookie != before);
    const auto headers = b.call("GET", "/api/status").headers;
    CHECK(std::any_of(headers.begin(), headers.end(), [](const auto& h) { return h.first == "X-Frame-Options" && h.second == "DENY"; }));
}

TEST(web_takes_a_character_from_character_studio) {
    Bench b("lite-web-send");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    b.cookie.clear();
    // As Character Studio sends it (studio/app.py in the main project): log in, then the file.
    REQUIRE(b.call("POST", "/api/login", "{\"password\":\"long enough\"}").status == 200);
    const auto sent = b.call("POST", "/api/characters?replace=1", character_file("good.char"));
    REQUIRE(sent.status == 200);
    CHECK(b.json_of(sent)["id"].string() == "test-character");
    const Value list = b.json_of(b.call("GET", "/api/characters"));
    CHECK(list["active"].string() == "test-character" && list["characters"].size() == 1);
    CHECK(b.call("GET", "/api/characters/test-character/preview").type == "image/png");
    // Sent again: replaced. A broken one: refused in Character Studio Lite's words.
    CHECK(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    const auto broken = b.call("POST", "/api/characters?replace=1", character_file("for-standard.char"));
    CHECK(broken.status == 400 && broken.body.find("convert it with Character Studio Lite") != std::string::npos);
    // Its persona, and the voice chosen for it on this device.
    CHECK(b.call("PUT", "/api/characters/test-character/persona", "{\"persona\":\"You are Pip, braver now.\",\"voice\":\"nova\"}").status == 200);
    const Value persona = b.json_of(b.call("GET", "/api/characters/test-character/persona"));
    CHECK(persona["persona"].string() == "You are Pip, braver now." && persona["device"]["voice"].string() == "nova");
    CHECK(persona["questions"].size() == 9 && persona["form"].is_object() && !persona["has_voice_sample"].boolean(true));
    CHECK(b.call("PUT", "/api/characters/test-character/persona", "{\"voice_provider\":\"nope\"}").body == "unknown voice service: nope");
    // The guided form: written as Standard writes it, and kept to open again.
    const auto written = b.call("PUT", "/api/characters/test-character/persona", "{\"form\":{\"name\":\" Pip \",\"likes\":\"tea\"}}");
    REQUIRE(written.status == 200);
    CHECK(b.json_of(written)["persona"].string().rfind("# Pip\n\nYou are Pip, a character who lives", 0) == 0);
    const Value again = b.json_of(b.call("GET", "/api/characters/test-character/persona"));
    CHECK(again["form"]["name"].string() == "Pip" && again["form"]["likes"].string() == "tea");
    CHECK(again["persona"].string().find("You like: tea") != std::string::npos);
    CHECK(b.call("PUT", "/api/characters/test-character/persona", "{\"form\":{\"name\":\"\"}}").body == "the character needs a name");
    CHECK(b.call("GET", "/api/characters/nobody/persona").status == 404);
    CHECK(b.call("DELETE", "/api/characters/test-character").status == 200);
    CHECK(b.json_of(b.call("GET", "/api/characters"))["characters"].size() == 0);
}

TEST(web_a_conversation_typed_on_the_page_is_remembered_and_summed_up) {
    Bench b("lite-web-talk");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters", character_file("good.char")).status == 200);
    // Not yet: no AI service chosen.
    b.call("POST", "/api/say", "{\"text\":\"Hello\"}");
    Value events = b.json_of(b.call("GET", "/api/events?since=0"));
    bool told = false;
    for (const auto& e : events["events"].items())
        told = told || (e["kind"].string() == "error" && e["data"]["message"].string() == "no language model is chosen yet");
    CHECK(told);
    REQUIRE(b.call("PUT", "/api/settings", "{\"llm\":{\"provider\":\"openai\",\"model\":\"a-model\"},\"tts\":{\"provider\":\"openai\",\"voice\":\"alloy\"}}").status == 200);
    REQUIRE(b.call("PUT", "/api/keys/openai", "{\"value\":\"sk-test-not-real-0123456789\"}").status == 200);
    int model_calls = 0;
    b.net.set([&model_calls](const Request& r) -> FakeNet::Canned {
        if (is_model(r)) {
            ++model_calls;
            json::Value body;
            json::parse(r.body, body);
            const std::string system = body["messages"][0]["content"].string();
            if (system.find("You keep a character's memory") == 0)   // the memory's work
                return {200, sse("TITLE: Saying hello\nSUMMARY: They said hello to Pip.\nMOOD: cheerful\n"
                                 "ADD about them | 4 | Their name is Sam. | -")};
            return {200, sse("[happy] Hello, Sam! Lovely to meet you.")};
        }
        return {200, cut(bursts(5), 4800)};
    });
    CHECK(b.call("POST", "/api/say", "{\"text\":\"Hello Pip, I'm Sam!\"}").status == 200);
    b.device->wait();
    events = b.json_of(b.call("GET", "/api/events?since=0"));
    std::string said;
    for (const auto& e : events["events"].items())
        if (e["kind"].string() == "replied") said = e["data"]["text"].string();
    CHECK(said == "Hello, Sam! Lovely to meet you.");
    Value memory = b.json_of(b.call("GET", "/api/memory/test-character"));
    REQUIRE(memory["open"].is_object());
    CHECK(memory["open"]["turns_now"].size() == 1 && memory["open"]["turns_now"][0]["user"].string() == "Hello Pip, I'm Sam!");
    // Half an hour later the conversation is over; the model sums it up in the background.
    b.now += 30 * 60;
    b.device->keep_memory("", true);
    memory = b.json_of(b.call("GET", "/api/memory/test-character"));
    REQUIRE(memory["sessions"].size() == 1);
    CHECK(memory["sessions"][0]["title"].string() == "Saying hello" && memory["sessions"][0]["done"].boolean());
    REQUIRE(memory["memories"].size() == 1);
    CHECK(memory["memories"][0]["text"].string() == "Their name is Sam.");
    // The owner's own notes and memories, from the page.
    CHECK(b.call("PUT", "/api/memory/test-character", "{\"notes\":\"Sam prefers Sammy.\"}").status == 200);
    const auto added = b.call("POST", "/api/memory/test-character/items", "{\"text\":\"They love jazz.\",\"category\":\"likes and dislikes\",\"importance\":4}");
    CHECK(added.status == 200 && b.json_of(added)["source"].string() == "owner");
    CHECK(b.call("POST", "/api/memory/test-character/items", "{\"text\":\"x\",\"category\":\"nonsense\"}").status == 400);
    const int64_t id = static_cast<int64_t>(b.json_of(added)["id"].number());
    CHECK(b.call("PUT", "/api/memory/test-character/items/" + std::to_string(id), "{\"pinned\":true}").status == 200);
    CHECK(b.call("DELETE", "/api/memory/test-character/items/999").status == 404);
    memory = b.json_of(b.call("GET", "/api/memory/test-character"));
    CHECK(memory["notes"].string() == "Sam prefers Sammy." && memory["memories"][0]["text"].string() == "They love jazz.");
    CHECK(model_calls >= 2);
}

TEST(web_tests_the_services_and_lists_their_models_and_voices) {
    Bench b("lite-web-services");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    // Nothing chosen yet: each test says so.
    Value t = b.json_of(b.call("POST", "/api/test/llm"));
    CHECK(!t["ok"].boolean(true) && t["message"].string() == "no language model is chosen yet");
    CHECK(b.call("POST", "/api/test/nonsense").status == 404);
    REQUIRE(b.call("PUT", "/api/settings", "{\"llm\":{\"provider\":\"openai\",\"model\":\"a-model\"},\"tts\":{\"provider\":\"elevenlabs\",\"voice\":\"v1\"},\"stt\":{\"provider\":\"openai\",\"model\":\"a-listening-model\"}}").status == 200);
    REQUIRE(b.call("PUT", "/api/keys/openai", "{\"value\":\"sk-test-not-real-0123456789\"}").status == 200);
    REQUIRE(b.call("PUT", "/api/keys/elevenlabs", "{\"value\":\"el-test-not-real-0123456789\"}").status == 200);
    b.net.set([](const Request& r) -> FakeNet::Canned {
        if (is_model(r)) return {200, sse("Ready.")};
        if (r.url == "https://api.openai.com/v1/models")
            return {200, {"{\"object\":\"list\",\"data\":[{\"id\":\"zeta-model\"},{\"id\":\"alpha-model\"},{\"nope\":1}]}"}};
        if (r.url.find("/transcriptions") != std::string::npos) return {200, {"{\"text\":\"\"}"}};
        if (r.url.find("/v1/voices") != std::string::npos)
            return {200, {"{\"voices\":[{\"voice_id\":\"v1\",\"name\":\"Rachel\"},{\"voice_id\":\"v2\",\"name\":\"Adam\"}]}"}};
        return {200, cut(bursts(3), 4800)};
    });
    t = b.json_of(b.call("POST", "/api/test/llm"));
    CHECK(t["ok"].boolean() && t["message"].string() == "replied: Ready.");
    t = b.json_of(b.call("POST", "/api/test/tts"));
    CHECK(t["ok"].boolean() && t["message"].string().rfind("spoke 0.", 0) == 0);
    t = b.json_of(b.call("POST", "/api/test/stt"));
    CHECK(t["ok"].boolean() && t["message"].string() == "accepted a test recording");
    const Value models = b.json_of(b.call("GET", "/api/models"));
    REQUIRE(models["models"].size() == 2);
    CHECK(models["ok"].boolean() && models["models"][0].string() == "alpha-model" && models["models"][1].string() == "zeta-model");
    const Value voices = b.json_of(b.call("GET", "/api/voices"));
    REQUIRE(voices["voices"].size() == 2);
    CHECK(voices["ok"].boolean() && voices["voices"][0]["id"].string() == "v1" && voices["voices"][0]["name"].string() == "Rachel");
    CHECK(b.json_of(b.call("GET", "/api/voices?provider=nope"))["message"].string() == "unknown voice service: nope");
    // A service that says no: Standard's words.
    b.net.set([](const Request&) -> FakeNet::Canned { return {401, {"{\"error\":{\"message\":\"Incorrect API key provided\"}}"}}; });
    t = b.json_of(b.call("POST", "/api/test/llm"));
    CHECK(!t["ok"].boolean(true) && t["message"].string() == "The language model refused the key (401). Check the key in Settings.");
    // The key never travels anywhere but to its own service.
    for (const auto& r : b.net.requests()) {
        std::string all = r.url + r.body;
        for (const auto& [name, value] : r.headers) all += name + value;
        if (all.find("sk-test-not-real") != std::string::npos) CHECK(r.url.rfind("https://api.openai.com/", 0) == 0);
        if (all.find("el-test-not-real") != std::string::npos) CHECK(r.url.rfind("https://api.elevenlabs.io/", 0) == 0);
    }
}

namespace {

// What a zip holds, read as the device reads one.
std::map<std::string, std::string> unzip(const std::string& zip) {
    std::map<std::string, std::string> out;
    mz_zip_archive z{};
    if (!mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0)) return out;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&z); ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&z, i, &st)) continue;
        std::string bytes(static_cast<size_t>(st.m_uncomp_size), '\0');
        if (mz_zip_reader_extract_to_mem(&z, i, bytes.data(), bytes.size(), 0)) out[st.m_filename] = bytes;
    }
    mz_zip_reader_end(&z);
    return out;
}

std::string backup_of(const std::string& info, const std::vector<std::pair<std::string, std::string>>& files = {}) {
    ZipInMemory zip;
    zip.add("backup.json", info);
    for (const auto& [name, bytes] : files) zip.add(name, bytes);
    return zip.finish();
}

}  // namespace

TEST(web_temperament_and_gestures_switched_off_as_standards) {
    Bench b("lite-web-temperament");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    const std::string base = "/api/characters/test-character";
    // Before the stage has said what the character can do: the temperament suggested from its personality.
    Value m = b.json_of(b.call("GET", base + "/movement"));
    CHECK(m["active"].boolean(false) && !m["ready"].boolean(true));
    CHECK(m["temperament"].is_null() && m["suggested"]["liveliness"].is_number() && m["gestures_off"].size() == 0);
    CHECK(m["gestures"].size() == 0);
    b.device->stage_event("{\"event\":\"ready\",\"param_names\":[\"ParamAngleX\"],\"param_info\":[{\"name\":\"ParamAngleX\","
                          "\"vec2\":false,\"min\":[-30,0],\"max\":[30,0],\"default\":[0,0]}],\"gestures\":[\"wave\",\"nod\"],"
                          "\"actions\":[\"stretch\"],\"width\":1024,\"height\":600}");
    // The stage that started is told the character's temperament and what it never does by itself (none yet).
    CHECK(b.lines.has("{\"temperament\":{\"energy\":1.0,\"expressiveness\":1.0}}") ||
          b.lines.has("{\"temperament\":{\"energy\":1,\"expressiveness\":1}}"));
    m = b.json_of(b.call("GET", base + "/movement"));
    CHECK(m["ready"].boolean(false) && m["gestures"].size() == 2 && m["actions"].size() == 1);
    // Saved: kept, told to the stage at once.
    Value saved = b.json_of(b.call("PUT", base + "/temperament", "{\"liveliness\":0.8,\"expressiveness\":\"0.25\"}"));
    CHECK(saved["ok"].boolean(false) && written_as(saved["temperament"]["liveliness"], "0.8") &&
          written_as(saved["temperament"]["expressiveness"], "0.25"));
    CHECK(b.lines.has("{\"temperament\":{\"energy\":1.24,\"expressiveness\":0.8}}"));
    saved = b.json_of(b.call("PUT", base + "/temperament", "{\"gestures_off\":[\"wave\",\"stretch\",\"wave\"]}"));
    CHECK(saved["gestures_off"].size() == 2 && saved["gestures_off"][0].string() == "stretch");
    CHECK(b.lines.has("{\"gestures_off\":[\"stretch\",\"wave\"]}"));
    CHECK(written_as(b.json_of(b.call("GET", base + "/movement"))["temperament"]["liveliness"], "0.8"));
    // Refused in Standard's words.
    CHECK(b.call("PUT", base + "/temperament", "[1]").body == "send liveliness, expressiveness and gestures_off");
    CHECK(b.call("PUT", base + "/temperament", "{\"gestures_off\":[\"Wave!\"]}").body == "gestures_off is a list of gesture names");
    CHECK(b.call("PUT", base + "/temperament", "{\"gestures_off\":\"wave\"}").body == "gestures_off is a list of gesture names");
    CHECK(b.call("GET", "/api/characters/nobody/movement").status == 404);
    // A persona written for a character with no temperament yet gives it one from the personality (as Standard's).
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    Value fresh = Value::make_object();
    fresh.set("temperament", Value::make_object());
    b.device->characters.set_device_settings("test-character", fresh);
    REQUIRE(b.call("PUT", base + "/persona", "{\"persona\":\"A shy, quiet and reserved librarian.\"}").status == 200);
    m = b.json_of(b.call("GET", base + "/movement"));
    CHECK(written_as(m["temperament"]["liveliness"], "0.35") && written_as(m["temperament"]["expressiveness"], "0.15"));
}

TEST(web_movement_settings_as_standards) {
    Bench b("lite-web-movement");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    const std::string id = "test-character", base = "/api/characters/" + id;
    // Before the stage has said what the character has: Standard's movements, nothing to choose from yet.
    Value m = b.json_of(b.call("GET", base + "/movement"));
    CHECK(m["active"].boolean(false) && !m["ready"].boolean(true));
    REQUIRE(m["controls"].size() == 31);
    CHECK(m["controls"][0]["control"].string() == "head_yaw" && m["controls"][0]["label"].string() == "Head turn");
    CHECK(m["controls"][30]["control"].string() == "vowel_o" && m["controls"][30]["label"].string() == "Mouth shaped \"o\"");
    CHECK(m["current"].size() == 0 && m["params"].size() == 0 && m["saved"].is_object() && m["saved"].size() == 0);
    // The stage says what the character has, and what drives what now.
    b.device->stage_event(
        "{\"event\":\"ready\",\"param_names\":[\"ParamAngleX\",\"ParamArmLA\",\"ParamCheek\"],\"param_info\":["
        "{\"name\":\"ParamAngleX\",\"vec2\":false,\"min\":[-30,0],\"max\":[30,0],\"default\":[0,0]},"
        "{\"name\":\"ParamArmLA\",\"vec2\":false,\"min\":[10,0],\"max\":[-10,0],\"default\":[0,0]},"
        "{\"name\":\"ParamCheek\",\"vec2\":false,\"min\":[0,0],\"max\":[1,0],\"default\":[0,0]}],"
        "\"controls\":[{\"control\":\"head_yaw\",\"param\":\"ParamAngleX\",\"axis\":\"x\",\"min\":-30,\"max\":30,\"rest\":0}],"
        "\"gestures\":[\"wave\",\"nod\"],\"actions\":[],\"width\":1024,\"height\":600}");
    m = b.json_of(b.call("GET", base + "/movement"));
    CHECK(m["ready"].boolean(false) && m["params"].size() == 3 && m["params"][1]["name"].string() == "ParamArmLA");
    REQUIRE(m["current"].size() == 1);
    CHECK(m["current"][0]["control"].string() == "head_yaw" && m["current"][0]["param"].string() == "ParamAngleX");

    // Saved for this character; the screen shows it again with them.
    const std::string before = b.device->stage_key(id);
    Value saved = b.json_of(b.call("PUT", base + "/movement",
                                   "{\"controls\":{\"arm_left\":{\"param\":\"ParamArmLA\",\"invert\":1},\"cheek\":null,"
                                   "\"head_yaw\":{\"param\":\"ParamAngleX\",\"invert\":false}}}"));
    CHECK(saved["ok"].boolean(false));
    CHECK(saved["saved"]["arm_left"]["param"].string() == "ParamArmLA" && saved["saved"]["arm_left"]["invert"].boolean(false));
    CHECK(saved["saved"].find("cheek") && saved["saved"]["cheek"].is_null());
    CHECK(saved["saved"]["head_yaw"]["param"].string() == "ParamAngleX" && !saved["saved"]["head_yaw"].find("invert"));
    CHECK(b.device->stage_key(id) != before);
    CHECK(b.json_of(b.call("GET", base + "/movement"))["saved"]["arm_left"]["param"].string() == "ParamArmLA");
    // What the screen uses: the owner's settings over the character file's own (its head_yaw and smile).
    Value map = b.device->movement_map(id);
    CHECK(map["arm_left"]["invert"].boolean(false) && map.find("cheek") && map["cheek"].is_null());
    CHECK(map["head_yaw"]["param"].string() == "ParamAngleX" && !map["head_yaw"].find("min"));
    CHECK(map.find("smile") && map["smile"].is_null());
    Value own = b.device->movement_map(id, false);
    CHECK(!own.find("arm_left") && own["head_yaw"]["min"].number(0) == -30);
    // A long name is cut, as Standard's (when the stage has not said what the character has).
    b.device->stage_event("{\"event\":\"ready\",\"param_names\":[],\"param_info\":[],\"controls\":[]}");
    const std::string longer(120, 'P');
    saved = b.json_of(b.call("PUT", base + "/movement", "{\"controls\":{\"breath\":{\"param\":\"" + longer + "\"}}}"));
    CHECK(saved["saved"]["breath"]["param"].string() == std::string(100, 'P'));
    b.device->stage_event(
        "{\"event\":\"ready\",\"param_names\":[\"ParamArmLA\"],\"param_info\":[{\"name\":\"ParamArmLA\",\"vec2\":false,"
        "\"min\":[10,0],\"max\":[-10,0],\"default\":[0,0]}],\"controls\":[],\"gestures\":[\"wave\"]}");

    // Refused in Standard's words.
    CHECK(b.call("PUT", base + "/movement", "[1]").body == "send the controls to set");
    CHECK(b.call("PUT", base + "/movement", "{\"controls\":[]}").body == "send the controls to set");
    CHECK(b.call("PUT", base + "/movement", "{\"controls\":{\"tail\":null}}").body == "unknown movement: tail");
    CHECK(b.call("PUT", base + "/movement", "{\"controls\":{\"arm_left\":{\"param\":\"  \"}}}").body ==
          "Left arm needs one of the character's parameters");
    CHECK(b.call("PUT", base + "/movement", "{\"controls\":{\"arm_left\":\"ParamArmLA\"}}").body ==
          "Left arm needs one of the character's parameters");
    CHECK(b.call("PUT", base + "/movement", "{\"controls\":{\"arm_left\":{\"param\":\"ParamTail\"}}}").body ==
          "this character has no parameter called ParamTail");
    CHECK(b.call("GET", "/api/characters/nobody/movement").status == 404);

    // Back to automatic: the character file's own again.
    const std::string saved_key = b.device->stage_key(id);
    CHECK(b.json_of(b.call("DELETE", base + "/movement"))["ok"].boolean(false));
    CHECK(b.json_of(b.call("GET", base + "/movement"))["saved"].size() == 0);
    CHECK(b.device->stage_key(id) != saved_key);
    CHECK(json::dump(b.device->movement_map(id)) == json::dump(b.device->movement_map(id, false)));

    // Trying it on the screen: a setting held for a moment (within its range), a gesture, everything handed back.
    CHECK(b.json_of(b.call("POST", "/api/stage/preview", "{\"set\":{\"ParamArmLA\":50},\"ease\":5}"))["ok"].boolean(false));
    CHECK(b.lines.has("{\"set\":{\"ParamArmLA\":10},\"ease\":2}"));
    REQUIRE(b.call("POST", "/api/stage/preview", "{\"set\":{\"ParamArmLA\":-4.5}}").status == 200);
    CHECK(b.lines.has("{\"set\":{\"ParamArmLA\":-4.5},\"ease\":0.3}"));
    REQUIRE(b.call("POST", "/api/stage/preview", "{\"set\":{\"ParamArmLA\":null},\"ease\":0.4}").status == 200);
    CHECK(b.lines.has("{\"set\":{\"ParamArmLA\":null},\"ease\":0.4}"));
    REQUIRE(b.call("POST", "/api/stage/preview", "{\"gesture\":\"wave\"}").status == 200);
    CHECK(b.lines.has("{\"gesture\":\"wave\"}"));
    REQUIRE(b.call("POST", "/api/stage/preview", "{\"clear\":true}").status == 200);
    CHECK(b.lines.has("{\"clear\":true,\"ease\":0.3}"));
    CHECK(b.call("POST", "/api/stage/preview", "[1]").body == "send set, gesture or clear");
    CHECK(b.call("POST", "/api/stage/preview", "{\"clear\":false}").body == "send set, gesture or clear");
    CHECK(b.call("POST", "/api/stage/preview", "{\"set\":{}}").body == "set names up to 8 parameters");
    CHECK(b.call("POST", "/api/stage/preview",
                 "{\"set\":{\"a\":1,\"b\":1,\"c\":1,\"d\":1,\"e\":1,\"f\":1,\"g\":1,\"h\":1,\"i\":1}}").body ==
          "set names up to 8 parameters");
    CHECK(b.call("POST", "/api/stage/preview", "{\"set\":{\"ParamTail\":1}}").body == "the character has no parameter called ParamTail");
    CHECK(b.call("POST", "/api/stage/preview", "{\"set\":{\"ParamArmLA\":\"1\"}}").body == "ParamArmLA needs a number");
    CHECK(b.call("POST", "/api/stage/preview", "{\"gesture\":\"fly\"}").body == "this character cannot make that gesture");
}

// The controls a stage shows a character with, from its "ready" event: control -> {param, min, max}.
void stage_controls(core::Device& device, const std::string& id, bool with_owners, bool& fitted, std::map<std::string, Value>& out) {
    std::string data, library_text, error;
    out.clear();
    fitted = false;
    REQUIRE(device.characters.read(id, "visual/lite.lpup", data));
    auto puppet = Puppet::load(std::vector<uint8_t>(data.begin(), data.end()), error);
    REQUIRE(puppet);
    REQUIRE(host::read_text(check::shared("stage/motions/library.json"), library_text));
    Library library;
    REQUIRE(Library::parse(library_text, library, error));
    Stage stage(*puppet, std::move(library));
    fitted = stage.set_mapping(device.movement_map(id, with_owners), error);
    Value ready;
    stage.on_event = [&](const std::string& line) {
        if (line.find("\"event\":\"ready\"") != std::string::npos) json::parse(line, ready);
    };
    stage.ready(1024, 600);
    for (const auto& c : ready["controls"].items()) out[c["control"].string()] = c;
}

TEST(movement_settings_reach_the_stage_and_never_stop_the_character_showing) {
    Bench b("lite-movement-stage");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    const std::string id = "test-character";
    bool fitted = false;
    // The character file's own: its head turn on ParamAngleX from -30 to 30, no smile.
    std::map<std::string, Value> controls;
    stage_controls(*b.device, id, true, fitted, controls);
    REQUIRE(fitted && controls.count("head_yaw"));
    CHECK(controls["head_yaw"]["min"].number() == -30 && controls["head_yaw"]["max"].number() == 30);
    CHECK(!controls.count("smile"));
    // The owner's over them: the head turn reversed (its whole range, as Standard's), the arm on the same setting,
    // the breathing switched off.
    Value saved = Value::make_object(), change = Value::make_object();
    Value turn = Value::make_object(), arm = Value::make_object();
    turn.set("param", Value::make_string("ParamAngleX"));
    turn.set("invert", Value::make_bool(true));
    arm.set("param", Value::make_string("ParamAngleX"));
    saved.set("head_yaw", turn);
    saved.set("arm_left", arm);
    saved.set("breath", Value());
    change.set("controls", saved);
    b.device->characters.set_device_settings(id, change);
    stage_controls(*b.device, id, true, fitted, controls);
    REQUIRE(fitted && controls.count("head_yaw") && controls.count("arm_left"));
    CHECK(controls["head_yaw"]["min"].number() > controls["head_yaw"]["max"].number());
    CHECK(controls["arm_left"]["param"].string() == "ParamAngleX");
    CHECK(!controls.count("breath"));
    // Settings that do not fit the character (its puppet replaced since): not used; the file's own are.
    arm.set("param", Value::make_string("ParamTail"));
    saved.set("arm_left", arm);
    change.set("controls", saved);
    b.device->characters.set_device_settings(id, change);
    stage_controls(*b.device, id, true, fitted, controls);
    CHECK(!fitted);
    stage_controls(*b.device, id, false, fitted, controls);
    CHECK(fitted && controls["head_yaw"]["min"].number() == -30);
    CHECK(!controls.count("arm_left") || controls["arm_left"]["param"].string() != "ParamAngleX");
}

TEST(web_how_much_of_the_character_shows_is_chosen_for_it) {
    Bench b("lite-web-shot");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    const std::string id = "test-character", base = "/api/characters/" + id;
    // The whole figure until something else is chosen, as Standard shows a 2D character.
    CHECK(b.device->shot(id) == "full" && b.device->shot("") == "full");
    Value saved = b.json_of(b.call("PUT", base + "/shot", "{\"shot\":\"bust\"}"));
    CHECK(saved["ok"].boolean(false) && saved["shot"].string() == "bust");
    CHECK(b.device->shot(id) == "bust");
    CHECK(b.json_of(b.call("GET", base + "/persona"))["device"]["shot"].string() == "bust");
    // On the screen now: the camera is told at once (and eases there).
    CHECK(b.lines.has("{\"shot\":\"bust\"}"));
    // Refused, in Standard's words; what was chosen stays.
    CHECK(b.call("PUT", base + "/shot", "{\"shot\":\"wide\"}").body == "shot is one of: upper, bust, full");
    CHECK(b.call("PUT", base + "/shot", "{\"shot\":1}").body == "shot is one of: upper, bust, full");
    CHECK(b.call("PUT", base + "/shot", "[\"bust\"]").body == "send the shot");
    CHECK(b.call("PUT", "/api/characters/nobody/shot", "{\"shot\":\"bust\"}").status == 404);
    CHECK(b.device->shot(id) == "bust");
    // A value that is not a shot (written by hand, say) is the whole figure.
    Value odd = Value::make_object();
    odd.set("shot", Value::make_string("wide"));
    b.device->characters.set_device_settings(id, odd);
    CHECK(b.device->shot(id) == "full");
}

TEST(web_clones_a_voice_for_a_character_as_standard_does) {
    Bench b("lite-web-clone");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    const std::string base = "/api/characters/test-character";
    const std::string wav = std::string("RIFF\0\0\0\0WAVEfmt ", 16) + std::string(2000, '\x11');
    std::vector<std::string> urls;
    b.net.set([&urls](const Request& r) -> FakeNet::Canned {
        urls.push_back(r.url);
        if (r.url.find("cartesia") != std::string::npos) return {200, {"{\"id\":\"ca-new-voice\"}"}};
        return {401, {"{\"detail\":{\"message\":\"Invalid API key\"}}"}};
    });
    // The services, and whether a key is kept for each, for the page.
    Value persona = b.json_of(b.call("GET", base + "/persona"));
    REQUIRE(persona["cloning_providers"].size() == 5);
    CHECK(persona["cloning_providers"][0]["id"].string() == "elevenlabs" && !persona["cloning_providers"][0]["has_key"].boolean(true));
    CHECK(persona["cloning_providers"][3]["max_mb"].number() == 12 && persona["cloning_providers"][1]["languages"].boolean(false));
    // Refused before anything is sent, in Standard's words.
    CHECK(b.call("POST", base + "/voice?provider=bark", wav).body == "unknown voice cloning service: bark");
    CHECK(b.call("POST", base + "/voice?provider=cartesia", wav).body == "set a Cartesia key first (under AI services)");
    REQUIRE(b.call("PUT", "/api/keys/cartesia", "{\"value\":\"sk-cartesia-not-real-0123\"}").status == 200);
    REQUIRE(b.call("PUT", "/api/keys/elevenlabs", "{\"value\":\"sk-eleven-not-real-0123\"}").status == 200);
    CHECK(b.json_of(b.call("GET", base + "/persona"))["cloning_providers"][1]["has_key"].boolean(false));
    CHECK(b.call("POST", base + "/voice?provider=cartesia", "not audio").body == "send a WAV, MP3, M4A, OGG, FLAC or WebM audio recording");
    CHECK(b.call("POST", base + "/voice?provider=cartesia", std::string("\0\0\0\x20" "ftypM4A ", 12) + "xx").body ==
          "Cartesia accepts WAV, MP3, OGG, FLAC, WEBM recordings for voice cloning (got M4A)");
    CHECK(b.call("POST", base + "/voice?provider=cartesia&use_package_sample=1").body == "this character has no voice sample of its own");
    // More than the device sends (a long recording, though the service would take it).
    std::string long_one = wav;
    long_one.resize(cloning::kMaxSample + 1, '\x11');
    CHECK(b.call("POST", base + "/voice?provider=cartesia", long_one).body ==
          "the device sends recordings of up to 8 MB for cloning: a shorter one, or an MP3, is enough");
    CHECK(urls.empty());
    // The service's own refusal: a bad gateway, in Standard's words, the key nowhere in them.
    const auto refused = b.call("POST", base + "/voice?provider=elevenlabs", wav);
    CHECK(refused.status == 502 && refused.body == "ElevenLabs refused the key (401). Check the key in Settings.");
    // Made: the character speaks with it from now on.
    const auto made = b.call("POST", base + "/voice?provider=cartesia&language=pt_BR", wav);
    REQUIRE(made.status == 200);
    const Value v = b.json_of(made);
    CHECK(v["voice"].string() == "ca-new-voice" && v["provider"].string() == "cartesia");
    const Value device = b.json_of(b.call("GET", base + "/persona"))["device"];
    CHECK(device["voice"].string() == "ca-new-voice" && device["voice_provider"].string() == "cartesia");
    CHECK(urls.size() == 2 && urls.back() == "https://api.cartesia.ai/voices/clone");
    // With no service named: the voice service in use if it clones, else ElevenLabs.
    urls.clear();
    CHECK(b.call("POST", base + "/voice", wav).status == 502 && urls.size() == 1 &&
          urls[0] == "https://api.elevenlabs.io/v1/voices/add");
}

TEST(web_backs_up_what_the_owner_made_and_puts_it_on_another_device) {
    std::string zip, disposition;
    {
        Bench a("lite-backup-from");
        REQUIRE(a.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
        REQUIRE(a.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
        REQUIRE(a.call("PUT", "/api/characters/test-character/persona", "{\"persona\":\"You are Pip, braver now.\",\"voice\":\"nova\"}").status == 200);
        REQUIRE(a.call("PUT", "/api/settings", "{\"volume\":0.35,\"timezone\":\"Australia/Perth\"}").status == 200);
        REQUIRE(a.call("PUT", "/api/keys/openai", "{\"value\":\"sk-test-not-real-0123456789\"}").status == 200);
        // What it remembers, as its memory keeps it; and a file there that is not one of the memory's.
        const std::string memory = a.folder + "/data/memory/test-character";
        REQUIRE(files::make_dirs(memory + "/archive"));
        REQUIRE(files::write(memory + "/notes.md", "Sam likes tea.\n"));
        REQUIRE(files::write(memory + "/archive/2026-10.jsonl", "{\"role\":\"user\",\"content\":\"hello\"}\n"));
        REQUIRE(files::write(memory + "/stray.txt", "not the memory's"));
        const auto got = a.call("GET", "/api/backup");
        REQUIRE(got.status == 200);
        CHECK(got.type == "application/zip");
        for (const auto& [name, value] : got.headers)
            if (name == "Content-Disposition") disposition = value;
        zip = got.body;
    }
    CHECK(disposition == "attachment; filename=\"companion-backup-20261102.zip\"");
    const auto in = unzip(zip);
    for (const char* name : {"backup.json", "settings.json", "characters/test-character.char", "characters/test-character/device.json",
                             "memory/test-character/notes.md", "memory/test-character/archive/2026-10.jsonl"})
        CHECK(in.count(name) == 1);
    CHECK(in.count("memory/test-character/stray.txt") == 0);
    // Never in it, anywhere: in none of its files, nor in the files of the character files in it.
    auto holds = [&](const std::string& what) {
        for (const auto& [name, bytes] : in) {
            if (bytes.find(what) != std::string::npos) return true;
            if (name.size() > 5 && name.compare(name.size() - 5, 5, ".char") == 0)
                for (const auto& [inner, b] : unzip(bytes))
                    if (b.find(what) != std::string::npos) return true;
        }
        return false;
    };
    CHECK(!holds("sk-test-not-real"));
    CHECK(!holds("long enough"));
    CHECK(holds("You are Pip, braver now."));   // (the search finds what is there)
    // Compressed as Standard's are: the character file in it about as small as the one sent (its puppet is 190 KB).
    CHECK(zip.size() < 2 * character_file("good.char").size());
    Value info;
    REQUIRE(json::parse(in.at("backup.json"), info));
    CHECK(info["product"].string() == "companion-lite" && info["format"].number() == 1 && info["active"].string() == "test-character");
    REQUIRE(info["characters"].size() == 1);
    CHECK(info["characters"][0]["id"].string() == "test-character" && info["characters"][0]["memory_files"].number() >= 2);

    // Onto a new device, with its own password.
    Bench b("lite-backup-to");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"another one\"}").status == 200);
    const auto put = b.call("PUT", "/api/backup", zip);
    REQUIRE(put.status == 200);
    const Value done = b.json_of(put);
    REQUIRE(done["characters"].size() == 1);
    CHECK(done["characters"][0]["id"].string() == "test-character" && done["skipped"].size() == 0);
    const Value list = b.json_of(b.call("GET", "/api/characters"));
    CHECK(list["active"].string() == "test-character" && list["characters"].size() == 1);
    const Value persona = b.json_of(b.call("GET", "/api/characters/test-character/persona"));
    CHECK(persona["persona"].string() == "You are Pip, braver now." && persona["device"]["voice"].string() == "nova");
    const Value settings = b.json_of(b.call("GET", "/api/settings"));
    // (Near, not equal: a 32-bit x87 build compares the literal at 80 bits.)
    CHECK(std::abs(settings["volume"].number() - 0.35) < 1e-12 && settings["timezone"].string() == "Australia/Perth");
    CHECK(!b.json_of(b.call("GET", "/api/keys"))["openai"].boolean(true));   // put in again by the owner
    std::string notes, month;
    CHECK(files::read(b.folder + "/data/memory/test-character/notes.md", notes) && notes == "Sam likes tea.\n");
    CHECK(files::read(b.folder + "/data/memory/test-character/archive/2026-10.jsonl", month) && month.find("hello") != std::string::npos);
    CHECK(!files::exists(b.folder + "/data/memory/test-character/stray.txt"));
    bool told = false;   // the page hears of it
    const Value heard = b.json_of(b.call("GET", "/api/events?since=0"));
    for (const auto& e : heard["events"].items())
        told = told || (e["kind"].string() == "backup" && e["data"]["did"].string() == "restored" &&
                        e["data"]["characters"].size() == 1 && e["data"]["characters"][0].string() == "test-character");
    CHECK(told);
    b.cookie.clear();   // its own password still, not the other device's
    CHECK(b.call("POST", "/api/login", "{\"password\":\"long enough\"}").status == 401);
    CHECK(b.call("POST", "/api/login", "{\"password\":\"another one\"}").status == 200);

    // Refused, in Standard's words, with nothing put on the device.
    const std::string lite = "{\"format\":1,\"product\":\"companion-lite\",\"characters\":[{\"id\":\"test-character\"}]}";
    CHECK(b.call("PUT", "/api/backup", "not a zip at all").body == "this is not a backup file");
    CHECK(b.call("PUT", "/api/backup", backup_of("{\"format\":1,\"product\":\"companion\",\"characters\":[]}")).body ==
          "this backup is not from this kind of device, or is from a newer one");
    CHECK(b.call("PUT", "/api/backup", backup_of("{\"format\":2,\"product\":\"companion-lite\"}")).status == 400);
    for (const char* name : {"memory/test-character/../../secrets.json", "memory/someone-else/notes.md", "memory/test-character/stray.txt",
                             "characters/someone-else.char", "console-password", "secrets.json"}) {
        const auto refused = b.call("PUT", "/api/backup", backup_of(lite, {{name, "{}"}}));
        CHECK(refused.status == 400 && refused.body == std::string("the backup holds something a backup does not (") + name + "); it was refused");
    }
    // Squeezed too far (what a zip bomb looks like): refused before anything is unpacked.
    std::string bomb = backup_of(lite, {{"settings.json", "{}"}});
    const size_t central = bomb.rfind(std::string("\x50\x4b\x01\x02", 4));
    REQUIRE(central != std::string::npos);
    bomb[central + 10] = 8;   // deflated, it says...
    bomb[central + 24] = 0x40;   // ...to a million bytes, from 2
    bomb[central + 25] = 0x42;
    bomb[central + 26] = 0x0f;
    CHECK(b.call("PUT", "/api/backup", bomb).body == "the backup is suspiciously compressed; it was refused");
    std::string still;
    CHECK(files::read(b.folder + "/data/memory/test-character/notes.md", still) && still == "Sam likes tea.\n");
    // Settings only through their own checks, and only those this device has.
    const auto odd = b.call("PUT", "/api/backup", backup_of("{\"format\":1,\"product\":\"companion-lite\",\"characters\":[]}",
                                                          {{"settings.json", "{\"timezone\":\"not a zone!\",\"not_a_setting\":1}"}}));
    REQUIRE(odd.status == 200);
    const Value skipped = b.json_of(odd)["skipped"];
    REQUIRE(skipped.size() == 1);
    CHECK(skipped[0].string() == "settings: timezone must be a time zone's name, such as Australia/Perth");
    CHECK(b.json_of(b.call("GET", "/api/settings"))["timezone"].string() == "Australia/Perth");
}

TEST(web_backgrounds_as_standards_are) {
    Bench b("lite-web-backgrounds");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters?replace=1", character_file("good.char")).status == 200);
    // Every choice, with the device's own (the time of day, as it comes).
    Value list = b.json_of(b.call("GET", "/api/backgrounds"));
    CHECK(list["default"]["choice"].string() == "auto" && list["active"].string() == "test-character");
    CHECK(list["pictures"].size() == 3 + 8 + 6 && list["pictures"][3]["id"].string() == "studio");
    // A picture of the owner's (as the page sends it: a JPEG made in the browser), then chosen.
    std::vector<uint8_t> px(800 * 600 * 3, 140);
    std::string jpeg;
    REQUIRE(host::write_jpeg_bytes(800, 600, px, jpeg));
    const auto added = b.call("POST", "/api/backgrounds?title=The%20garden", jpeg);
    REQUIRE(added.status == 200);
    const std::string id = b.json_of(added)["added"].string();
    CHECK(id.rfind("my_the_garden_", 0) == 0 && b.json_of(added)["pictures"].size() == 18);
    const auto thumb = b.call("GET", "/api/backgrounds/" + id + "/thumb");
    CHECK(thumb.status == 200 && thumb.type == "image/jpeg" && thumb.body == jpeg);
    CHECK(b.call("GET", "/api/backgrounds/nonsense/thumb").body == "no such background");
    CHECK(b.call("POST", "/api/backgrounds", "not a picture").status == 400);
    const auto chosen = b.call("PUT", "/api/backgrounds/default", "{\"choice\":\"photos\",\"dim\":0.3,\"every\":5}");
    REQUIRE(chosen.status == 200);
    CHECK(b.json_of(chosen)["default"]["choice"].string() == "photos" && b.json_of(chosen)["default"]["every"].number() == 5);
    CHECK(b.call("PUT", "/api/backgrounds/default", "{\"choice\":\"mars\"}").body == "there is no background called mars");
    CHECK(b.call("PUT", "/api/backgrounds/default", "{\"dim\":2}").status == 400);
    // A character's own.
    CHECK(b.json_of(b.call("GET", "/api/characters/test-character/background"))["choice"].string() == "default");
    const auto own = b.call("PUT", "/api/characters/test-character/background", "{\"choice\":\"room\",\"dim\":0.2}");
    CHECK(own.status == 200 && b.json_of(own)["choice"].string() == "room");
    const Value back = b.json_of(b.call("GET", "/api/characters/test-character/background"));
    CHECK(back["choice"].string() == "room" && std::abs(back["dim"].number() - 0.2) < 1e-12);   // (near: x87 builds)
    CHECK(b.call("PUT", "/api/characters/test-character/background", "{\"choice\":\"mars\"}").body == "there is no background called mars");
    CHECK(b.call("PUT", "/api/characters/test-character/background", "{\"dim\":0.9}").body == "dim is a number from 0 to 0.8");
    CHECK(b.call("GET", "/api/characters/nobody/background").status == 404);
    // Removed: gone; a built-in one cannot be.
    CHECK(b.call("DELETE", "/api/backgrounds/" + id).status == 200);
    CHECK(b.json_of(b.call("GET", "/api/backgrounds"))["pictures"].size() == 17);
    CHECK(b.call("DELETE", "/api/backgrounds/studio").body == "no such background of yours");
}


TEST(web_the_wake_word_says_what_it_listens_for) {
    Bench b("lite-web-wake");
    REQUIRE(b.call("POST", "/api/setup", "{\"password\":\"long enough\"}").status == 200);
    REQUIRE(b.call("POST", "/api/characters", character_file("good.char")).status == 200);
    // Off, as Standard's starts: nothing listened for.
    Value w = b.json_of(b.call("GET", "/api/status"))["wake_word"];
    CHECK(w["words"].size() == 0 && !w["ready"].boolean(true) && w["error"].string().empty());
    // On: "hey", "hi" and "hello" before the character's first name; this bench has no speech model, so it says why
    // it cannot listen, as Standard's page shows it, and says so once in what is happening.
    REQUIRE(b.call("PUT", "/api/settings", "{\"wake_word\":{\"on\":true}}").status == 200);
    w = b.json_of(b.call("GET", "/api/status"))["wake_word"];
    REQUIRE(w["words"].size() == 3);
    CHECK(w["words"][0].string() == "Hey Test" && w["words"][1].string() == "Hi Test" && w["words"][2].string() == "Hello Test");
    CHECK(!w["ready"].boolean(true) && w["error"].string() == "the wake-word model is not on this device");
    b.call("GET", "/api/status");
    int said = 0;
    const Value events = b.json_of(b.call("GET", "/api/events"));   // kept: the loop reads inside it
    for (const Value& e : events["events"].items())
        said += e["kind"].string() == "error" && e["data"]["message"].string() == "the wake word cannot listen: the wake-word model is not on this device";
    CHECK(said == 1);
    // The owner's own words, as they typed them; and the settings' own checks (Standard's).
    REQUIRE(b.call("PUT", "/api/settings", "{\"wake_word\":{\"phrase\":\"  ok   computer \",\"sensitivity\":\"high\"}}").status == 200);
    w = b.json_of(b.call("GET", "/api/status"))["wake_word"];
    CHECK(w["words"].size() == 1 && w["words"][0].string() == "Ok Computer");
    CHECK(b.call("PUT", "/api/settings", "{\"wake_word\":{\"sensitivity\":\"extreme\"}}").status == 400);
    CHECK(b.call("PUT", "/api/settings", "{\"wake_word\":{\"phrase\":\"hey mika2\"}}").status == 400);
    // Off again: nothing.
    REQUIRE(b.call("PUT", "/api/settings", "{\"wake_word\":{\"on\":false}}").status == 200);
    CHECK(b.json_of(b.call("GET", "/api/status"))["wake_word"]["words"].size() == 0);
}
