// Web search for characters whose language model has none of its own (the main project's core/companion/search.py,
// ported). Claude searches through Anthropic's own web search; other models ask for a search with a [search ...]
// tag, and the device runs it with the owner's search key (Tavily, which has a free monthly allowance), then gives
// the results back to the model for a short spoken answer.
#pragma once

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

#include "lite/core/llm.hpp"
#include "lite/core/net.hpp"

namespace lite::core {

struct SearchResult {
    std::string title, url, content;
};

// The search request (the key only in its headers), and its results from the reply.
Request tavily_request(std::string_view key, std::string_view query);
Outcome tavily_results(int status, std::string_view body, std::vector<SearchResult>& out);
// The whole search, through the network.
Outcome tavily_search(Net& net, std::string_view key, std::string_view query, std::vector<SearchResult>& out,
                      const std::atomic<bool>& stop);

// The results as a message the model can answer from.
std::string results_for_model(std::string_view query, const std::vector<SearchResult>& results);

}  // namespace lite::core
