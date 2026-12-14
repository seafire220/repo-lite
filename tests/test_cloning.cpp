// Cloning a voice (cloning.hpp) against Standard's recording (fixtures/cloning.json, made by
// tools/record_standard/record_cloning.py): each case's requests sent as Standard sends them (where, the headers
// with the key, the form's fields or the JSON, the recording by its checksum), what is read from the same replies,
// and the same words when something fails; and Standard's small rules.
#include <regex>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/cloning.hpp"
#include "lite/core/crypto.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

Value fixture() {
    std::string text;
    host::read_text(check::fixture("cloning.json"), text);
    Value v;
    json::parse(text, v);
    return v;
}

std::string unbase64(const std::string& text) {
    std::string out;
    crypto::base64_decode(text, out);
    return out;
}

std::string sha256_hex(std::string_view data) { return crypto::hex(crypto::sha256(data)); }

// The same JSON (members in any order; numbers as numbers).
bool same(const Value& a, const Value& b) {
    if (a.kind() != b.kind()) return false;
    switch (a.kind()) {
        case Value::Kind::Null: return true;
        case Value::Kind::Bool: return a.boolean() == b.boolean();
        case Value::Kind::Number: return a.number() == b.number();
        case Value::Kind::String: return a.string() == b.string();
        case Value::Kind::Array:
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (!same(a[i], b[i])) return false;
            return true;
        case Value::Kind::Object:
            if (a.size() != b.size()) return false;
            for (const auto& [k, v] : a.members())
                if (!b.find(k) || !same(v, b[k])) return false;
            return true;
    }
    return false;
}

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
    return s;
}

// A header's parameter (name="value").
std::string param(const std::string& header, const std::string& name) {
    const size_t at = header.find(name + "=\"");
    if (at == std::string::npos) return "";
    const size_t start = at + name.size() + 2;
    return header.substr(start, header.find('"', start) - start);
}

// The form's parts, as the recording's stand-in read them.
Value read_form(const std::string& content_type, const std::string& body) {
    Value parts = Value::make_array();
    const std::string boundary = "--" + content_type.substr(content_type.find("boundary=") + 9);
    for (size_t at = body.find(boundary); at != std::string::npos;) {
        const size_t start = at + boundary.size();
        if (body.compare(start, 2, "--") == 0) break;
        const size_t head_end = body.find("\r\n\r\n", start);
        const size_t next = body.find("\r\n" + boundary, head_end);
        if (head_end == std::string::npos || next == std::string::npos) break;
        const std::string head = body.substr(start + 2, head_end - start - 2), data = body.substr(head_end + 4, next - head_end - 4);
        std::string disposition, type;
        for (size_t line = 0; line < head.size();) {
            const size_t end = std::min(head.find("\r\n", line), head.size());
            const std::string l = head.substr(line, end - line);
            if (l.rfind("Content-Disposition:", 0) == 0) disposition = l;
            if (l.rfind("Content-Type:", 0) == 0) type = l.substr(13 + (l.size() > 13 && l[13] == ' '));
            line = end + 2;
        }
        Value p = Value::make_object();
        p.set("name", Value::make_string(param(disposition, "name")));
        const std::string filename = param(disposition, "filename");
        if (!filename.empty()) {
            p.set("filename", Value::make_string(filename));
            p.set("content_type", Value::make_string(type));
            p.set("sha256", Value::make_string(sha256_hex(data)));
            p.set("size", Value::make_number(static_cast<double>(data.size())));
        } else {
            p.set("value", Value::make_string(data));
        }
        parts.push(std::move(p));
        at = next + 2;
    }
    return parts;
}

// A request as the recording's stand-in reads it.
Value read_request(const Request& r, const std::string& key) {
    Value out = Value::make_object(), headers = Value::make_object();
    out.set("method", Value::make_string(r.method));
    const size_t host = r.url.find("://");
    const size_t path = host == std::string::npos ? 0 : r.url.find('/', host + 3);
    out.set("path", Value::make_string(path == std::string::npos ? "/" : r.url.substr(path)));
    std::string type;
    for (const auto& [name, value] : r.headers) {
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "authorization" || lower == "xi-api-key" || lower == "cartesia-version")
            headers.set(lower, Value::make_string(replace_all(value, key, "KEY")));
        if (lower == "content-type") type = value;
    }
    const std::string kind = type.substr(0, type.find(';'));
    headers.set("content-type", Value::make_string(kind));
    out.set("headers", std::move(headers));
    if (kind == "multipart/form-data") {
        out.set("form", read_form(type, r.body));
    } else {
        Value data;
        if (!json::parse(r.body, data)) data = Value();
        if (Value* samples = data.is_object() ? data.find("voiceSamples") : nullptr)
            for (auto& s : samples->items()) {
                const std::string audio = unbase64(s["audioData"].string());
                s.erase("audioData");
                s.set("audio_sha256", Value::make_string(sha256_hex(audio)));
            }
        out.set("json", std::move(data));
    }
    return out;
}

// MiniMax's new voice ids end with 8 random hex digits: the recording's are fixed.
const std::regex kMiniMaxId("(c_[A-Za-z0-9_-]+_)[0-9a-f]{8}");

std::string fixed_random(const std::string& text, const std::string& token) {
    std::string out;
    auto from = text.cbegin();
    for (std::smatch m; std::regex_search(from, text.cend(), m, kMiniMaxId); from = m[0].second)
        out += std::string(from, m[0].first) + m[1].str() + token;   // (not "$1" + token: "$10" would be a group)
    return out + std::string(from, text.cend());
}

}  // namespace

