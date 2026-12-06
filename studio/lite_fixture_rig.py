#!/usr/bin/env python3
"""A second made-up character for Lite's tests: one rigged the way people rig their own in Inochi Creator.

    lite_fixture_rig.py OUT_DIR

Drawn from plain shapes (nobody's art), it uses what hand-made Inochi2D puppets use and the studio's own do not:
settings with two axes ("Head:: Yaw-Pitch", "Mouth:: Shape", the Inochi2D names), a binding that goes to the
nearest key, a setting that changes the drawing order (the hand goes behind the body and in front), a joint
locked to the root (the shadow on the ground stays while the body moves), masks (the irises inside the eye
whites, the shines inside them but not under the lids), every blend mode, a tint and a screen tint, a composite
(shadows drawn together, then laid on the hair as one, with masks on its parts that Standard does not draw), a
spring pendulum giving a two-axis setting, and bindings Standard cannot read (cubic, a depth move), which it leaves
out. Writes into OUT_DIR (fixtures/rig/ for Lite's tests):

  fixture.inp         the character as an Inochi2D puppet, as Standard plays it
  fixture.lpup        Lite's copy with every picture in 32 bits (for checking Lite's drawing)
  fixture-small.lpup  Lite's copy as Character Studio Lite makes it
  expected.json       in a set of poses: where each part's points are, how opaque each part and composite is, and
                      the drawing order (Standard's rules, inochi.py); and what the pendulums give while the body
                      moves (lite_export.Physics)

Standard's pictures of it (frames/) are drawn by tools/record_standard/record_frames.py.
"""
import io
import json
import math
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import inochi  # noqa: E402
import lite_export  # noqa: E402
from lite_fixture import Ids, drawing, gradient_fill, mesh, node  # noqa: E402

PHYSICS_DT = 1.0 / 60.0
PHYSICS_FRAMES = 300
SKIN, SKIN_DARK = (250, 222, 200), (214, 170, 150)
HAIR, HAIR_DARK = (90, 120, 170), (40, 60, 110)
CLOTH, CLOTH_DARK = (200, 90, 80), (130, 40, 40)

# Named poses; a two-axis setting takes [x, y]. Anything not named stays at its default.
POSES = [
    ("rest", {}),
    ("look up left", {"Head:: Yaw-Pitch": [-1.0, 1.0]}),
    ("look down right", {"Head:: Yaw-Pitch": [1.0, -1.0]}),
    ("look a little", {"Head:: Yaw-Pitch": [0.4, -0.3]}),
    ("tilt", {"Head:: Roll": 15.0}),
    ("body aside", {"Body:: Yaw-Pitch": [1.0, 0.5]}),
    ("mouth open", {"Mouth:: Shape": [0.5, 1.0]}),
    ("mouth wide", {"Mouth:: Shape": [1.0, 0.3]}),
    ("blink nearly", {"Eye:: Blink": 0.74}),
    ("blink", {"Eye:: Blink": 0.76}),
    ("glance", {"Gaze": [1.0, -1.0]}),
    ("hand behind", {"Arm:: Move": -1.0}),
    ("hand in front", {"Arm:: Move": 1.0}),
    ("glow", {"Glow": 1.0}),
    ("shadows half", {"Shadows": 0.5}),
    ("all at once", {"Head:: Yaw-Pitch": [-0.6, 0.4], "Head:: Roll": -8.0, "Body:: Yaw-Pitch": [-0.5, 0.2],
                     "Mouth:: Shape": [0.2, 0.6], "Eye:: Blink": 0.3, "Gaze": [-0.5, 0.5], "Arm:: Move": 0.4,
                     "Glow": 0.6, "Shadows": 0.8}),
]


