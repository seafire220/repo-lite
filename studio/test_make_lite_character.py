"""Tests for Character Studio Lite: Lite's characters made from an Inochi2D puppet and from a Standard character,
and Lite's character file refusing what it must."""
import argparse
import io
import json
import os
import sys
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "shared", "core"))

import lite_export  # noqa: E402
import lite_package  # noqa: E402
import make_lite_character as M  # noqa: E402
from companion import package as standard  # noqa: E402

FIXTURE = os.path.join(HERE, "..", "fixtures")


def args(**over):
    base = dict(labels=None, see_through=None, weights=None, device="cpu", persona=None, author="tester",
                still_arms=set(), exact=False)
    base.update(over)
    return argparse.Namespace(**base)


def fixture_puppet():
    with open(os.path.join(FIXTURE, "fixture.inp"), "rb") as f:
        return f.read()


class FromPuppetTest(unittest.TestCase):
    def test_an_inochi2d_puppet_becomes_a_lite_character(self):
        path = os.path.join(FIXTURE, "fixture.inp")
        data, report = M.make(path, "Ada Lovelace", args(), "/nonexistent")
        files = lite_package.open_package(data)
        manifest = json.loads(files["manifest.json"])
        self.assertEqual(manifest["for"], "lite")
        self.assertEqual(manifest["id"], "ada-lovelace")
        self.assertIn("You are Ada Lovelace", files["persona.md"].decode())
        lite = lite_export.LitePuppet(files["visual/lite.lpup"])
        self.assertEqual(len(lite.parts), 12)
        self.assertLess(report["check"]["max_px"], 0.01)


class FromStandardTest(unittest.TestCase):
    def test_a_standard_character_keeps_its_personality(self):
        files = {"persona.md": "You are Bea, who loves trains.", "visual/puppet.inp": fixture_puppet(),
                 "voice.json": json.dumps({"note": "x"}), "behaviour.json": json.dumps({"emotions": ["neutral"]})}
        data = standard.build(files, {"id": "bea", "name": "Bea", "kind": "puppet", "author": "a"})
        out, _ = M.from_standard(data)[0], None
        lite = lite_package.build(*M.from_standard(data)[:2])
        opened = lite_package.open_package(lite)
        self.assertEqual(opened["persona.md"].decode(), "You are Bea, who loves trains.")
        self.assertEqual(json.loads(opened["manifest.json"])["id"], "bea")
        self.assertIn("visual/lite.lpup", out)

    def test_its_movement_settings_and_the_picture_behind_it_come_too(self):
        from PIL import Image
        big = io.BytesIO()
        Image.new("RGB", (3000, 2000), (20, 120, 200)).save(big, "WEBP")
        movement = {"mouth_open": {"param": "ParamMouthOpenY", "axis": "x", "min": 0, "max": 1}, "cheek": None}
        files = {"persona.md": "You are Bea.", "visual/puppet.inp": fixture_puppet(),
                 "visual/puppet.map.json": json.dumps(movement), "ui/background.webp": big.getvalue()}
        data = standard.build(files, {"id": "bea", "name": "Bea", "kind": "puppet", "author": "a"})
        opened = lite_package.open_package(lite_package.build(*M.from_standard(data)[:2]))
        self.assertEqual(json.loads(opened["visual/puppet.map.json"]), movement)
        picture = opened["ui/background.jpg"]
        self.assertEqual(picture[:3], b"\xff\xd8\xff")                       # a JPEG, as the board reads best
        self.assertEqual(lite_package._picture_size("ui/background.jpg", picture), (1280, 853))
        self.assertNotIn("ui/background.webp", opened)

    def test_a_character_without_an_inochi2d_puppet_is_refused(self):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            z.writestr("manifest.json", json.dumps({"format": 1, "id": "v", "name": "V", "kind": "puppet"}))
            z.writestr("persona.md", "x")
        with self.assertRaisesRegex(ValueError, "no Inochi2D puppet"):
            M.from_standard(buf.getvalue())


class PackageTest(unittest.TestCase):
    def setUp(self):
        self.files, self.manifest, _ = M.from_puppet(fixture_puppet(), "Cleo")

    def test_it_holds_only_lites_files_and_no_keys(self):
        good = lite_package.build(self.files, self.manifest)
        self.assertEqual(json.loads(lite_package.open_package(good)["manifest.json"])["for"], "lite")
        for change, words in ((dict(self.files, **{"visual/puppet.inp": b"x"}), "no file called"),
                              (dict(self.files, **{"persona.md": "key: sk-ant-" + "a" * 30}), "API key"),
                              (dict(self.files, **{"visual/lite.lpup": b"NOPE" + b"\0" * 12}), "not a Lite puppet")):
            with self.assertRaisesRegex(lite_package.PackageError, words):
                lite_package.build(change, self.manifest)

    def test_the_picture_behind_and_the_movement_settings_are_checked(self):
        from PIL import Image

        def picture(size, kind):
            out = io.BytesIO()
            Image.new("RGB", size, (1, 2, 3)).save(out, kind)
            return out.getvalue()
        good = dict(self.files, **{"ui/background.png": picture((800, 600), "PNG"),
                                   "visual/puppet.map.json": json.dumps({"mouth_open": {"param": "ParamMouthOpenY"}})})
        lite_package.open_package(lite_package.build(good, self.manifest))
        for change, words in (
                ({"ui/background.jpg": picture((2000, 900), "JPEG")}, "at most 1280"),
                ({"ui/background.jpg": b"not a picture at all"}, "not a JPEG"),
                ({"ui/background.png": picture((8, 8), "PNG"), "ui/background.jpg": picture((8, 8), "JPEG")}, "not two"),
                ({"visual/puppet.map.json": json.dumps({"mouth_open": {"param": "ParamNoSuch"}})}, "does not have"),
                ({"visual/puppet.map.json": json.dumps(["mouth_open"])}, "object of controls")):
            with self.assertRaisesRegex(lite_package.PackageError, words):
                lite_package.build(dict(self.files, **change), self.manifest)

    def test_a_standard_character_is_not_lites(self):
        data = standard.build({"persona.md": "x", "visual/puppet.inp": fixture_puppet()},
                              {"id": "s", "name": "S", "kind": "puppet"})
        with self.assertRaisesRegex(lite_package.PackageError, "no file called|Character Studio Lite"):
            lite_package.open_package(data)


if __name__ == "__main__":
    unittest.main()
