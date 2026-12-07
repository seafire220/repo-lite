// The characters on the card (core/src/lite/core/characters.*): Lite's character files opened and checked as
// Character Studio Lite checks them, held to its own verdicts on a good file and nineteen broken ones
// (fixtures/characters/, made by tools/make_test_characters.py), its verdict on texts that may hold an API key, and a
// character installed, listed, replaced (what was chosen for it on this device kept) and removed.
#include <filesystem>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/characters.hpp"
#include "lite/core/files.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

namespace {

const json::Value& expected() {
    static json::Value value = [] {
        std::string text;
        host::read_text(check::fixture("characters/expected.json"), text);
        json::Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

std::string character_file(const std::string& name) {
    std::string data;
    host::read_text(check::fixture("characters/" + name), data);
    return data;
}

}  // namespace

TEST(characters_files_checked_as_character_studio_lite_checks_them) {
    const auto& cases = expected()["characters"];
    REQUIRE(cases.size() == 20);
    for (const auto& [name, verdict] : cases.members()) {
        std::map<std::string, std::string> files;
        std::string why;
        const bool ok = open_character_file(character_file(name), files, why);
        std::string want = verdict.string();
        // JSON's own words for what is wrong differ between Python and Lite: the file and the reason's start match.
        if (want.find(" is not valid JSON (") != std::string::npos) {
            want = want.substr(0, want.find(" ("));
            why = why.substr(0, why.find(" ("));
        }
        const bool same = want == "accepted" ? ok : !ok && why == want;
        if (!same) std::printf("  %s: Lite says \"%s\", Character Studio Lite \"%s\"\n", name.c_str(), ok ? "accepted" : why.c_str(), verdict.string().c_str());
        CHECK(same);
        if (name == "good.char") CHECK(files.size() == 8 && files.at("persona.md").find("You are Pip") == 0);
    }
}

TEST(characters_keys_spotted_as_standard_spots_them) {
    for (const auto& s : expected()["secrets"].items()) {
        const bool got = contains_secret(s[0].string());
        if (got != s[1].boolean()) std::printf("  \"%s\": Lite %s, Standard %s\n", s[0].string().c_str(), got ? "yes" : "no", s[1].boolean() ? "yes" : "no");
        CHECK(got == s[1].boolean());
    }
}

TEST(characters_installed_replaced_and_removed) {
    const std::string folder = (std::filesystem::temp_directory_path() / "lite-characters-test").string();
    std::filesystem::remove_all(folder);
    Characters chars(folder);
    CHECK(chars.ids().empty());
    std::string id, why;
    REQUIRE(chars.install(character_file("good.char"), false, id, why, "2026-12-07"));
    CHECK(id == "test-character");
    CHECK((chars.ids() == std::vector<std::string>{"test-character"}));
    const auto list = chars.list();
    REQUIRE(list.size() == 1);
    CHECK(list[0]["name"].string() == "Test Character" && list[0]["drawing"].string() == "lite" && list[0]["preview"].boolean());
    CHECK(chars.persona(id).find("You are Pip") == 0);
    std::string lpup;
    CHECK(chars.read(id, "visual/lite.lpup", lpup) && lpup.substr(0, 4) == "LPUP");
    CHECK(!chars.read(id, "../../etc/passwd", lpup));   // only the character file's own names
    CHECK(chars.device_settings(id)["arrived"].string() == "2026-12-07");
    // Chosen on this device: kept when the character is sent again.
    json::Value voice = json::Value::make_object();
    voice.set("voice", json::Value::make_string("alloy"));
    chars.set_device_settings(id, voice);
    CHECK(!chars.install(character_file("good.char"), false, id, why, "2026-12-08"));
    CHECK(why == "a character with the id 'test-character' is already installed");
    REQUIRE(chars.install(character_file("good.char"), true, id, why, "2026-12-08"));
    CHECK(chars.device_settings(id)["voice"].string() == "alloy" && chars.device_settings(id)["arrived"].string() == "2026-12-07");
    CHECK(std::filesystem::exists(folder + "/test-character/package/manifest.json"));
    CHECK(!std::filesystem::exists(folder + "/test-character.old") && !std::filesystem::exists(folder + "/.install-test-character"));
    // A broken file changes nothing.
    CHECK(!chars.install(character_file("key-in-persona.char"), true, id, why, "2026-12-08"));
    CHECK(chars.persona("test-character").find("api_key") == std::string::npos);
    // The persona, edited on the settings page, is checked as a character file's is.
    CHECK(!chars.set_persona("test-character", "You are Pip. api_key = abcdefghijklmnopqrst", why));
    CHECK(chars.set_persona("test-character", "You are Pip, now braver.", why) && chars.persona("test-character") == "You are Pip, now braver.");
    CHECK(chars.remove("test-character") && chars.ids().empty() && !std::filesystem::exists(folder + "/test-character"));
    CHECK(!chars.remove("../escape"));
    std::filesystem::remove_all(folder);
}
