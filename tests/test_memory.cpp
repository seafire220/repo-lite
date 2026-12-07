// What a character remembers (core/src/lite/core/memory.*), against a recording of Standard's own memory
// (fixtures/memory.json, made by tools/record_standard/record_memory.py, in UTC): the small rules on their own, and a
// fortnight with one character replayed step by step (turns, what each reply is given, notes, memories, plans to ask
// about, the model's work with canned answers and the instructions it was given), the files compared after each step.
#include <cstdlib>
#include <ctime>
#include <filesystem>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/files.hpp"
#include "lite/core/memory.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

const Value& recording() {
    static Value value = [] {
        std::string text;
        host::read_text(check::fixture("memory.json"), text);
        Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

void in_utc() {
    setenv("TZ", "UTC0", 1);
    tzset();
}

// The same JSON, whatever the order of an object's members; the first difference said.
bool same(const Value& a, const Value& b, const std::string& where, std::string& why) {
    if (a.kind() != b.kind()) return why = where + ": " + json::dump(a).substr(0, 300) + " / " + json::dump(b).substr(0, 300), false;
    switch (a.kind()) {
        case Value::Kind::Null: return true;
        case Value::Kind::Bool: return a.boolean() == b.boolean() || (why = where + ": true/false", false);
        case Value::Kind::Number:
            return a.number() == b.number() || (why = where + ": " + json::number_text(a.number()) + " / " + json::number_text(b.number()), false);
        case Value::Kind::String:
            return a.string() == b.string() || (why = where + ":\n    \"" + a.string() + "\"\n  / \"" + b.string() + "\"", false);
        case Value::Kind::Array:
            if (a.size() != b.size())
                return why = where + ": " + std::to_string(a.size()) + " items / " + std::to_string(b.size()) + " items\n    " +
                             json::dump(a).substr(0, 600) + "\n  / " + json::dump(b).substr(0, 600),
                       false;
            for (size_t i = 0; i < a.size(); ++i)
                if (!same(a[i], b[i], where + "[" + std::to_string(i) + "]", why)) return false;
            return true;
        case Value::Kind::Object:
            if (a.size() != b.size()) return why = where + ": " + json::dump(a).substr(0, 600) + "\n  / " + json::dump(b).substr(0, 600), false;
            for (const auto& [k, v] : a.members()) {
                const Value* other = b.find(k);
                if (!other) return why = where + ": no \"" + k + "\" in " + json::dump(b).substr(0, 300), false;
                if (!same(v, *other, where + "." + k, why)) return false;
            }
            return true;
    }
    return true;
}

Value strings(const std::vector<std::string>& v) {
    Value out = Value::make_array();
    for (const auto& s : v) out.push(Value::make_string(s));
    return out;
}

Value list(std::vector<Value> v) { return Value::make_array(std::move(v)); }

Value maybe(const std::optional<Value>& v) { return v ? *v : Value(); }

Value op_value(const memory::Op& op) {
    Value o = Value::make_object();
    o.set("op", Value::make_string(op.op));
    if (op.op == "add") {
        o.set("category", Value::make_string(op.category));
        o.set("importance", Value::make_number(op.importance));
        o.set("text", Value::make_string(op.text));
        if (!op.when.empty()) o.set("when", Value::make_string(op.when));
    } else if (op.op == "update") {
        o.set("id", Value::make_number(static_cast<double>(op.id)));
        o.set("text", Value::make_string(op.text));
        if (!op.when.empty()) o.set("when", Value::make_string(op.when));
    } else if (op.op == "forget") {
        o.set("id", Value::make_number(static_cast<double>(op.id)));
        o.set("why", Value::make_string(op.why));
    } else {
        o.set("text", Value::make_string(op.text));
        if (!op.when.empty()) o.set("when", Value::make_string(op.when));
    }
    return o;
}

// What the memory's files hold, as the recording keeps them.
Value files_of(const std::string& folder, bool whole) {
    Value out = Value::make_object();
    std::string text;
    Value state;
    out.set("state.json", files::read(folder + "/state.json", text) && json::parse(text, state) ? state : Value());
    auto jsonl = [&](const std::string& path) {
        Value items = Value::make_array();
        std::string data;
        if (!files::read(path, data)) return items;
        for (size_t at = 0; at < data.size();) {
            size_t end = data.find('\n', at);
            if (end == std::string::npos) end = data.size();
            Value v;
            if (json::parse(data.substr(at, end - at), v) && v.is_object()) items.push(std::move(v));
            at = end + 1;
        }
        return items;
    };
    for (const char* name : {"history.jsonl", "sessions.jsonl", "memories.jsonl", "diary.jsonl"})
        out.set(name, jsonl(folder + "/" + name));
    out.set("notes.md", files::read(folder + "/notes.md", text) ? Value::make_string(text) : Value());
    Value archive = Value::make_object();
    for (const auto& month : files::list(folder + "/archive")) archive.set(month, jsonl(folder + "/archive/" + month));
    out.set("archive", archive);
    if (!whole) {
        const Value h = out["history.jsonl"];
        Value brief = Value::make_object();
        brief.set("count", Value::make_number(static_cast<double>(h.size())));
        std::vector<Value> last;
        for (size_t i = h.size() >= 2 ? h.size() - 2 : 0; i < h.size(); ++i) last.push_back(h[i]);
        brief.set("last", list(last));
        out.set("history.jsonl", brief);
        Value counts = Value::make_object();
        for (const auto& [m, turns] : out["archive"].members()) counts.set(m, Value::make_number(static_cast<double>(turns.size())));
        out.set("archive", counts);
    }
    return out;
}

}  // namespace

TEST(memory_small_rules_as_standards) {
    in_utc();
    const auto& rec = recording();
    REQUIRE(rec["steps"].size() > 0);
    std::string why;
    for (const auto& w : rec["words"].items())
        if (!same(strings(memory::words(w[0].string())), w[1], "words(" + w[0].string() + ")", why)) {
            std::printf("  %s\n", why.c_str());
            CHECK(false);
        }
    for (const auto& s : rec["stems"].items()) {
        const bool ok = memory::stem(s[0].string()) == s[1].string();
        if (!ok) std::printf("  stem(%s) = %s, Standard's %s\n", s[0].string().c_str(), memory::stem(s[0].string()).c_str(), s[1].string().c_str());
        CHECK(ok);
    }
    for (const auto& t : rec["times"].items()) {
        const double at = t["t"].number(), now = t["now"].number();
        const std::string got[] = {memory::when(at, now), memory::said_when(at, now), memory::ago(now - at),
                                   memory::part_of_day(at), memory::talk_day(at).iso()};
        const char* keys[] = {"when", "said_when", "ago", "part", "talk_day"};
        for (int k = 0; k < 5; ++k) {
            const bool ok = got[k] == t[keys[k]].string();
            if (!ok) std::printf("  %s(%.0f, %.0f) = \"%s\", Standard's \"%s\"\n", keys[k], at, now, got[k].c_str(), t[keys[k]].string().c_str());
            CHECK(ok);
        }
    }
    for (const auto& d : rec["dates"].items()) {
        const bool ok = memory::date_words(d[0].string(), d[1].number()) == d[2].string();
        if (!ok) std::printf("  date_words(%s) = \"%s\"\n", d[0].string().c_str(), memory::date_words(d[0].string(), d[1].number()).c_str());
        CHECK(ok);
    }
    for (const auto& g : rec["goodbyes"].items()) {
        const bool ok = memory::is_goodbye(g[0].string()) == g[1].boolean();
        if (!ok) std::printf("  goodbye? \"%s\": Standard says %s\n", g[0].string().c_str(), g[1].boolean() ? "yes" : "no");
        CHECK(ok);
    }
    for (const auto& a : rec["answers"].items()) {
        const auto got = memory::parse_sum_up(a[0].string());
        Value v = Value::make_object();
        v.set("title", Value::make_string(got.title));
        v.set("summary", Value::make_string(got.summary));
        v.set("mood", Value::make_string(got.mood));
        std::vector<Value> ops;
        for (const auto& op : got.ops) ops.push_back(op_value(op));
        v.set("ops", list(ops));
        if (!same(v, a[1], "answer", why)) {
            std::printf("  reading \"%.60s...\": %s\n", a[0].string().c_str(), why.c_str());
            CHECK(false);
        }
    }
    for (const auto& g : rec["guesses"].items()) {
        const std::string got = memory::guess_category(g[0].string(), g[1].string());
        const bool ok = got == g[2].string();
        if (!ok) std::printf("  guess(\"%s\") = %s, Standard's %s\n", g[0].string().c_str(), got.c_str(), g[2].string().c_str());
        CHECK(ok);
    }
    for (const auto& l : rec["labels"].items()) {
        const bool ok = memory::strip_label(l[0].string()) == l[1].string();
        if (!ok) std::printf("  strip_label(\"%s\") = \"%s\"\n", l[0].string().c_str(), memory::strip_label(l[0].string()).c_str());
        CHECK(ok);
    }
    for (const auto& f : rec["fits"].items()) {
        std::vector<std::pair<std::string, std::string>> parts;
        for (const auto& p : f[0].items()) parts.emplace_back(p[0].string(), p[1].string());
        const std::string got = memory::fit(parts, static_cast<int>(f[1].number()));
        const bool ok = got == f[2].string();
        if (!ok) std::printf("  fit(room %.0f) =\n%s\n  Standard's:\n%s\n", f[1].number(), got.c_str(), f[2].string().c_str());
        CHECK(ok);
    }
}

TEST(memory_a_fortnight_as_standards) {
    in_utc();
    const auto& rec = recording();
    const std::string folder = (std::filesystem::temp_directory_path() / "lite-memory-test").string();
    std::filesystem::remove_all(folder);
    CharacterMemory m(folder);
    const auto& steps = rec["steps"].items();
    size_t same_steps = 0;
    for (size_t k = 0; k < steps.size(); ++k) {
        const Value& s = steps[k];
        const std::string op = s["op"].string();
        const double t = s["t"].number();
        Value got;
        std::vector<Value> asked;
        if (op == "add_turn") {
            got = Value::make_number(static_cast<double>(m.add_turn_at(s["user"].string(), s["reply"].string(), s["interrupted"].boolean(), t)));
        } else if (op == "context") {
            const auto c = m.context_at(s["heard"].string(), t, static_cast<int>(s["room"].number()), static_cast<int>(s["verbatim"].number()));
            got = Value::make_object();
            got.set("text", Value::make_string(c.remembered));
            std::vector<Value> messages;
            for (const auto& msg : c.past) {
                Value v = Value::make_object();
                v.set("role", Value::make_string(msg.role));
                v.set("content", Value::make_string(msg.content));
                messages.push_back(v);
            }
            got.set("messages", list(messages));
        } else if (op == "process") {
            std::vector<std::string> answers;
            for (const auto& a : s["answers"].items()) answers.push_back(a.string());
            size_t next = 0;
            const auto done = m.process(
                [&](const std::string& system, const std::string& prompt, std::string& answer) {
                    asked.push_back(strings({system, prompt}));
                    answer = next < answers.size() ? answers[next++] : "";
                    return Outcome{};
                },
                t, s["name"].string(), s["persona"].string(), static_cast<int>(s["limit"].number()),
                static_cast<int>(s["keep"].number()), s["rules"].string());
            got = Value::make_object();
            Value d = Value::make_object();
            d.set("summed", Value::make_number(done.summed));
            d.set("memories", Value::make_number(done.memories));
            d.set("diary", done.diary.empty() ? Value() : Value::make_string(done.diary));
            got.set("done", d);
            got.set("asked", list(asked));
        } else if (op == "needs_work") {
            got = Value::make_bool(m.needs_work(t));
        } else if (op == "set_notes") {
            m.set_notes(s["text"].string());
        } else if (op == "add_memory") {
            got = maybe(m.add_memory(s["text"].string(), s["category"].string(), static_cast<int>(s["importance"].number()),
                                     s["when"].string(), s["follow_up"].boolean(), Value::make_string("owner"),
                                     s["pinned"].boolean(), t));
        } else if (op == "edit_memory") {
            CharacterMemory::Changes c;
            const Value& ch = s["changes"];
            if (ch.find("text")) c.text = ch["text"].string();
            if (ch.find("importance")) c.importance = static_cast<int>(ch["importance"].number());
            if (ch.find("pinned")) c.pinned = ch["pinned"].boolean();
            got = Value::make_bool(m.edit_memory(static_cast<int64_t>(s["id"].number()), t, c));
        } else if (op == "forget_memory") {
            got = Value::make_bool(m.forget_memory(static_cast<int64_t>(s["id"].number())));
        } else if (op == "follow_ups") {
            got = list(m.follow_ups(t));
        } else if (op == "edit_session") {
            std::optional<std::string> title, summary;
            if (!s["title"].is_null()) title = s["title"].string();
            if (!s["summary"].is_null()) summary = s["summary"].string();
            got = Value::make_bool(m.edit_session(static_cast<int64_t>(s["id"].number()), title, summary));
        } else if (op == "forget_session") {
            got = Value::make_bool(m.forget_session(static_cast<int64_t>(s["id"].number())));
        } else if (op == "plans_on") {
            got = strings(m.plans_on(*Date::parse(s["day"].string())));
        } else if (op == "set_diary") {
            got = Value::make_bool(m.set_diary(s["day"].string(), s["text"].string()));
        } else if (op == "new_conversation") {
            got = maybe(m.new_conversation());
        } else if (op == "close_stale") {
            got = maybe(m.close_stale(t));
        } else {
            CHECK(false);
            continue;
        }
        std::string why;
        const bool result_same = same(got, s["result"], "result", why);
        const bool files_same = result_same && same(files_of(folder, k + 1 == steps.size()), s["files"], "files", why);
        if (result_same && files_same) {
            ++same_steps;
            continue;
        }
        std::printf("  step %zu (%s at %.0f) differs from Standard's: %s\n", k, op.c_str(), t, why.c_str());
        CHECK(false);
        break;   // later steps build on this one
    }
    std::printf("  %zu of %zu steps as Standard's memory takes them\n", same_steps, steps.size());
    std::filesystem::remove_all(folder);
}

TEST(memory_files_survive_a_power_cut_part_way) {
    const std::string folder = (std::filesystem::temp_directory_path() / "lite-files-test").string();
    std::filesystem::remove_all(folder);
    REQUIRE(files::make_dirs(folder + "/a/b"));
    const std::string path = folder + "/a/b/state.json";
    REQUIRE(files::write(path, "one"));
    REQUIRE(files::write(path, "two"));
    std::string text;
    CHECK(files::read(path, text) && text == "two");
    CHECK(!files::exists(path + ".new") && !files::exists(path + ".old"));
    // Cut after the new version was written and the old one moved aside, before the new one took its name.
    std::filesystem::rename(path, path + ".old");
    {
        std::FILE* f = std::fopen((path + ".new").c_str(), "wb");
        std::fputs("three", f);
        std::fclose(f);
    }
    CHECK(files::read(path, text) && text == "three");
    REQUIRE(files::write(path, "four"));
    CHECK(files::read(path, text) && text == "four" && !std::filesystem::exists(path + ".old"));
    // Cut while the new version was being written: the old one stands.
    {
        std::FILE* f = std::fopen((path + ".new").c_str(), "wb");
        std::fputs("fi", f);
        std::fclose(f);
    }
    CHECK(files::read(path, text) && text == "four");
    CHECK(files::append(folder + "/log", "a\n") && files::append(folder + "/log", "b\n"));
    CHECK(files::read(folder + "/log", text) && text == "a\nb\n");
    CHECK((files::list(folder) == std::vector<std::string>{"a", "log"}));
    CHECK(files::remove(path) && !files::exists(path));
    std::filesystem::remove_all(folder);
}