def rig_part(ids, name, box, texture, **extra):
    verts, uvs, indices = mesh(box, step=16.0)
    out = node(ids, name, (0, 0), [], "Part")
    out.update({"zsort": -float(name[:2]) / 10.0,
                "mesh": {"verts": verts, "uvs": uvs, "indices": indices, "origin": [0.0, 0.0]},
                "textures": [texture, 4294967295, 4294967295], "blend_mode": "Normal", "tint": [1.0, 1.0, 1.0],
                "screenTint": [0.0, 0.0, 0.0], "emissionStrength": 1.0, "mask_threshold": 0.5, "opacity": 1.0})
    out.update(extra)
    return out


def grid(target, kind, values, mode="Linear"):
    """A binding on a two-axis setting: values[x][y]."""
    return {"node": target["uuid"], "param_name": kind, "values": values,
            "isSet": [[True] * len(row) for row in values], "interpolate_mode": mode}


def line(target, kind, values, mode="Linear"):
    """A binding on a one-axis setting."""
    return grid(target, kind, [[v] for v in values], mode)


def pts(p):
    return np.array(p["mesh"]["verts"], float).reshape(-1, 2)


def offsets(p, dx, dy):
    return np.round(np.tile([dx, dy], (len(pts(p)), 1)), 4).tolist()


def param(ids, name, lo, hi, default, axes, bindings, two=False):
    lo, hi, default = (list(lo), list(hi), list(default)) if two else ([lo, 0.0], [hi, 0.0], [default, 0.0])
    return {"uuid": ids(), "name": name, "is_vec2": two, "min": lo, "max": hi, "defaults": default,
            "axis_points": axes if two else [axes, [0.0]], "merge_mode": "Additive", "bindings": bindings}


