"""Record how Standard chooses the picture behind the character, for Lite's (core/src/lite/core/backgrounds.*) to be
checked against.

    python3 tools/record_standard/record_backgrounds_rules.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/backgrounds.py, with a few pictures of the owner's (stand-ins, added on given days): the part of the day
for each hour; every choice the settings page offers; which choices it knows; the picture each choice shows at each
hour, and "photos" every few minutes over a day for several spacings; each character's choice over the device's; and
what the stage is told (its picture by name, how dim, whether it drifts), on ordinary and festive days. The result goes
to fixtures/backgrounds.json. With --check, nothing is written: it fails if MAIN chooses differently now.
"""
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "backgrounds.json")

MINE = {"my_garden_1a2b": {"title": "The garden", "added": 1796000000},
        "my_beach_ff00": {"title": "Beach", "added": 1795000000},
        "my_cat_0003": {"title": "", "added": 1796000000},
        "Bad-Id": {"title": "not an id", "added": 1}}
SETTINGS = [
    {},
    {"background": {"choice": "photos", "every": 10}},
    {"background": {"choice": "photos", "every": 0.5}},
    {"background": {"choice": "photos", "every": 37}},
    {"background": {"choice": "night", "dim": 0.3, "parallax": False}},
    {"background": {"choice": "none"}},
    {"background": {"choice": "my_beach_ff00", "dim": 0.95}},
    {"background": {"choice": "nonsense"}},
]
CHARACTERS = [{}, {"background": {"choice": "default", "dim": 0.2}}, {"background": {"choice": "room"}},
              {"background": {"choice": "photos", "dim": -1}}, {"background": {"choice": "gone_picture"}},
              {"background": {"choice": "none"}}]


def record(backgrounds):
    folder = tempfile.mkdtemp()
    store = backgrounds.Backgrounds(folder)
    os.makedirs(store.folder, exist_ok=True)
    for picture in MINE:
        if picture != "Bad-Id":
            open(os.path.join(store.folder, picture + ".jpg"), "wb").close()
    with open(store.index_path, "w") as f:
        json.dump(MINE, f)

    def name(path):
        return os.path.splitext(os.path.basename(path))[0] if path else None

    out = {"mine": MINE, "settings": SETTINGS, "characters": CHARACTERS}
    out["parts"] = [backgrounds.part_of_day(h) for h in range(24)]
    out["pictures"] = store.pictures()
    out["known"] = {c: store.known(c) for c in ["auto", "none", "photos", "studio", "spooky", "my_cat_0003", "Bad-Id",
                                                "my_nothing", "", "default"]}
    base = 1796601600   # Monday 7 December 2026, midnight UTC
    out["resolve"] = [{"choice": c, "hour": h, "picture": store.resolve(c, h, base + h * 3600, 10)}
                      for c in ["auto", "none", "photos", "studio", "party", "my_beach_ff00", "nonsense"] for h in range(24)]
    out["photos"] = [{"every": e, "t": base + m * 60, "picture": store.resolve("photos", 12, base + m * 60, e)}
                     for e in (10, 0.5, 37, 0, None, 240) for m in range(0, 24 * 60, 7)]
    specs = []
    for i, settings in enumerate(SETTINGS):
        for k, character in enumerate(CHARACTERS):
            for festive in (None, "party", "studio"):
                for hour in (3, 9, 15, 19):
                    spec = store.stage_spec(settings, character, hour, festive=festive, now=base + hour * 3600)
                    choice, dim, parallax = store.choice_for(settings, character)
                    specs.append({"settings": i, "character": k, "festive": festive, "hour": hour,
                                  "choice": [choice, dim, parallax],
                                  "spec": None if spec is None else dict(spec, path=name(spec["path"]))})
    out["specs"] = specs
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    os.environ["TZ"] = "UTC"
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    import companion.backgrounds as backgrounds  # noqa: E402  (the main project's)
    backgrounds.draw_builtin = lambda name, size=None: __import__("PIL.Image").Image.new("RGB", (4, 4))   # no drawing
    now = json.loads(json.dumps(record(backgrounds)))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            if json.load(f) != now:
                print("Standard no longer chooses backgrounds as fixtures/backgrounds.json holds: record it again "
                      "(python3 tools/record_standard/record_backgrounds_rules.py MAIN) and make Lite's follow")
                return 1
        print("fixtures/backgrounds.json is how Standard chooses backgrounds")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/backgrounds.json (%d specs)" % len(now["specs"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
