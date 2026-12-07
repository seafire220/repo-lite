#include "lite/core/search.hpp"

#include "lite/core/speech_text.hpp"
#include "lite/json.hpp"

namespace lite::core {

namespace {

constexpr const char* kUrl = "https://api.tavily.com/search";
constexpr int kMaxResults = 4;
constexpr size_t kMaxChars = 1800;

}  // namespace

Request tavily_request(std::string_view key, std::string_view query) {
    Request r;
    r.url = kUrl;
    r.headers.emplace_back("Authorization", "Bearer " + std::string(key));
    r.headers.emplace_back("Content-Type", "application/json");
    const std::u32string q = to_u32(query);
    r.body = "{\"query\":" + json::quote(to_utf8(std::u32string_view(q).substr(0, 300))) +
             ",\"max_results\":" + std::to_string(kMaxResults) +
             ",\"search_depth\":\"basic\",\"include_answer\":false}";
    return r;
}

Outcome tavily_results(int status, std::string_view body, std::vector<SearchResult>& out) {
    out.clear();
    if (status != 200) return status_error("Web search", status, body);
    json::Value data;
    if (!json::parse(body, data)) return {false, "Web search sent a reply that could not be read", true};
    for (const auto& item : data["results"].items()) {
        out.push_back({item["title"].is_string() ? item["title"].string() : "",
                       item["url"].is_string() ? item["url"].string() : "",
                       item["content"].is_string() ? item["content"].string() : ""});
    }
    return {};
}

Outcome tavily_search(Net& net, std::string_view key, std::string_view query, std::vector<SearchResult>& out,
                      const std::atomic<bool>& stop) {
    if (key.empty()) return {false, "no web search key is set", false};
    std::string body;
    const Answer a = fetch(net, tavily_request(key, query), body, stop);
    if (a.status == 0) return {false, "web search could not be reached (" + a.error + ")", true};
    return tavily_results(a.status, body, out);
}

std::string results_for_model(std::string_view query, const std::vector<SearchResult>& results) {
    const std::string q(query);
    if (results.empty()) return "(The web search for \"" + q + "\" found nothing. Say so briefly.)";
    std::string lines;
    size_t used = 0;
    bool first = true;
    for (const auto& item : results) {
        std::u32string text = to_u32("- " + item.title + ": " + py_words(item.content));
        if (used + text.size() > kMaxChars) text = text.substr(0, kMaxChars > used ? kMaxChars - used : 0);
        if (!first) lines += "\n";
        lines += to_utf8(text);
        first = false;
        used += text.size();
        if (used >= kMaxChars) break;
    }
    return "(Web search results for \"" + q + "\":\n" + lines +
           "\nAnswer the person's question from these, in one to three spoken sentences. Do not read out web "
           "addresses.)";
}

}  // namespace lite::core
