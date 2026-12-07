// The guided persona form (core/src/lite/core/persona.*), against a recording of Standard's own
// (fixtures/persona.json, made by tools/record_standard/record_persona.py): each form written as the same persona,
// or refused in the same words.
#include "check.hpp"
#include "image.hpp"
#include "lite/core/persona.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

TEST(persona_form_writes_what_standards_writes) {
    std::string text;
    REQUIRE(host::read_text(check::fixture("persona.json"), text));
    Value recording;
    REQUIRE(json::parse(text, recording));
    const Value names = persona::names();
    REQUIRE(names.size() == recording["names"].size());
    for (size_t i = 0; i < names.size(); ++i) CHECK(names[i].string() == recording["names"][i].string());
    int checked = 0;
    for (const auto& step : recording["forms"].items()) {
        std::string written, why;
        const bool ok = persona::build(step["form"], written, why);
        if (step.find("error")) {
            CHECK(!ok);
            CHECK(why == step["error"].string());
            if (why != step["error"].string()) std::printf("  form %s: %s, Standard: %s\n", json::dump(step["form"]).c_str(), why.c_str(), step["error"].string().c_str());
        } else {
            CHECK(ok);
            CHECK(written == step["persona"].string());
            if (written != step["persona"].string()) std::printf("  form %s:\n%s\nStandard:\n%s\n", json::dump(step["form"]).c_str(), written.c_str(), step["persona"].string().c_str());
            Value cleaned;
            CHECK(persona::clean(step["form"], cleaned, why));
            for (const auto& [k, v] : step["clean"].members()) CHECK(cleaned[k].string() == v.string());
        }
        ++checked;
    }
    CHECK(checked == 25);
}
