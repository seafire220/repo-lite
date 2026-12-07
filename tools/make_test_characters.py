"""Make the test character files Lite's own reader is checked with (tests/test_characters.cpp).

    python3 tools/make_test_characters.py [--check]

Character Studio Lite's packager (studio/lite_package.py) writes a good character file from the made-up test
character (fixtures/fixture-small.lpup), and broken ones by hand: not a zip, a file it may not hold, one too large,
a zip bomb, one missing, a character for Standard, a key in its persona, a puppet of another format or damaged, two
pictures behind it, one too large, a movement setting the puppet lacks. Character Studio Lite's own verdict on
each (accepted, or its words for why not) goes to fixtures/characters/expected.json, with its verdict on texts that
may hold an API key (Standard's patterns), so the board's reader is held to the same answers. With --check, nothing
is written: it fails if Character Studio Lite no longer says of the files kept here what expected.json holds.
"""
import io
import json
import os
import struct
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
OUT = os.path.join(ROOT, "fixtures", "characters")
sys.path.insert(0, os.path.join(ROOT, "studio"))
import lite_package  # noqa: E402

MANIFEST = {"id": "test-character", "name": "Test Character", "kind": "puppet", "author": "Lite's tests",
            "licence": "CC0-1.0", "created": "2026-12-07", "capabilities": {"emotions": True},
            "made_from": "the made-up test character"}
PERSONA = "You are Pip, a small, curious test character.\n\n## Greeting\nHello! I'm Pip.\n"


def png(width, height):
    """A PNG's first bytes: enough for the reader, which looks only at the header."""
    return b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR" + struct.pack(">II", width, height) + b"\x08\x06\x00\x00\x00"


def jpeg(width, height):
    """A JPEG's first bytes: an APP0 segment, then a start of frame with the size."""
    app0 = b"\xff\xe0" + struct.pack(">H", 16) + b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00"
    sof = b"\xff\xc0" + struct.pack(">HBHHB", 11, 8, height, width, 1) + b"\x01\x11\x00"
    return b"\xff\xd8" + app0 + sof + b"\xff\xd9"


def good_files():
    with open(os.path.join(ROOT, "fixtures", "fixture-small.lpup"), "rb") as f:
        lpup = f.read()
    index_bytes = int.from_bytes(lpup[8:12], "little")
    param = json.loads(lpup[16:16 + index_bytes].decode("utf-8"))["params"][0]["name"]
    return {"persona.md": PERSONA, "voice.json": "{}", "behaviour.json": json.dumps({"energy": 1.1}),
            "visual/lite.lpup": lpup, "ui/background.jpg": jpeg(640, 480),
            "visual/puppet.map.json": json.dumps({"head_yaw": {"param": param, "min": -30, "max": 30}, "smile": None}),
            "preview.png": png(64, 64)}


def raw_zip(files, compress=zipfile.ZIP_DEFLATED):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", compress) as z:
        for name, data in files.items():
            z.writestr(name, data.encode("utf-8") if isinstance(data, str) else data)
    return out.getvalue()


def manifest_bytes(**changes):
    m = dict(MANIFEST, format=1, **changes)
    m["for"] = changes.get("for_", "lite")
    m.pop("for_", None)
    return json.dumps(m, indent=1).encode("utf-8")