TEST(cloning_services_as_standards) {
    const Value f = fixture();
    REQUIRE(f["services"].size() == cloning::services().size());
    for (size_t i = 0; i < cloning::services().size(); ++i) {
        const auto& mine = cloning::services()[i];
        const Value& theirs = f["services"][i];
        CHECK(mine.id == theirs["id"].string() && mine.label == theirs["label"].string() && mine.secret == theirs["secret"].string());
        CHECK(static_cast<double>(mine.max_bytes) == theirs["max_bytes"].number() && mine.languages == theirs["languages"].boolean());
        REQUIRE(mine.formats.size() == theirs["formats"].size());
        for (size_t k = 0; k < mine.formats.size(); ++k) CHECK(mine.formats[k] == theirs["formats"][k].string());
    }
    CHECK(cloning::find("minimax") && cloning::find("minimax")->label == "MiniMax" && !cloning::find("deepgram"));
}

TEST(cloning_rules_as_standards) {
    const Value f = fixture();
    int checked = 0;
    for (const auto& c : f["sniff"].items()) {
        std::string data;
        for (size_t i = 0; i + 1 < c["hex"].string().size(); i += 2)
            data += static_cast<char>(std::stoi(c["hex"].string().substr(i, 2), nullptr, 16));
        std::string ext, type, why;
        const bool known = cloning::sniff_audio(data, ext, type, why);
        if (c.find("error")) {
            CHECK(!known && why == c["error"].string());
        } else {
            CHECK(known && ext == c["ext"].string() && type == c["type"].string());
        }
        ++checked;
    }
    for (const auto& c : f["cartesia_language"].items()) {
        CHECK(cloning::cartesia_language(c[0].string()) == c[1].string());
        ++checked;
    }
    for (const auto& c : f["inworld_language"].items()) {
        const std::string mine = cloning::inworld_language(c[0].string());
        CHECK(c[1].is_null() ? mine.empty() : mine == c[1].string());
        if (!(c[1].is_null() ? mine.empty() : mine == c[1].string())) std::printf("  inworld %s: %s\n", c[0].string().c_str(), mine.c_str());
        ++checked;
    }
    for (const auto& c : f["minimax_voice_id"].items()) {
        CHECK(cloning::minimax_voice_id(c[0].string(), f["token"].string()) == c[1].string());
        ++checked;
    }
    std::printf("  %d of Standard's answers alike\n", checked);
    CHECK(checked > 50);
}

TEST(cloning_sends_and_reads_as_standard_does) {
    const Value f = fixture();
    const std::string token = f["token"].string();
    int cases = 0, requests = 0;
    for (const auto& c : f["cases"].items()) {
        const cloning::Service* service = cloning::find(c["service"].string());
        REQUIRE(service);
        const std::string key = c.find("key") ? c["key"].string() : f["key"].string();
        std::string sample = unbase64(f["samples"][c["sample"].string()].string());
        if (c.find("pad_to")) sample.resize(static_cast<size_t>(c["pad_to"].number()), '\0');
        std::vector<Request> sent;
        size_t next = 0;
        const cloning::Fetch fetch = [&](const Request& r, std::string& body) {
            sent.push_back(r);
            if (next >= c["replies"].size()) {
                body = "no reply was given for this request";
                return Answer{599, ""};
            }
            const Value& reply = c["replies"][next++];
            body = reply["body"].string();
            return Answer{static_cast<int>(reply["status"].number()), ""};
        };
        std::string voice;
        const Outcome o = cloning::clone_voice(*service, key, c["name"].string(), sample,
                                               c.find("language") ? c["language"].string() : "en", fetch, voice);
        const std::string label = c["service"].string() + " " + c["name"].string().substr(0, 12);
        // What became of it.
        if (c["error"].is_null()) {
            CHECK(o.ok && fixed_random(voice, token) == c["voice"].string());
            if (!(o.ok && fixed_random(voice, token) == c["voice"].string()))
                std::printf("  %s: %s (%s)\n", label.c_str(), voice.c_str(), o.message.c_str());
        } else {
            CHECK(!o.ok && o.message == c["error"].string() && o.retry == c["retry"].boolean());
            if (o.ok || o.message != c["error"].string()) std::printf("  %s: \"%s\"\n", label.c_str(), o.message.c_str());
        }
        // What was sent.
        CHECK(sent.size() == c["requests"].size());
        for (size_t i = 0; i < std::min(sent.size(), c["requests"].size()); ++i) {
            Value mine = read_request(sent[i], key);
            Value fixed;
            json::parse(fixed_random(json::dump(mine), token), fixed);
            const bool alike = same(fixed, c["requests"][i]);
            CHECK(alike);
            if (!alike) std::printf("  %s, request %zu:\n    mine:     %s\n    Standard: %s\n", label.c_str(), i,
                                    json::dump(fixed).c_str(), json::dump(c["requests"][i]).c_str());
            ++requests;
        }
        ++cases;
    }
    std::printf("  %d cases, %d requests, as Standard's\n", cases, requests);
    CHECK(cases >= 28 && requests >= 25);
}

TEST(cloning_never_shows_the_key) {
    // No answer at all: Standard's words, with the network's reason, and the key nowhere in them.
    const std::string key = "sk-secret-never-shown-0123456789";
    std::string voice;
    const std::string wav = std::string("RIFF\0\0\0\0WAVE", 12) + std::string(100, 'x');
    for (const auto& service : cloning::services()) {
        const Outcome o = cloning::clone_voice(service, key, "Pip", wav, "en",
                                               [](const Request&, std::string& body) {
                                                   body.clear();
                                                   return Answer{0, "no connection"};
                                               },
                                               voice);
        CHECK(!o.ok && o.retry && o.message == service.label + " could not be reached (no connection)");
        CHECK(o.message.find(key) == std::string::npos);
    }
}
