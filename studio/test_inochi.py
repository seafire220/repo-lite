"""Tests for inochi.py, Character Studio Lite's reader of any rigged Inochi2D puppet, on the two made-up test
characters: it must work a puppet out as Standard's renderer does, and refuse or leave out what Standard does."""
import json
import os
import struct
import sys
import unittest

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "shared", "studio"))
import inochi  # noqa: E402
import lite_fixture  # noqa: E402
import lite_fixture_rig  # noqa: E402
import live2d_export  # noqa: E402

FIXTURES = os.path.join(HERE, "..", "fixtures")


def payload(data):
    length = struct.unpack(">I", data[8:12])[0]
    return json.loads(data[12:12 + length]), data[12 + length:]


def rebuild(document, rest):
    text = json.dumps(document, separators=(",", ":")).encode()
    return inochi.MAGIC + struct.pack(">I", len(text)) + text + rest


def walk(node, out=None):
    out = [] if out is None else out
    out.append(node)
    for child in node.get("children") or []:
        walk(child, out)
    return out


class StudioPuppetTest(unittest.TestCase):
    """On a puppet Character Studio rigged, the reader agrees with the studio's own (Standard's chain)."""

    @classmethod
    def setUpClass(cls):
        cls.data = lite_fixture.build()
        cls.mine, cls.theirs = inochi.Puppet(cls.data), live2d_export.Puppet(cls.data)

    def test_parts_are_where_the_studios_reader_puts_them(self):
        rng = np.random.default_rng(5)
        worst = 0.0
        for k in range(40):
            values = {p.name: float(rng.uniform(p.lo, p.hi)) for p in self.theirs.params} if k else self.theirs.defaults()
            frame = self.mine.frame(values)
            for part in self.theirs.parts:
                node = self.mine.by_uuid[part.uuid]
                worst = max(worst, float(np.abs(frame.points(node) - self.theirs.world(part, values)).max()))
                self.assertAlmostEqual(frame.opacity[node.index], self.theirs.opacity(part, values), places=9)
        self.assertLess(worst, 1e-6)

    def test_the_drawing_order_is_the_studios(self):
        theirs = [p.name for p in sorted(self.theirs.parts, key=lambda p: -p.abs_zsort())]
        self.assertEqual([n.name for n, _ in self.mine.frame().order()], theirs)


class RigTest(unittest.TestCase):
    """The hand-rigged test character, against what was recorded (fixtures/rig/expected.json)."""

    @classmethod
    def setUpClass(cls):
        with open(os.path.join(FIXTURES, "rig", "fixture.inp"), "rb") as f:
            cls.data = f.read()
        with open(os.path.join(FIXTURES, "rig", "expected.json"), encoding="utf-8") as f:
            cls.expected = json.load(f)
        cls.puppet = inochi.Puppet(cls.data)

    def test_the_stored_rig_is_the_one_the_script_makes(self):
        self.assertEqual(lite_fixture_rig.build(), self.data)

    def test_poses_are_as_recorded(self):
        for pose in self.expected["poses"]:
            values = {k: tuple(v) if isinstance(v, list) else v for k, v in pose["set"].items()}
            frame = self.puppet.frame(dict(self.puppet.defaults(), **values))
            for part in self.puppet.parts:
                want = np.array(pose["parts"][part.name]["points"]).reshape(-1, 2)
                self.assertLess(float(np.abs(frame.points(part) - want).max()), 1e-3, (pose["name"], part.name))
            order = [[n.name] + [c.name for c in inside] for n, inside in frame.order()]
            self.assertEqual(order, pose["order"], pose["name"])

    def test_what_standard_leaves_out_is_listed(self):
        words = " ".join(self.puppet.left_out)
        self.assertIn("Cubic", words)
        self.assertIn("transform.t.z", words)
        self.assertIn("inside a composite", words)
        self.assertEqual(self.puppet.left_out, self.expected["left_out"])

    def test_a_part_switched_off_is_drawn_as_standard_draws_it(self):
        names = [n.name for n, _ in self.puppet.frame().order()]
        self.assertIn("60_hair_front", names)

    def test_a_binding_to_the_nearest_key_steps(self):
        lid = self.puppet.parts[[p.name for p in self.puppet.parts].index("34_lid_l")]
        self.assertEqual(self.puppet.frame({"Eye:: Blink": 0.74}).opacity[lid.index], 0.0)
        self.assertEqual(self.puppet.frame({"Eye:: Blink": 0.76}).opacity[lid.index], 1.0)

    def test_a_node_locked_to_the_root_stays_while_its_parent_moves(self):
        shadow = self.puppet.parts[[p.name for p in self.puppet.parts].index("05_ground_shadow")]
        body = self.puppet.parts[[p.name for p in self.puppet.parts].index("10_body")]
        still, moved = self.puppet.frame(), self.puppet.frame({"Body:: Yaw-Pitch": (1.0, 0.5)})
        self.assertLess(float(np.abs(still.points(shadow) - moved.points(shadow)).max()), 1e-9)
        self.assertGreater(float(np.abs(still.points(body) - moved.points(body)).max()), 30.0)


