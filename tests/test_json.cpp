#include "check.hpp"
#include "lite/json.hpp"

using lite::json::Value;

TEST(json_reads_the_usual_values) {
    Value v;
    std::string error;
    CHECK(lite::json::parse(R"( {"a": [1, -2.5e2, true, false, null], "b": {"c": "d"}, "e": ""} )", v, &error));
    CHECK(error.empty());
    CHECK(v.is_object());
    CHECK(v["a"].size() == 5);
    CHECK_NEAR(v["a"][1].number(), -250.0, 1e-9);
    CHECK(v["a"][2].boolean() && !v["a"][3].boolean(true) && v["a"][4].is_null());
    CHECK(v["b"]["c"].string() == "d");
    CHECK(v["missing"].is_null() && v["a"][99].is_null());
    CHECK(v.members()[0].first == "a");   // members keep their order
}

TEST(json_reads_escapes_and_any_language) {
    Value v;
    CHECK(lite::json::parse(R"(["a\"b\\c\n", "\u00e9\u4e2d", "\ud83d\ude00"])", v));
    CHECK(v[0].string() == "a\"b\\c\n");
    CHECK(v[1].string() == "\xc3\xa9\xe4\xb8\xad");
    CHECK(v[2].string() == "\xf0\x9f\x98\x80");
    CHECK(lite::json::quote("a\"b\n\x01") == "\"a\\\"b\\n\\u0001\"");
}

TEST(json_refuses_bad_text_and_says_where) {
    const char* bad[] = {"", "{", "[1,]", "{\"a\" 1}", "01", "1.", "-", "\"abc", "\"\\x\"", "\"\\ud800\"", "tru",
                         "[1] x", "{\"a\":1,}", "1e400", "\"a\tb\""};
    for (const char* text : bad) {
        Value v;
        std::string error;
        bool ok = lite::json::parse(text, v, &error);
        CHECK(!ok);
        CHECK(error.find("at byte") != std::string::npos);
    }
}

TEST(json_limits_nesting) {
    std::string deep(200, '[');
    deep += std::string(200, ']');
    Value v;
    CHECK(!lite::json::parse(deep, v));
    CHECK(lite::json::parse(deep, v, nullptr, 300));
}
