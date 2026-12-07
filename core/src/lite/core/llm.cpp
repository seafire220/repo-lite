#include "lite/core/llm.hpp"

#include <algorithm>
#include <cstdio>

#include "lite/json.hpp"

namespace lite::core {

namespace {

const char* const FALLBACK_BETA = "server-side-fallback-2026-07-01";
const char* const FALLBACK_MODELS[] = {"claude-fable-5-2", "claude-fable-5-1", "claude-opus-5-5", "claude-opus-5",
                                       "claude-sonnet-5-5"};
const char* const EFFORTS[] = {"low", "medium", "high", "xhigh", "max"};

std::string trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return std::string(s);
}

std::string number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

std::string messages_json(const std::vector<Message>& messages, const std::string* system) {
    std::string out = "[";
    bool first = true;
    if (system) {
        out += "{\"role\":\"system\",\"content\":" + json::quote(*system) + "}";
        first = false;
    }
    for (const Message& m : messages) {
        if (!first) out += ",";
        first = false;
        out += "{\"role\":" + json::quote(m.role) + ",\"content\":" + json::quote(m.content) + "}";
    }
    return out + "]";
}

}  // namespace

std::string Request::describe() const { return method + " " + url + " (" + std::to_string(body.size()) + " bytes)"; }

void SseReader::line(std::string_view l, const std::function<void(std::string_view)>& on_data) {
    if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
    if (l.substr(0, 5) == "data:") on_data(trim(l.substr(5)));
}

void SseReader::feed(std::string_view bytes, const std::function<void(std::string_view)>& on_data) {
    buffer_.append(bytes);
    size_t start = 0;
    for (size_t nl; (nl = buffer_.find('\n', start)) != std::string::npos; start = nl + 1)
        line(std::string_view(buffer_).substr(start, nl - start), on_data);
    buffer_.erase(0, start);
}

void SseReader::finish(const std::function<void(std::string_view)>& on_data) {
    if (!buffer_.empty()) line(buffer_, on_data);
    buffer_.clear();
}

std::string ThinkFilter::feed(std::string_view piece) {
    static const std::string OPEN = "<think>", CLOSE = "</think>";
    buffer_.append(piece);
    std::string out;
    for (;;) {
        if (inside_) {
            size_t end = buffer_.find(CLOSE);
            if (end == std::string::npos) {
                if (buffer_.size() > CLOSE.size() - 1) buffer_.erase(0, buffer_.size() - (CLOSE.size() - 1));
                return out;
            }
            buffer_.erase(0, end + CLOSE.size());
            buffer_.erase(0, buffer_.find_first_not_of(" \t\r\n") == std::string::npos ? buffer_.size() : buffer_.find_first_not_of(" \t\r\n"));
            inside_ = false;
            continue;
        }
        size_t start = buffer_.find(OPEN), close = buffer_.find(CLOSE);
        if (close != std::string::npos && (start == std::string::npos || close < start)) {
            // Thinking that began without its opening tag: before anything was said, it all goes.
            if (!said_ && out.empty()) {
                buffer_.erase(0, close + CLOSE.size());
                size_t keep = buffer_.find_first_not_of(" \t\r\n");
                buffer_.erase(0, keep == std::string::npos ? buffer_.size() : keep);
            } else {
                out += buffer_.substr(0, close);
                buffer_.erase(0, close + CLOSE.size());
            }
            continue;
        }
        if (start != std::string::npos) {
            out += buffer_.substr(0, start);
            buffer_.erase(0, start + OPEN.size());
            inside_ = true;
            continue;
        }
        // Keep back what could be the start of a tag.
        size_t keep = 0;
        for (size_t k = 1; k <= std::min(CLOSE.size() - 1, buffer_.size()); ++k) {
            std::string_view tail = std::string_view(buffer_).substr(buffer_.size() - k);
            if (std::string_view(OPEN).substr(0, k) == tail || std::string_view(CLOSE).substr(0, k) == tail) keep = k;
        }
        out += buffer_.substr(0, buffer_.size() - keep);
        buffer_.erase(0, buffer_.size() - keep);
        if (out.find_first_not_of(" \t\r\n") != std::string::npos) said_ = true;
        return out;
    }
}

std::string ThinkFilter::flush() {
    std::string rest = inside_ ? std::string() : buffer_;
    buffer_.clear();
    return rest;
}