def build():
    """The puppet's bytes."""
    ids = Ids()
    pictures = []

    def picture(box, paint):
        pictures.append(drawing(box, paint))
        return len(pictures) - 1

    def shape(fill, kind="ellipse", blur=0.0, outline=None):
        def paint(d, size, s, im):
            if blur:
                mask = Image.new("L", size, 0)
                getattr(ImageDraw.Draw(mask), kind)((2 * s, 2 * s, size[0] - 2 * s, size[1] - 2 * s), fill=255)
                mask = mask.filter(ImageFilter.GaussianBlur(blur * s))
                layer = Image.new("RGBA", size, fill[:3] + (0,))
                layer.putalpha(mask.point(lambda v: v * fill[3] // 255))
                im.alpha_composite(layer)
            else:
                getattr(d, kind)((1 * s, 1 * s, size[0] - 1 * s, size[1] - 1 * s), fill=fill,
                                 **({"outline": outline, "width": int(2 * s)} if outline else {}))
        return paint

    def body_paint(d, size, s, im):
        mask = Image.new("L", size, 0)
        ImageDraw.Draw(mask).rounded_rectangle((4 * s, 4 * s, size[0] - 4 * s, size[1] - 1), radius=40 * s, fill=255)
        gradient_fill(im, mask, CLOTH, CLOTH_DARK)

    def face_paint(d, size, s, im):
        mask = Image.new("L", size, 0)
        ImageDraw.Draw(mask).ellipse((3 * s, 3 * s, size[0] - 3 * s, size[1] - 3 * s), fill=255)
        gradient_fill(im, mask, SKIN, SKIN_DARK)

    def hair_paint(d, size, s, im):
        mask = Image.new("L", size, 0)
        m = ImageDraw.Draw(mask)
        m.ellipse((0, -size[1] * 0.5, size[0], size[1] * 0.8), fill=255)
        for i in range(6):
            x = size[0] * (0.1 + 0.16 * i)
            m.polygon([(x - 12 * s, size[1] * 0.55), (x + 12 * s, size[1] * 0.55), (x, size[1])], fill=230)
        gradient_fill(im, mask, HAIR, HAIR_DARK)

    def iris_paint(d, size, s, im):
        d.ellipse((0, 0, size[0], size[1]), fill=(70, 40, 130, 255))
        r = size[0] * 0.22
        d.ellipse((size[0] / 2 - r, size[1] / 2 - r, size[0] / 2 + r, size[1] / 2 + r), fill=(15, 10, 30, 255))

    def ribbon_paint(d, size, s, im):
        d.polygon([(0, 0), (size[0], 0), (size[0] * 0.75, size[1]), (size[0] * 0.25, size[1])], fill=(230, 60, 120, 255))

    # Parts, in their own nodes' units: "body" at the hips, "head" at the chin, the eyes inside the head.
    body = rig_part(ids, "10_body", (-120, -210, 120, 0), picture((-120, -210, 120, 0), body_paint))
    ground = rig_part(ids, "05_ground_shadow", (-140, -20, 140, 30),
                      picture((-140, -20, 140, 30), shape((60, 40, 80, 200), blur=6.0)), blend_mode="Multiply")
    hand = rig_part(ids, "16_hand", (-160, -120, -100, -60), picture((-160, -120, -100, -60), shape(SKIN + (255,))))
    face = rig_part(ids, "20_face", (-80, -150, 80, 0), picture((-80, -150, 80, 0), face_paint))
    white_l = rig_part(ids, "30_eye_white_l", (-56, -90, -16, -60), picture((-56, -90, -16, -60), shape((255, 255, 255, 255))))
    white_r = rig_part(ids, "30_eye_white_r", (16, -90, 56, -60), picture((16, -90, 56, -60), shape((255, 255, 255, 255))))
    iris_box_l, iris_box_r = (-50, -96, -22, -54), (22, -96, 50, -54)
    iris_l = rig_part(ids, "31_iris_l", iris_box_l, picture(iris_box_l, iris_paint))
    iris_r = rig_part(ids, "31_iris_r", iris_box_r, picture(iris_box_r, iris_paint))
    shine_l = rig_part(ids, "32_shine_l", (-44, -92, -30, -78), picture((-44, -92, -30, -78), shape((255, 255, 255, 230))),
                       mask_threshold=0.2)
    lid_l = rig_part(ids, "34_lid_l", (-58, -96, -14, -76), picture((-58, -96, -14, -76), shape(SKIN_DARK + (255,), "rectangle")))
    lid_r = rig_part(ids, "34_lid_r", (14, -96, 58, -76), picture((14, -96, 58, -76), shape(SKIN_DARK + (255,), "rectangle")))
    blush_l = rig_part(ids, "40_blush_l", (-70, -60, -30, -40), picture((-70, -60, -30, -40), shape((240, 120, 140, 200), blur=3.0)),
                       blend_mode="Multiply")
    blush_r = rig_part(ids, "41_blush_r", (30, -60, 70, -40), picture((30, -60, 70, -40), shape((240, 120, 140, 200), blur=3.0)),
                       blend_mode="Screen")
    glow = rig_part(ids, "42_glow", (-60, -230, 60, -170), picture((-60, -230, 60, -170), shape((250, 220, 90, 180), blur=8.0)),
                    blend_mode="LinearDodge")
    spark = rig_part(ids, "43_spark", (40, -200, 90, -150), picture((40, -200, 90, -150), shape((120, 120, 200, 255), blur=4.0)),
                     blend_mode="ColorDodge")
    mouth = rig_part(ids, "50_mouth", (-24, -40, 24, -20), picture((-24, -40, 24, -20), shape((150, 40, 60, 255))))
    hair = rig_part(ids, "60_hair_front", (-95, -170, 95, -60), picture((-95, -170, 95, -60), hair_paint),
                    tint=[0.85, 0.95, 1.0], screenTint=[0.15, 0.0, 0.25], enabled=False)   # switched off: Standard draws it
    shadow_a = rig_part(ids, "71_shadow_a", (-90, -150, 10, -80), picture((-90, -150, 10, -80), shape((70, 60, 120, 230), blur=4.0)))
    shadow_b = rig_part(ids, "72_shadow_b", (-40, -160, 60, -90), picture((-40, -160, 60, -90), shape((200, 80, 80, 255))),
                        blend_mode="ClipToLower")
    shadow_cut = rig_part(ids, "73_shadow_cut", (-70, -130, -20, -100), picture((-70, -130, -20, -100), shape((0, 0, 0, 255))),
                          blend_mode="SliceFromLower")
    ribbon = rig_part(ids, "90_ribbon", (-30, -10, 30, 70), picture((-30, -10, 30, 70), ribbon_paint))

    # Masks: the irises inside the eye whites; the shine inside the white but not under the lid.
    iris_l["masks"] = [{"source": white_l["uuid"], "mode": "Mask"}]
    iris_r["masks"] = [{"source": white_r["uuid"], "mode": "Mask"}]
    shine_l["masks"] = [{"source": white_l["uuid"], "mode": "Mask"}, {"source": lid_l["uuid"], "mode": "DodgeMask"}]
    shadow_a["masks"] = [{"source": face["uuid"], "mode": "Mask"}]     # inside a composite: Standard draws no mask

    shadows = node(ids, "70_hair_shadows", (0, 0), [shadow_a, shadow_b, shadow_cut], "Composite",
                   zsort=-6.5, opacity=0.8, blend_mode="Multiply", tint=[1.0, 0.9, 0.9], screenTint=[0.0, 0.0, 0.0],
                   mask_threshold=0.5)
    eyes = node(ids, "eyes", (0, 0), [white_l, white_r, iris_l, iris_r, shine_l, lid_l, lid_r])
    head = node(ids, "head", (0, -215), [face, eyes, blush_l, blush_r, mouth, hair, shadows, glow, spark])
    ground_node = node(ids, "ground", (500, 900), [ground], lockToRoot=True)   # placed from the root: stays put
    ribbon_node = node(ids, "ribbon", (0, -230), [ribbon])
    body_node = node(ids, "body", (500, 900), [body, hand, head, ribbon_node, ground_node])
    spring = node(ids, "phys_Ribbon", (0, -230), [], "SimplePhysics", param=None, model_type="SpringPendulum",
                  map_mode="XY", gravity=1.0, length=60.0, frequency=1.5, angle_damping=1.0, length_damping=1.0,
                  output_scale=[1.0, 1.0], local_only=False)
    ribbon_node["children"].append(spring)
    pendulum = node(ids, "phys_Hair", (500, 600), [], "SimplePhysics", param=None, model_type="Pendulum",
                    map_mode="AngleLength", gravity=1.0, length=100.0, frequency=1.0, angle_damping=0.9,
                    length_damping=0.5, output_scale=[2.0, 1.0], local_only=False)
    root = node(ids, "Root", (0, 0), [body_node, pendulum])

    depth = {"20_face": 0.4, "30_eye_white_l": 1.0, "30_eye_white_r": 1.0, "31_iris_l": 1.1, "31_iris_r": 1.1,
             "32_shine_l": 1.1, "34_lid_l": 1.0, "34_lid_r": 1.0, "40_blush_l": 0.8, "41_blush_r": 0.8,
             "50_mouth": 0.9, "60_hair_front": 1.3, "71_shadow_a": 1.3, "72_shadow_b": 1.3, "73_shadow_cut": 1.3}
    turned = [face, white_l, white_r, iris_l, iris_r, shine_l, lid_l, lid_r, blush_l, blush_r, mouth, hair,
              shadow_a, shadow_b, shadow_cut]

    def look(p):     # the head's parts, moved by depth across a 3 x 3 grid of yaw and pitch
        k = depth[p["name"]]
        return [[offsets(p, 12.0 * k * x, -8.0 * k * y) for y in (-1, 0, 1)] for x in (-1, 0, 1)]

    def mouth_shape():   # 3 widths by 5 openings
        out = []
        p = pts(mouth)
        for w in (-1, 0, 1):
            row = []
            for o in (0.0, 0.25, 0.5, 0.75, 1.0):
                dx = p[:, 0] * 0.4 * w
                dy = np.where(p[:, 1] > -30, 14.0 * o, -2.0 * o)
                row.append(np.round(np.stack([dx, dy], 1), 4).tolist())
            out.append(row)
        return out

    def ribbon_sway():   # the ribbon's tip swings with the two-axis setting the spring gives
        p = pts(ribbon)
        share = (p[:, 1] - p[:, 1].min()) / (p[:, 1].max() - p[:, 1].min())
        return [[np.round(np.stack([share * 30.0 * x, share * 20.0 * y], 1), 4).tolist() for y in (-1, 0, 1)]
                for x in (-1, 0, 1)]

    def hair_sway(amount):
        p = pts(hair)
        share = (p[:, 1] - p[:, 1].min()) / (p[:, 1].max() - p[:, 1].min())
        return np.round(np.stack([share * amount, np.zeros(len(p))], 1), 4).tolist()

    params = [
        param(ids, "Head:: Yaw-Pitch", (-1.0, -1.0), (1.0, 1.0), (0.0, 0.0), [[0.0, 0.5, 1.0], [0.0, 0.5, 1.0]],
              [grid(p, "deform", look(p)) for p in turned]
              + [grid(head, "transform.t.x", [[-6.0] * 3, [0.0] * 3, [6.0] * 3])], two=True),
        param(ids, "Head:: Roll", -30.0, 30.0, 0.0, [0.0, 0.5, 1.0], [line(head, "transform.r.z", [-0.4, 0.0, 0.4])]),
        param(ids, "Body:: Yaw-Pitch", (-1.0, -1.0), (1.0, 1.0), (0.0, 0.0), [[0.0, 1.0], [0.0, 1.0]],
              [grid(body_node, "transform.t.x", [[-40.0, -40.0], [40.0, 40.0]]),
               grid(body_node, "transform.t.y", [[10.0, -10.0], [10.0, -10.0]])], two=True),
        param(ids, "Mouth:: Shape", (-1.0, 0.0), (1.0, 1.0), (0.0, 0.0), [[0.0, 0.5, 1.0], [0.0, 0.25, 0.5, 0.75, 1.0]],
              [grid(mouth, "deform", mouth_shape())], two=True),
        param(ids, "Eye:: Blink", 0.0, 1.0, 0.0, [0.0, 0.5, 1.0],
              [line(lid_l, "opacity", [0.0, 0.0, 1.0], "Nearest"), line(lid_r, "opacity", [0.0, 0.0, 1.0], "Nearest")]),
        param(ids, "Gaze", (-1.0, -1.0), (1.0, 1.0), (0.0, 0.0), [[0.0, 1.0], [0.0, 1.0]],
              [grid(p, "transform.t.x", [[-7.0, -7.0], [7.0, 7.0]]) for p in (iris_l, iris_r, shine_l)]
              + [grid(p, "transform.t.y", [[5.0, -5.0], [5.0, -5.0]]) for p in (iris_l, iris_r, shine_l)], two=True),
        param(ids, "Arm:: Move", -1.0, 1.0, 0.0, [0.0, 0.5, 1.0],
              [line(hand, "zSort", [0.8, 0.0, -0.5]), line(hand, "transform.r.z", [0.3, 0.0, -0.3]),
               line(hand, "transform.t.z", [-5.0, 0.0, 5.0])]),                          # a depth move: left out
        param(ids, "Glow", 0.0, 1.0, 0.0, [0.0, 1.0],
              [line(glow, "opacity", [0.0, 1.0]), line(spark, "opacity", [0.0, 0.8]),
               line(glow, "transform.t.y", [0.0, -20.0], "Cubic")]),                     # cubic: left out
        param(ids, "Shadows", 0.0, 1.0, 1.0, [0.0, 1.0], [line(shadows, "opacity", [0.0, 1.0])]),
        param(ids, "Ribbon:: Physics", (-1.0, -1.0), (1.0, 1.0), (0.0, 0.0), [[0.0, 0.5, 1.0], [0.0, 0.5, 1.0]],
              [grid(ribbon, "deform", ribbon_sway())], two=True),
        param(ids, "Hair:: Physics", -1.0, 1.0, 0.0, [0.0, 0.5, 1.0],
              [line(hair, "deform", [hair_sway(-12.0), hair_sway(0.0), hair_sway(12.0)])]),
    ]
    by_name = {p["name"]: p for p in params}
    spring["param"] = by_name["Ribbon:: Physics"]["uuid"]
    pendulum["param"] = by_name["Hair:: Physics"]["uuid"]

    data = {"meta": {"name": "rig", "version": "1.0-alpha", "thumbnailId": 4294967295, "preservePixels": False},
            "physics": {"pixelsPerMeter": 1000.0, "gravity": 9.8}, "nodes": root, "param": params,
            "automation": [], "animations": {}}
    payload = json.dumps(data, separators=(",", ":")).encode()
    rest = b"TEX_SECT" + struct.pack(">I", len(pictures))
    for im in pictures:
        out = io.BytesIO()
        im.save(out, "PNG", optimize=True)
        rest += struct.pack(">I", len(out.getvalue())) + b"\x00" + out.getvalue()
    return inochi.MAGIC + struct.pack(">I", len(payload)) + payload + rest


def body_moves(frames=PHYSICS_FRAMES):
    """Body:: Yaw-Pitch over the physics check: a quick move aside and up, a hold, back, then stillness."""
    out = []
    for i in range(frames):
        t = i * PHYSICS_DT
        x = math.sin(min(t, 1.0) * math.pi / 2) if t < 2.0 else max(0.0, 1.0 - (t - 2.0))
        y = 0.5 * math.sin(math.pi * min(t, 1.5) / 1.5)
        out.append([round(x, 4), round(y, 4)])
    return out


def expected(inp_bytes, lite_bytes):
    puppet = inochi.Puppet(inp_bytes)
    lite = lite_export.LitePuppet(lite_bytes)
    poses = []
    for name, values in POSES:
        frame = puppet.frame(dict(puppet.defaults(), **{k: tuple(v) if isinstance(v, list) else v
                                                        for k, v in values.items()}))
        order = [[n.name] + [c.name for c in inside] for n, inside in frame.order()]
        poses.append({"name": name, "set": values, "order": order,
                      "parts": {p.name: {"points": [round(float(v), 4) for v in frame.points(p).ravel()],
                                         "opacity": round(float(frame.opacity[p.index]), 6)} for p in puppet.parts},
                      "composites": {n.name: round(float(frame.opacity[n.index]), 6)
                                     for n in puppet.nodes if n.type == "Composite"}})
    physics = lite_export.Physics(lite)
    moves = body_moves()
    outputs = []
    for value in moves:
        result = physics.step(dict(lite.defaults(), **{"Body:: Yaw-Pitch": tuple(value)}), PHYSICS_DT)
        outputs.append({k: [round(v[0], 6), round(v[1], 6)] if isinstance(v, tuple) else round(v, 6)
                        for k, v in sorted(result.items())})
    return {"note": "Made by Lite's studio/lite_fixture_rig.py; do not edit.", "poses": poses,
            "left_out": puppet.left_out,
            "physics": {"dt": PHYSICS_DT, "setting": "Body:: Yaw-Pitch", "values": moves, "outputs": outputs}}


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        return 2
    out_dir = argv[1]
    os.makedirs(out_dir, exist_ok=True)
    inp = build()
    exact, _ = lite_export.export(inp, name="rig", exact=True)
    small, report = lite_export.export(inp, name="rig")
    files = {"fixture.inp": inp, "fixture.lpup": exact, "fixture-small.lpup": small,
             "expected.json": json.dumps(expected(inp, exact), separators=(",", ":")).encode()}
    for name, data in files.items():
        with open(os.path.join(out_dir, name), "wb") as f:
            f.write(data)
    print(json.dumps({"files": {k: len(v) for k, v in files.items()}, "small": report}, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