def cases():
    good = good_files()
    built = lite_package.build(good, MANIFEST)
    files = dict(good, **{"manifest.json": manifest_bytes()})
    lpup = good["visual/lite.lpup"]
    other_format = lpup[:4] + struct.pack("<I", 1) + lpup[8:]
    damaged = lpup[:-10]

    def without(name):
        return {k: v for k, v in files.items() if k != name}

    return [
        ("good.char", built),
        ("not-a-zip.char", b"this is not a zip file at all"),
        ("extra-file.char", raw_zip(dict(files, **{"notes.txt": "hello"}))),
        ("too-large.char", raw_zip(dict(files, **{"persona.md": "x" * (256 * 1024 + 1)}), zipfile.ZIP_STORED)),
        ("zip-bomb.char", raw_zip(dict(files, **{"studio/report.json": "{\"a\": \"" + "0" * 200000 + "\"}"}))),
        ("no-persona.char", raw_zip(without("persona.md"))),
        ("for-standard.char", raw_zip(dict(files, **{"manifest.json": manifest_bytes(for_="standard")}))),
        ("bad-id.char", raw_zip(dict(files, **{"manifest.json": manifest_bytes(id="Bad ID!")}))),
        ("no-name.char", raw_zip(dict(files, **{"manifest.json": manifest_bytes(name="   ")}))),
        ("key-in-persona.char", raw_zip(dict(files, **{"persona.md": PERSONA + "\napi_key: sk-proj-abcdefghij0123456789xyz\n"}))),
        ("not-json.char", raw_zip(dict(files, **{"voice.json": "{not json"}))),
        ("not-utf8.char", raw_zip(dict(files, **{"persona.md": b"caf\xe9"}))),
        ("old-puppet.char", raw_zip(dict(files, **{"visual/lite.lpup": other_format}))),
        ("damaged-puppet.char", raw_zip(dict(files, **{"visual/lite.lpup": damaged}))),
        ("not-a-puppet.char", raw_zip(dict(files, **{"visual/lite.lpup": b"NOPE" + lpup[4:]}))),
        ("two-pictures.char", raw_zip(dict(files, **{"ui/background.png": png(100, 100)}))),
        ("picture-too-large.char", raw_zip(dict(files, **{"ui/background.jpg": jpeg(1920, 1080)}))),
        ("not-a-picture.char", raw_zip(dict(files, **{"ui/background.jpg": b"GIF89a....."}))),
        ("wrong-setting.char", raw_zip(dict(files, **{"visual/puppet.map.json": json.dumps({"head_yaw": {"param": "NoSuchParam"}})}))),
        ("bad-setting.char", raw_zip(dict(files, **{"visual/puppet.map.json": json.dumps({"head_yaw": 3})}))),
    ]


SECRETS = ["sk-abcdefghijklmnopqrstuvwxyz", "sk-ant-api03-ABCDEFGHIJKLMNOPQRST", "sk-short", "task-abcdefghijklmnopqrstuvwxyz",
           "sk_car_0123456789abcdef", "my sk_car_0123456789abcdef", "xsk_car_0123456789abcdef",
           "sk_" + "0123456789abcdef" * 2, "sk_" + "0123456789ABCDEF" * 2, "AIza" + "B" * 30, "AIza" + "B" * 29,
           "gsk_" + "a1" * 10, "xai-" + "Z" * 20, "sk_live_" + "x" * 16, "pk_test_" + "x" * 16, "sk_live_" + "x" * 15,
           '{"api_key": "abcdefgh"}', '{"API-KEY" : "abcdefg"}', '{"password":"hunter22"}', '{"Token": \n "12345678"}',
           '{"apikey": "1234567"}', "api_key = abcdefghijklmnop", "XI-API-KEY:abcdefghijklmnop", "apikey: short",
           "the api key is secret", "Café sk-éabcdefghijklmnopqrstuvwxyz", "émoji 😀 AIza" + "c" * 31]


def verdict(data):
    try:
        lite_package.open_package(data)
        return "accepted"
    except lite_package.PackageError as error:
        return str(error)


def main(argv):
    made = cases()
    expected = {"characters": {name: verdict(data) for name, data in made},
                "secrets": [[t, lite_package.standard.contains_secret(t)] for t in SECRETS]}
    if "--check" in argv:
        # The files hold the time they were made, so it is Character Studio Lite's verdict on the files kept here
        # that is checked, and its verdict on the texts.
        with open(os.path.join(OUT, "expected.json"), encoding="utf-8") as f:
            kept = json.load(f)
        same = kept["secrets"] == expected["secrets"] and set(kept["characters"]) == set(expected["characters"])
        for name in kept["characters"]:
            with open(os.path.join(OUT, name), "rb") as f:
                same = same and verdict(f.read()) == kept["characters"][name]
        print("Character Studio Lite says of fixtures/characters/ what expected.json holds" if same else
              "fixtures/characters/ is out of date: run python3 tools/make_test_characters.py")
        return 0 if same else 1
    os.makedirs(OUT, exist_ok=True)
    for name, data in made:
        with open(os.path.join(OUT, name), "wb") as f:
            f.write(data)
    with open(os.path.join(OUT, "expected.json"), "w", encoding="utf-8") as f:
        json.dump(expected, f, ensure_ascii=False, indent=1)
        f.write("\n")
    for name, v in expected["characters"].items():
        print("%-26s %s" % (name, v))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