Outcome status_error(std::string_view service, int status, std::string_view body) {
    std::string detail;
    json::Value data;
    if (json::parse(body, data)) {
        const json::Value& err = data.is_object() && data.find("error") ? data["error"] : data;
        if (err.is_object()) {
            for (const char* key : {"message", "detail", "title"}) {
                const json::Value& v = err[key];
                if (v.is_string() && !v.string().empty()) {
                    detail = v.string();
                    break;
                }
                if (v.is_object() && v["message"].is_string()) {
                    detail = v["message"].string();
                    break;
                }
            }
        } else if (err.is_string()) {
            detail = err.string();
        }
    } else {
        detail = std::string(body.substr(0, 200));
    }
    std::string s(service), code = std::to_string(status);
    if (status == 401 || status == 403) return {false, s + " refused the key (" + code + "). Check the key in Settings.", false};
    if (status == 404) return {false, s + " does not know that model or address (404). " + detail, false};
    if (status == 429) return {false, s + " is rate-limiting or out of credit (429). " + detail, true};
    if (status >= 500) return {false, trim(s + " had a server error (" + code + "). " + detail.substr(0, 200)), true};
    return {false, s + " refused the request (" + code + "). " + detail, false};
}

OpenAICompatible::OpenAICompatible(std::string base_url, std::string key, std::string model, float temperature,
                                   int max_tokens, std::string service)
    : base_url_(std::move(base_url)),
      key_(std::move(key)),
      model_(std::move(model)),
      service_(std::move(service)),
      temperature_(temperature),
      max_tokens_(max_tokens) {
    while (!base_url_.empty() && base_url_.back() == '/') base_url_.pop_back();
}

Request OpenAICompatible::request(std::string_view system, const std::vector<Message>& messages) const {
    Request r;
    r.url = base_url_ + "/chat/completions";
    r.headers.emplace_back("Content-Type", "application/json");
    if (!key_.empty()) r.headers.emplace_back("Authorization", "Bearer " + key_);
    std::string sys(system);
    r.body = "{\"model\":" + json::quote(model_) + ",\"messages\":" + messages_json(messages, &sys) +
             ",\"stream\":true,\"max_tokens\":" + std::to_string(max_tokens_) + ",\"temperature\":" + number(temperature_) + "}";
    return r;
}

bool OpenAICompatible::models_request(Request& r) const {
    r = Request();
    r.method = "GET";
    r.url = base_url_ + "/models";
    if (!key_.empty()) r.headers.emplace_back("Authorization", "Bearer " + key_);
    return true;
}

// Standard's: the "id" of each of "data" (OpenAI and the services that copy its API, Ollama's among them).
bool LanguageModel::read_models(std::string_view body, std::vector<std::string>& names) const {
    names.clear();
    json::Value v;
    if (!json::parse(body, v) || !v.is_object()) return false;
    for (const auto& m : v["data"].items())
        if (m["id"].is_string() && !m["id"].string().empty()) names.push_back(m["id"].string());
    std::sort(names.begin(), names.end());
    return true;
}

void OpenAICompatible::begin() {
    sse_ = SseReader();
    thinking_ = ThinkFilter();
    outcome_ = Outcome();
    done_ = false;
}

void OpenAICompatible::data(std::string_view d, const std::function<void(std::string_view)>& on_text) {
    if (done_ || !outcome_.ok) return;
    if (d == "[DONE]") {
        done_ = true;
        return;
    }
    json::Value event;
    if (!json::parse(d, event)) return;
    if (const json::Value* error = event.find("error")) {
        std::string what = error->is_object() && (*error)["message"].is_string() ? (*error)["message"].string() : "an error";
        outcome_ = {false, service_ + ": " + what, true};
        return;
    }
    for (const auto& choice : event["choices"].items()) {
        const json::Value& piece = choice["delta"]["content"];
        if (piece.is_string() && !piece.string().empty()) {
            std::string said = thinking_.feed(piece.string());
            if (!said.empty()) on_text(said);
        }
    }
}

bool OpenAICompatible::feed(std::string_view bytes, const std::function<void(std::string_view)>& on_text) {
    sse_.feed(bytes, [&](std::string_view d) { data(d, on_text); });
    return outcome_.ok;
}