class RefusalTest(unittest.TestCase):
    """What Standard's renderer cannot play is refused, with its reason."""

    @classmethod
    def setUpClass(cls):
        cls.document, cls.rest = payload(lite_fixture_rig.build())

    def refused(self, change, words):
        document = json.loads(json.dumps(self.document))
        change(document)
        with self.assertRaisesRegex(inochi.PuppetError, words):
            inochi.Puppet(rebuild(document, self.rest))

    def node(self, document, name):
        return next(n for n in walk(document["nodes"]) if n.get("name") == name)

    def test_a_mesh_group(self):
        self.refused(lambda d: self.node(d, "eyes").update(type="MeshGroup"), "does not support yet: MeshGroup")

    def test_a_composite_inside_a_composite(self):
        def change(d):
            inner = json.loads(json.dumps(self.node(d, "70_hair_shadows")))
            for n in walk(inner):
                n["uuid"] += 100000
            self.node(d, "70_hair_shadows")["children"].append(inner)
        self.refused(change, "holds another composite")

    def test_a_composite_used_as_a_mask(self):
        def change(d):
            self.node(d, "31_iris_l")["masks"] = [{"source": self.node(d, "70_hair_shadows")["uuid"], "mode": "Mask"}]
        self.refused(change, "masked by a composite")

    def test_two_pendulums_on_one_setting(self):
        def change(d):
            self.node(d, "phys_Hair")["param"] = self.node(d, "phys_Ribbon")["param"]
        self.refused(change, "two physics nodes")

    def test_keys_that_do_not_run_from_0_to_1(self):
        def change(d):
            d["param"][1]["axis_points"][0] = [0.1, 0.5, 1.0]
        self.refused(change, "run from 0 to 1")


class CellTest(unittest.TestCase):
    """Where a value lies among the keys, as Inox2D finds it."""

    def test_on_between_and_beyond_the_keys(self):
        keys = [0.0, 0.25, 0.5, 1.0]
        self.assertEqual(inochi.axis_cell(keys, 0.0, 1.0, 0.25)[:2], (1, 2))     # on a key: it and the next
        self.assertEqual(inochi.axis_cell(keys, 0.0, 1.0, 0.3)[:2], (1, 2))
        self.assertEqual(inochi.axis_cell(keys, 0.0, 1.0, 1.0)[:3], (2, 3, 1.0))  # at the end: the last pair
        self.assertEqual(inochi.axis_cell(keys, 0.0, 1.0, 5.0)[:3], (2, 3, 1.0))
        self.assertEqual(inochi.axis_cell(keys, 0.0, 1.0, float("nan"))[:3], (0, 1, 0.0))   # not a number: the minimum
        self.assertEqual(inochi.axis_cell([0.0], 0.0, 0.0, 0.7)[:2], (0, 0))

    def test_nearest_goes_to_the_first_key_when_halfway(self):
        self.assertEqual(inochi.interpolate(0.5, 0.0, 1.0, 3.0, 9.0, True), 3.0)
        self.assertEqual(inochi.interpolate(0.51, 0.0, 1.0, 3.0, 9.0, True), 9.0)
        self.assertEqual(inochi.interpolate(0.25, 0.0, 1.0, 3.0, 9.0, False), 4.5)


if __name__ == "__main__":
    unittest.main()
