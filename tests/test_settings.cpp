// The device's settings and keys (core/src/lite/core/settings.*), against a recording of Standard's own store
// (fixtures/store.json, made by tools/record_standard/record_store.py): 68 changes one after another, each accepted
// or refused in the same words, the groups changed then the same; keys kept, refused, shown only as set or not, and
// taken out of text.
#include <cmath>
#include <filesystem>
#include <sys/stat.h>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/settings.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using json::Value;

namespace {

const Value& recording() {
    static Value value = [] {
        std::string text;
        host::read_text(check::fixture("store.json"), text);
        Value v;
        json::parse(text, v);
        return v;
    }();
    return value;
}

bool same(const Value& a, const Value& b) {
    if (a.kind() != b.kind()) return false;
    if (a.is_object()) {
        if (a.size() != b.size()) return false;
        for (const auto& [k, v] : a.members())
            if (!b.find(k) || !same(v, b[k])) return false;
        return true;
    }
    if (a.is_array()) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (!same(a[i], b[i])) return false;
        return true;
    }
    return json::dump(a) == json::dump(b);
}

}  // namespace

TEST(settings_changes_checked_as_standards_store_checks_them) {
    const std::string folder = (std::filesystem::temp_directory_path() / "lite-settings-test").string();
    std::filesystem::remove_all(folder);
    Settings settings(folder);
    CHECK(std::abs(settings.get()["volume"].number() - 0.8) < 1e-12 && settings.get()["stt"]["provider"].string() == "local");
    size_t alike = 0;
    for (const auto& c : recording()["changes"].items()) {
        const Value& change = c[0];
        const Value& want = c[1];
        Value merged;
        std::string why;
        const bool ok = settings.update(change, merged, why);
        bool good = ok == want["ok"].boolean();
        if (good && ok) {
            for (const auto& [group, value] : want["groups"].members()) good = good && same(merged[group], value);
        } else if (good) {
            good = why == want["why"].string();
        }
        if (good) ++alike;
        else std::printf("  %s: Lite %s, Standard %s\n", json::dump(change).c_str(), ok ? json::dump(merged).substr(0, 200).c_str() : why.c_str(),
                         want["ok"].boolean() ? json::dump(want["groups"]).c_str() : want["why"].string().c_str());
        CHECK(good);
    }
    std::printf("  %zu of %zu changes as Standard's store takes them\n", alike, recording()["changes"].size());
    // Kept on the card: read again, they are the same.
    Settings again(folder);
    CHECK(std::abs(again.get()["volume"].number() - 0.5) < 1e-12 && again.get()["owner"]["name"].string() == "Sam");
    std::filesystem::remove_all(folder);
}

TEST(settings_keys_kept_apart_and_never_shown) {
    const std::string folder = (std::filesystem::temp_directory_path() / "lite-secrets-test").string();
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    FileSecrets secrets(folder + "/secrets.json");
    for (const auto& k : recording()["keys"].items()) {
        std::string why;
        const bool ok = set_secret(secrets, k[0].string(), k[1].string(), why);
        const std::string got = ok ? "kept" : why;
        if (got != k[2].string()) std::printf("  key %s: Lite \"%s\", Standard \"%s\"\n", k[0].string().c_str(), got.c_str(), k[2].string().c_str());
        CHECK(got == k[2].string());
    }
    CHECK(same(secret_status(secrets), recording()["status"]));
    CHECK(redact(recording()["redacted"][0].string(), secrets) == recording()["redacted"][1].string());
    CHECK(secrets.get("openai") == "sk-test-not-real-0123456789");
    struct stat st{};
    REQUIRE(::stat((folder + "/secrets.json").c_str(), &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);   // only the device's own user may read it
    std::filesystem::remove_all(folder);
}
