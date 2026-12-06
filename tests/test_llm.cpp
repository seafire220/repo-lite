// The language model's requests and streamed replies, against canned replies in the services' own formats, cut
// into pieces at awkward places.
#include <algorithm>

#include "check.hpp"
#include "lite/core/llm.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

namespace {

// Feed a reply in pieces of `size` bytes; returns what was said and the outcome.
std::pair<std::string, Outcome> play(LanguageModel& m, std::string_view reply, size_t size) {
    std::string said;
    auto say = [&](std::string_view t) { said += t; };
    m.begin();
    for (size_t at = 0; at < reply.size(); at += size) m.feed(reply.substr(at, size), say);
    Outcome o = m.finish(say);
    return {said, o};
}

const char* OPENAI_REPLY =
    "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\"}}]}\r\n\r\n"
    "data: {\"choices\":[{\"delta\":{\"content\":\"<think>The user greets\"}}]}\n\n"
    "data: {\"choices\":[{\"delta\":{\"content\":\" me.</thi\"}}]}\n\n"
    "data: {\"choices\":[{\"delta\":{\"content\":\"nk> Hello there! \\u00bfQu\\u00e9 tal?\"}}]}\n\n"
    ": a comment line\n"
    "data: {\"choices\":[{\"delta\":{\"content\":\" Nice <b>day</b>.\"},\"finish_reason\":\"stop\"}]}\n\n"
    "data: [DONE]\n\n"
    "data: {\"choices\":[{\"delta\":{\"content\":\"after the end\"}}]}\n\n";

const char* ANTHROPIC_REPLY =
    "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\"}}\n\n"
    "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi! \"}}\n\n"
    "event: ping\ndata: {\"type\":\"ping\"}\n\n"
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"How are you?\"}}\n\n"
    "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"}}\n\n"
    "event: message_stop\ndata: {\"type\":\"message_stop\"}";

}  // namespace

TEST(llm_openai_compatible_streams_words_without_thinking) {
    OpenAICompatible m("https://api.example.com/v1/", "sk-test-not-real-0123456789abcdef", "a-model", 0.7f, 300);
    for (size_t size : {1, 2, 3, 7, 64, 100000}) {
        auto [said, outcome] = play(m, OPENAI_REPLY, size);
        CHECK(outcome.ok);
        CHECK(said == "Hello there! \xC2\xBFQu\xC3\xA9 tal? Nice <b>day</b>.");
    }
}

TEST(llm_openai_compatible_request_has_the_conversation_and_keeps_the_key_out_of_logs) {
    const std::string key = "sk-test-not-real-0123456789abcdef";
    OpenAICompatible m("https://api.example.com/v1/", key, "a-model", 0.7f, 300);
    Request r = m.request("You are \"Aria\".", {{"user", "Hi"}, {"assistant", "Hello!"}, {"user", "How are you?"}});
    CHECK(r.url == "https://api.example.com/v1/chat/completions");
    json::Value body;
    REQUIRE(json::parse(r.body, body));
    CHECK(body["model"].string() == "a-model" && body["stream"].boolean() && body["max_tokens"].number() == 300);
    CHECK(body["messages"].size() == 4 && body["messages"][0]["role"].string() == "system");
    CHECK(body["messages"][0]["content"].string() == "You are \"Aria\".");
    bool bearer = false;
    for (const auto& [name, value] : r.headers) bearer = bearer || (name == "Authorization" && value == "Bearer " + key);
    CHECK(bearer);
    CHECK(r.describe().find(key) == std::string::npos);
    CHECK(r.body.find(key) == std::string::npos);
    // A server on the owner's computer may need no key: then no Authorization at all.
    OpenAICompatible local("http://192.168.1.20:11434/v1", "", "llama", 0.8f, 400);
    Request lr = local.request("s", {{"user", "x"}});
    CHECK(std::none_of(lr.headers.begin(), lr.headers.end(), [](const auto& h) { return h.first == "Authorization"; }));
}

