// The language model: the buyer's own AI service, its reply streamed in as it is written (the main project's
// core/companion/providers.py and anthropic_llm.py, ported). Nothing here touches the network: a model builds the
// HTTP request to send and reads the reply's bytes as they arrive, so the board's HTTP client (and the tests'
// stand-ins) carry them.
//
// The buyer's key goes only into the request's headers. `Request::describe()`, the only text about a request
// meant for logs, never includes them.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lite::core {

struct Request {
    std::string method = "POST";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;   // may hold the key: never logged
    std::string body;
    std::string describe() const;   // "POST https://api.example.com/v1/chat/completions (1234 bytes)"
};

struct Message {
    std::string role;   // "user" or "assistant"
    std::string content;
};

// Server-sent events: the data of each "data:" line, as bytes arrive in pieces of any size.
class SseReader {
public:
    void feed(std::string_view bytes, const std::function<void(std::string_view)>& on_data);
    void finish(const std::function<void(std::string_view)>& on_data);

private:
    std::string buffer_;
    void line(std::string_view l, const std::function<void(std::string_view)>& on_data);
};

// Leaves a reasoning model's thinking (between <think> and </think>) out of what is said, even when the tags
// arrive split across pieces, or the opening one is missing.
class ThinkFilter {
public:
    std::string feed(std::string_view piece);
    std::string flush();

private:
    std::string buffer_;
    bool inside_ = false, said_ = false;
};

// What became of a reply: finished, or failed with a message for the owner (and whether trying again may help).
struct Outcome {
    bool ok = true;
    std::string message;
    bool retry = false;
};

// The error for an HTTP status the service answered with (its own words included where it gave them).
Outcome status_error(std::string_view service, int status, std::string_view body);

class LanguageModel {
public:
    virtual ~LanguageModel() = default;
    // The request for a reply to the conversation so far.
    virtual Request request(std::string_view system, const std::vector<Message>& messages) const = 0;
    // A new reply starts (the request was sent and the service answered 200).
    virtual void begin() = 0;
    // The reply's bytes as they arrive: words of it to say go to on_text. False once it failed (see outcome()).
    virtual bool feed(std::string_view bytes, const std::function<void(std::string_view)>& on_text) = 0;
    // The reply's end: the last words, and how it went.
    virtual Outcome finish(const std::function<void(std::string_view)>& on_text) = 0;

    // Who answers, in the owner's messages.
    virtual std::string service() const { return "The language model"; }
    // What the conversation fits its instructions and memories into (tokens it reads at once, and a reply's
    // longest), and how long it waits for the first words, in seconds (Standard's FIRST_WORDS_TIMEOUT).
    virtual int context() const { return 32000; }
    virtual int max_tokens() const { return 400; }
    virtual double patience() const { return 20.0; }
    // The error for an HTTP status the service answered with, and for no answer at all.
    virtual Outcome refused(int status, std::string_view body) const { return status_error(service(), status, body); }
    virtual Outcome unreachable(std::string_view why) const {
        return {false, service() + " could not be reached (" + std::string(why) + ")", true};
    }
    // The settings page's List models: the request for the account's models (false for a service without a
    // list), and the models' names from its reply, sorted.
    virtual bool models_request(Request& out) const {
        (void)out;
        return false;
    }
    virtual bool read_models(std::string_view body, std::vector<std::string>& names) const;
};

// Chat completions on any OpenAI-compatible service (OpenAI, Groq, OpenRouter, Gemini's compatible API, a server
// on the owner's computer).
class OpenAICompatible : public LanguageModel {
public:
    OpenAICompatible(std::string base_url, std::string key, std::string model, float temperature = 0.8f,
                     int max_tokens = 400, std::string service = "The language model");
    Request request(std::string_view system, const std::vector<Message>& messages) const override;
    void begin() override;
    bool feed(std::string_view bytes, const std::function<void(std::string_view)>& on_text) override;
    Outcome finish(const std::function<void(std::string_view)>& on_text) override;
    std::string service() const override { return service_; }
    int context() const override { return context_; }
    int max_tokens() const override { return max_tokens_; }
    double patience() const override { return patience_; }
    // A model on the owner's own computer reads less at once and is slower to start (Standard's LOCAL_CONTEXT and
    // LOCAL_PATIENCE: 8192 tokens, 120 seconds).
    void set_context(int tokens) { context_ = tokens > 0 ? tokens : 32000; }
    void set_patience(double seconds) { patience_ = seconds > 0 ? seconds : 20.0; }

    bool models_request(Request& out) const override;

private:
    std::string base_url_, key_, model_, service_;
    float temperature_;
    int max_tokens_;
    int context_ = 32000;
    double patience_ = 20.0;
    SseReader sse_;
    ThinkFilter thinking_;
    Outcome outcome_;
    bool done_ = false;
    void data(std::string_view d, const std::function<void(std::string_view)>& on_text);
};

// Claude, through Anthropic's Messages API, as Standard's adapter asks for it: low effort by default, server-side
// fallback for the models that take it, Anthropic's web search if the owner turned it on.
class Anthropic : public LanguageModel {
public:
    explicit Anthropic(std::string key, std::string model = "", int max_tokens = 400, std::string effort = "low",
                       bool web_search = false);
    Request request(std::string_view system, const std::vector<Message>& messages) const override;
    void begin() override;
    bool feed(std::string_view bytes, const std::function<void(std::string_view)>& on_text) override;
    Outcome finish(const std::function<void(std::string_view)>& on_text) override;
    std::string service() const override { return "Anthropic"; }
    int max_tokens() const override { return max_tokens_; }
    // In the words Standard gives the errors of Anthropic's own library.
    Outcome refused(int status, std::string_view body) const override;
    Outcome unreachable(std::string_view why) const override;
    const std::string& model() const { return model_; }

    static constexpr const char* default_model = "claude-opus-5-5";

private:
    std::string key_, model_, effort_;
    int max_tokens_;
    bool web_search_;
    SseReader sse_;
    Outcome outcome_;
    void data(std::string_view d, const std::function<void(std::string_view)>& on_text);
};

}  // namespace lite::core
