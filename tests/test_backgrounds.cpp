// The picture behind the character (core/src/lite/core/backgrounds.*), against a recording of how Standard chooses it
// (fixtures/backgrounds.json, made by tools/record_standard/record_backgrounds_rules.py from the main project's
// backgrounds.py): every choice the page offers, which are known, the picture each shows hour by hour, the photo
// frame's turns over a day, each character's choice over the device's, and what the stage is told on ordinary and
// festive days. And the owner's pictures: a JPEG kept without its camera's details, refused when it is not one the
// device can show, removed again.
#include <filesystem>

#include "check.hpp"
#include "image.hpp"
#include "lite/core/backgrounds.hpp"
#include "lite/core/files.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;
using lite::json::Value;

namespace {

const Value& recording() {
    static Value v = [] {
        std::string text;
        Value out;
        host::read_text(check::fixture("backgrounds.json"), text);
        json::parse(text, out);
        return out;
    }();
    return v;
}

std::string name_of(const std::string& path) {
    const size_t slash = path.rfind('/'), dot = path.rfind('.');
    return path.substr(slash + 1, dot - slash - 1);
}

}  // namespace

TEST(backgrounds_chosen_as_standards_are) {
    const Value& r = recording();
    const std::string folder = check::scratch("lite-backgrounds-rules");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder + "/backgrounds");
    for (const auto& [id, entry] : r["mine"].members())
        if (id != "Bad-Id") files::write(folder + "/backgrounds/" + id + ".jpg", "");
    files::write(folder + "/backgrounds/backgrounds.json", json::dump(r["mine"]));
    backgrounds::Store store(folder + "/backgrounds", check::fixture("../card/backgrounds"));
    for (int h = 0; h < 24; ++h) CHECK(r["parts"][static_cast<size_t>(h)].string() == backgrounds::part_of_day(h));
    CHECK(json::dump(store.pictures()) == json::dump(r["pictures"]));
    for (const auto& [choice, known] : r["known"].members()) CHECK(store.known(choice) == known.boolean());
    int alike = 0, total = 0;
    for (const auto& e : r["resolve"].items()) {
        const std::string want = e["picture"].is_string() ? e["picture"].string() : "";
        const int hour = static_cast<int>(e["hour"].number());
        alike += store.resolve(e["choice"].string(), hour, 1796601600.0 + hour * 3600, 10) == want;
        ++total;
    }
    for (const auto& e : r["photos"].items()) {
        alike += store.resolve("photos", 12, e["t"].number(), e["every"].number(0)) == e["picture"].string();
        ++total;
    }
    for (const auto& e : r["specs"].items()) {
        const Value& settings = r["settings"][static_cast<size_t>(e["settings"].number())];
        const Value& character = r["characters"][static_cast<size_t>(e["character"].number())];
        const std::string festive = e["festive"].is_string() ? e["festive"].string() : "";
        const int hour = static_cast<int>(e["hour"].number());
        const auto c = store.choice_for(settings, character);
        bool same = c.choice == e["choice"][0].string() && c.dim == e["choice"][1].number() && c.parallax == e["choice"][2].boolean();
        Value spec = store.stage_spec(settings, character, hour, festive, 1796601600.0 + hour * 3600);
        if (spec.is_object()) spec.set("path", Value::make_string(name_of(spec["path"].string())));
        same = same && json::dump(spec) == json::dump(e["spec"]);
        if (!same) std::printf("  differs: %s\n", json::dump(e).c_str());
        alike += same;
        ++total;
    }
    CHECK(alike == total);
    std::printf("  %d of %d choices alike with Standard's\n", alike, total);
}

TEST(backgrounds_the_owners_pictures) {
    const std::string folder = check::scratch("lite-backgrounds-mine");
    std::filesystem::remove_all(folder);
    backgrounds::Store store(folder + "/backgrounds", check::fixture("../card/backgrounds"));
    // A JPEG with what a camera stores (EXIF with a place, a comment) kept without it; the picture itself as sent.
    std::string why, id;
    std::vector<uint8_t> wide_px(2000 * 300 * 3, 90);   // 2000 pixels wide: larger than the device keeps
    std::string wide;
    REQUIRE(host::write_jpeg_bytes(2000, 300, wide_px, wide));
    CHECK(!store.add(wide, "Too big", 1796601600, id, why) && why.find("at most 1920") != std::string::npos);
    std::vector<uint8_t> px(640 * 480 * 3, 128);
    std::string made;
    REQUIRE(host::write_jpeg_bytes(640, 480, px, made));
    const std::string exif = std::string("\xFF\xE1\x00\x16", 4) + "Exif" + std::string(2, '\0') + "GPS 51.5N 0.1W";
    const std::string comment = std::string("\xFF\xFE\x00\x0A", 4) + "a camera";
    const std::string tagged = made.substr(0, 2) + exif + comment + made.substr(2);
    if (!store.add(tagged, "  The   garden  ", 1796601600, id, why)) std::printf("  refused: %s\n", why.c_str());
    REQUIRE(!id.empty() && store.known(id));
    CHECK(id.rfind("my_the_garden_", 0) == 0 && id.size() == std::string("my_the_garden_").size() + 4);
    std::string kept;
    REQUIRE(files::read(store.path(id), kept));
    CHECK(kept.find("GPS") == std::string::npos && kept.find("a camera") == std::string::npos);
    CHECK(kept == made);   // the picture itself, untouched
    const Value index = store.index();
    CHECK(index[id]["title"].string() == "The garden" && index[id]["added"].number() == 1796601600);
    CHECK(store.known(id) && store.resolve("photos", 12, 1796601600, 10) == id);
    host::Picture back;
    CHECK(host::read_picture(store.path(id), back) && back.width == 640 && back.height == 480);
    // Not one it can show, in the owner's words.
    CHECK(!store.add("not a picture", "", 0, id, why) && why.find("not a JPEG") != std::string::npos);
    std::vector<uint8_t> tiny(100 * 100 * 3, 0);
    std::string small;
    REQUIRE(host::write_jpeg_bytes(100, 100, tiny, small));
    CHECK(!store.add(small, "", 0, id, why) && why.find("too small") != std::string::npos);
    CHECK(!store.add(made.substr(0, 40), "", 0, id, why) && why.find("damaged") != std::string::npos);
    // Removed: gone from the list and the card.
    const std::string garden = store.index().members().begin()->first;
    CHECK(store.remove(garden) && !store.known(garden) && !files::exists(folder + "/backgrounds/" + garden + ".jpg"));
    CHECK(!store.remove(garden) && !store.remove("studio"));
}