Outcome OpenAICompatible::finish(const std::function<void(std::string_view)>& on_text) {
    sse_.finish([&](std::string_view d) { data(d, on_text); });
    if (outcome_.ok) {
        std::string rest = thinking_.flush();
        if (!rest.empty()) on_text(rest);
    }
    return outcome_;
}

Anthropic::Anthropic(std::string key, std::string model, int max_tokens, std::string effort, bool web_search)
    : key_(std::move(key)),
      model_(model.empty() ? default_model : std::move(model)),
      effort_(std::find(std::begin(EFFORTS), std::end(EFFORTS), effort) != std::end(EFFORTS) ? std::move(effort) : "low"),
      max_tokens_(std::max(64, max_tokens)),
      web_search_(web_search) {}

Request Anthropic::request(std::string_view system, const std::vector<Message>& messages) const {
    // The conversation must start with the user; a greeting the character spoke first is left out.
    std::vector<Message> sent(messages);
    while (!sent.empty() && sent.front().role != "user") sent.erase(sent.begin());
    bool fallback = std::find(std::begin(FALLBACK_MODELS), std::end(FALLBACK_MODELS), model_) != std::end(FALLBACK_MODELS);
    Request r;
    r.url = "https://api.anthropic.com/v1/messages";
    r.headers.emplace_back("content-type", "application/json");
    r.headers.emplace_back("x-api-key", key_);
    r.headers.emplace_back("anthropic-version", "2023-06-01");
    if (fallback) r.headers.emplace_back("anthropic-beta", FALLBACK_BETA);
    r.body = "{\"model\":" + json::quote(model_) + ",\"max_tokens\":" + std::to_string(max_tokens_) +
             ",\"system\":" + json::quote(system) + ",\"messages\":" + messages_json(sent, nullptr) +
             ",\"stream\":true,\"output_config\":{\"effort\":" + json::quote(effort_) + "}";
    if (web_search_) r.body += ",\"tools\":[{\"type\":\"web_search_20260209\",\"name\":\"web_search\",\"max_uses\":2}]";
    if (fallback) r.body += ",\"fallbacks\":\"default\"";
    r.body += "}";
    return r;
}

void Anthropic::begin() {
    sse_ = SseReader();
    outcome_ = Outcome();
}

void Anthropic::data(std::string_view d, const std::function<void(std::string_view)>& on_text) {
    if (!outcome_.ok) return;
    json::Value event;
    if (!json::parse(d, event)) return;
    const std::string& type = event["type"].string();
    if (type == "content_block_delta" && event["delta"]["type"].string() == "text_delta") {
        const std::string& text = event["delta"]["text"].string();
        if (!text.empty()) on_text(text);
    } else if (type == "message_delta" && event["delta"]["stop_reason"].string() == "refusal") {
        outcome_ = {false, "the model declined to answer that", false};
    } else if (type == "error") {
        const std::string& kind = event["error"]["type"].string();
        bool busy = kind == "overloaded_error" || kind == "rate_limit_error" || kind == "api_error";
        outcome_ = {false, "Anthropic stopped the reply: " + event["error"]["message"].string(), busy};
    }
}

Outcome Anthropic::refused(int status, std::string_view body) const {
    if (status == 401) return {false, "Anthropic refused the key. Check the key in Settings.", false};
    if (status == 403) return {false, "this Anthropic key may not use " + model_, false};
    if (status == 404) return {false, "Anthropic does not know the model " + model_, false};
    if (status == 429) return {false, "Anthropic is rate-limiting this key; try again shortly", true};
    if (status == 400) {
        json::Value data;
        std::string message = "bad request";
        if (json::parse(body, data) && data["error"]["message"].is_string()) message = data["error"]["message"].string();
        return {false, "Anthropic refused the request: " + message, false};
    }
    return {false, "Anthropic had a server error (" + std::to_string(status) + ")", status >= 500};
}

Outcome Anthropic::unreachable(std::string_view) const { return {false, "Anthropic could not be reached", true}; }

bool Anthropic::feed(std::string_view bytes, const std::function<void(std::string_view)>& on_text) {
    sse_.feed(bytes, [&](std::string_view d) { data(d, on_text); });
    return outcome_.ok;
}

Outcome Anthropic::finish(const std::function<void(std::string_view)>& on_text) {
    sse_.finish([&](std::string_view d) { data(d, on_text); });
    return outcome_;
}

}  // namespace lite::core