TEST(llm_openai_compatible_reports_an_error_in_the_stream) {
    OpenAICompatible m("https://api.example.com/v1", "k", "m");
    auto [said, outcome] = play(m, "data: {\"choices\":[{\"delta\":{\"content\":\"Hi\"}}]}\n\ndata: {\"error\":{\"message\":\"overloaded\"}}\n\n", 5);
    CHECK(said == "Hi");
    CHECK(!outcome.ok && outcome.retry && outcome.message.find("overloaded") != std::string::npos);
}

TEST(llm_anthropic_streams_text_deltas) {
    Anthropic m("test-key-not-real", "", 400, "low", false);
    for (size_t size : {1, 5, 33, 100000}) {
        auto [said, outcome] = play(m, ANTHROPIC_REPLY, size);
        CHECK(outcome.ok);
        CHECK(said == "Hi! How are you?");
    }
    auto [said, outcome] = play(m, "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\"}}\n", 4);
    CHECK(!outcome.ok && outcome.message == "the model declined to answer that");
    auto [s2, o2] = play(m, "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n", 9);
    CHECK(!o2.ok && o2.retry);
}

TEST(llm_anthropic_request_as_standards_adapter_asks) {
    Anthropic m("test-key-not-real", "", 400, "medium", true);
    CHECK(m.model() == "claude-opus-5-5");
    Request r = m.request("Be brief.", {{"assistant", "Hello, I'm Aria!"}, {"user", "Hi"}});
    json::Value body;
    REQUIRE(json::parse(r.body, body));
    CHECK(body["messages"].size() == 1 && body["messages"][0]["role"].string() == "user");   // starts with the user
    CHECK(body["system"].string() == "Be brief." && body["stream"].boolean());
    CHECK(body["output_config"]["effort"].string() == "medium");
    CHECK(body["tools"][0]["name"].string() == "web_search");
    CHECK(body["fallbacks"].string() == "default");
    bool beta = false, version = false;
    for (const auto& [name, value] : r.headers) {
        beta = beta || (name == "anthropic-beta" && value == "server-side-fallback-2026-07-01");
        version = version || name == "anthropic-version";
    }
    CHECK(beta && version);
    CHECK(r.describe().find("test-key-not-real") == std::string::npos);
    Anthropic other("k", "claude-haiku-4-5", 10, "extreme", false);
    Request r2 = other.request("s", {{"user", "x"}});
    json::Value b2;
    REQUIRE(json::parse(r2.body, b2));
    CHECK(b2["max_tokens"].number() == 64 && b2["output_config"]["effort"].string() == "low" && !b2.find("fallbacks"));
}

TEST(llm_think_filter_handles_split_and_missing_tags) {
    ThinkFilter f;
    std::string out;
    for (const char* piece : {"Plan: greet.", "</think>", " Hello", " <th", "ink>hidden</think> world"}) out += f.feed(piece);
    out += f.flush();
    // As Standard's: what was already said before a closing tag with no opening one stays said.
    CHECK(out == "Plan: greet. Hello world");
    ThinkFilter g;
    out = g.feed("Hi <thi");
    out += g.feed("nk>secret");
    out += g.flush();
    CHECK(out == "Hi ");
    ThinkFilter h;
    out = h.feed("Let me plan this.");
    out += h.feed("</think>Sure!");
    out += h.flush();
    CHECK(out == "Let me plan this.Sure!");
    ThinkFilter k;   // thinking that began without its opening tag, before anything was said, all goes
    out = k.feed("Let me plan</think> Sure!");
    out += k.flush();
    CHECK(out == "Sure!");   // as Standard's: the first piece was already said
}

TEST(llm_status_errors_say_what_to_do) {
    CHECK(status_error("The language model", 401, "{}").message == "The language model refused the key (401). Check the key in Settings.");
    Outcome rate = status_error("Groq", 429, R"({"error": {"message": "Rate limit reached"}})");
    CHECK(rate.retry && rate.message.find("Rate limit reached") != std::string::npos);
    CHECK(status_error("X", 503, "busy").retry);
    CHECK(!status_error("X", 400, R"({"detail": "bad model"})").retry);
}
