#!/usr/bin/env python3
"""Pictures behind the character as Standard's stage draws them: the recording Lite's backdrop must match.

    python3 tools/record_standard/record_backdrop.py STAGE_BINARY [--gl auto|es|desktop]

STAGE_BINARY is Standard's stage, built from a checkout of the main project at the commit in shared/SOURCE (cargo
build --release in its stage/). Makes two test pictures (patterns drawn here, nobody's picture): near.png, small
enough to be used as it is, and large.png, which the stage makes smaller first; and a script: the first picture
fading in, following the head as it turns and nods, darkened, then fading to the second (a little darker, moving
half as much), then to no picture. Standard's stage plays it with Lite's test character (fixtures/fixture.inp),
holding still at a fixed frame time, and saves the frames at fixed moments. All in fixtures/backdrop/: the pictures,
script.jsonl, frames/NN.png and frames.json. tests/test_backdrop.cpp plays the same on Lite's stage and compares.
Needs Xvfb and Pillow.
"""
import argparse
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "fixtures", "backdrop")
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "studio"))
import compare_with_standard  # noqa: E402  (framing the character as the other recordings do)
import lite_export  # noqa: E402

SIZE = (240, 232)
BACKGROUND = "202028"
DT = 0.02
# Every command and picture falls between two frames, so both stages take each on the same frame.
SCRIPT = [
    {"at": 0.11, "state": "idle"},
    {"at": 0.21, "background": {"path": "near.png"}},
    {"at": 1.21, "look": [1, 0]},
    {"at": 2.41, "look": [-1, 0.6]},
    {"at": 3.61, "look": [0, 0]},
    {"at": 4.41, "background": {"path": "near.png", "dim": 0.5}},
    {"at": 5.01, "background": {"path": "large.png", "dim": 0.2, "parallax": 0.5}},
    {"at": 6.61, "look": [0.8, -0.5]},
    {"at": 7.81, "background": None},
]
CAPTURES = [0.41, 0.61, 1.01, 2.21, 2.81, 4.21, 4.61, 5.21, 5.41, 7.21, 8.01, 8.61]


def pattern(w, h, phase):
    """Colour bands, a grid and a ring: every part of the picture different, so a shift or a blur shows."""
    picture = Image.new("RGB", (w, h))
    px = picture.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = (int(128 + 120 * math.sin(x / 23.0 + phase)), int(128 + 120 * math.sin(y / 17.0 + 2 * phase)),
                        int((x * 3 + y * 5 + phase * 40) % 256))
    draw = ImageDraw.Draw(picture)
    for k in range(0, w, 40):
        draw.line([(k, 0), (k, h)], fill=(255, 255, 255), width=1)
    for k in range(0, h, 40):
        draw.line([(0, k), (w, k)], fill=(0, 0, 0), width=1)
    draw.ellipse([w * 0.3, h * 0.3, w * 0.7, h * 0.7], outline=(250, 240, 20), width=4)
    return picture


def record(stage, gl, out, script, captures, title, extra=None, character="fixtures"):
    """Play a script on Standard's stage with one of Lite's test characters (CHARACTER: fixtures/ or fixtures/rig/),
    holding still, and keep its frames at the captures in OUT/frames/, with OUT/script.jsonl and OUT/frames.json.
    Returns the stage's events."""
    shutil.rmtree(os.path.join(out, "frames"), ignore_errors=True)
    os.makedirs(os.path.join(out, "frames"))
    with open(os.path.join(out, "script.jsonl"), "w", encoding="utf-8") as f:
        f.write("# %s, played by tools/record_standard/%s; do not edit.\n" % (title, os.path.basename(sys.argv[0])))
        f.write("\n".join(json.dumps(line) for line in script) + "\n")
    with open(os.path.join(ROOT, character, "fixture.lpup"), "rb") as f:
        index = lite_export.read(f.read())[0]
    view = compare_with_standard.view_of(index["bounds"], SIZE)
    with tempfile.TemporaryDirectory() as work:
        xvfb = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "640x640x24"],
                                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        env = dict(os.environ, DISPLAY=":" + xvfb.stdout.readline().strip(), LIBGL_ALWAYS_SOFTWARE="1")
        env.pop("WAYLAND_DISPLAY", None)
        try:
            done = subprocess.run(
                [stage, os.path.join(ROOT, character, "fixture.inp"), "--gl", gl, "--no-stdin", "--still",
                 "--script", os.path.join(out, "script.jsonl"), "--capture-dir", work, "--size", "%dx%d" % SIZE,
                 "--view", ",".join("%.3f" % v for v in view), "--background", BACKGROUND, "--fixed-dt", str(DT),
                 "--capture-at", ",".join("%.2f" % c for c in captures), "--exit-after", "%.2f" % (captures[-1] + 0.1)],
                cwd=out, env=env, capture_output=True, text=True, timeout=600)
        finally:
            xvfb.terminate()
        events = [json.loads(l) for l in done.stdout.splitlines() if l.startswith("{")]
        problems = [e for e in events if e.get("event") in ("error", "fatal")]
        if done.returncode != 0 or problems:
            raise SystemExit("Standard's stage failed: %s %s" % (problems[:3], done.stderr[-400:]))
        for i in range(len(captures)):
            Image.open(os.path.join(work, "frame_%03d.png" % i)).convert("RGB").save(
                os.path.join(out, "frames", "%02d.png" % i), optimize=True)
    info = {"note": "Drawn by Standard's stage with Lite's tools/record_standard/%s; do not edit."
                    % os.path.basename(sys.argv[0]),
            "character": character, "size": list(SIZE), "view": view, "background": BACKGROUND, "fixed_dt": DT,
            "captures": captures,
            "frames": ["frames/%02d.png" % i for i in range(len(captures))]}
    info.update(extra(events) if extra else {})
    with open(os.path.join(out, "frames.json"), "w", encoding="utf-8") as f:
        json.dump(info, f, indent=1)
    return events


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("stage")
    parser.add_argument("--gl", default="es")
    args = parser.parse_args(argv[1:])
    os.makedirs(OUT, exist_ok=True)
    pattern(280, 270, 0.0).save(os.path.join(OUT, "near.png"))
    pattern(900, 600, 1.3).save(os.path.join(OUT, "large.png"))
    events = record(args.stage, args.gl, OUT, SCRIPT, CAPTURES, "Pictures behind the character",
                    lambda ev: {"background_events": [e["shown"] for e in ev if e.get("event") == "background"]})
    shown = [e["shown"] for e in events if e.get("event") == "background"]
    print(json.dumps({"frames": len(CAPTURES), "background_events": shown, "out": OUT}))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
