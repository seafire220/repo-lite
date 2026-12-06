#!/usr/bin/env python3
"""Does Lite show a character as Standard does? Both stages play the same script and save the same moments.

    python3 tools/record_standard/compare_with_standard.py STAGE_BINARY LITE_HOST CHARACTER OUT_DIR
            [--size WxH] [--hold SECONDS] [--max-poses N] [--exact] [--gl auto|es|desktop]
            [--lively SCRIPT.jsonl [--every SECONDS]] [--background RRGGBB]

STAGE_BINARY is Standard's stage, built from a checkout of the main project (cargo build --release in its stage/);
LITE_HOST is Lite's runner (build/host/lite-host). CHARACTER is an Inochi2D puppet (.inp, .inx) or a character file
Standard's Character Studio made (.char). Character Studio Lite's exporter makes Lite's puppet from it; then each
stage plays the same script, Standard's with the puppet and Lite's with its own copy, both still (no idle movement
of their own), at the same fixed frame time: the character at rest, then every setting at each end in turn (both
ends of both axes for two-axis settings) and a few random mixes of all of them, each held long enough for the
hair to settle, and each saved at the end of its hold. The pictures are compared pixel by pixel.

With --lively, the stages play the given script of the core's commands instead (a conversation: listening,
speaking, moods, gestures; fixtures/director-script.jsonl is one), with all their own movement (idle life,
blinking, breathing, gestures, the same random choices from the same seed), saving a picture every --every
seconds (0.5) until two seconds after its last line: the whole animation system, side by side.

A puppet with a composite is compared on black (unless --background says otherwise): Standard's renderer leaves
its clear colour at transparent black after drawing a composite, so its later frames show black wherever nothing
is drawn, whatever background it was given.

Writes OUT_DIR/report.json (per pose: the mean difference, the share of pixels far apart, the largest difference)
and OUT_DIR/pairs/NN.png (Lite's picture beside Standard's). The pictures can show the owner's test characters:
OUT_DIR belongs outside the repository, and nothing it holds is committed. Needs Xvfb, numpy and Pillow.
"""
import argparse
import io
import json
import os
import random
import shutil
import subprocess
import sys
import zipfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, os.path.join(ROOT, "studio"))
import lite_export  # noqa: E402  (Character Studio Lite's)

LIBRARY = os.path.join(ROOT, "shared", "stage", "motions", "library.json")
BACKGROUND = "202028"
DT = 0.02
FAR = 32            # a pixel is "far apart" when a colour differs by more than this (of 255)
MIXES = 6


def puppet_bytes(path):
    with open(path, "rb") as f:
        data = f.read()
    if path.lower().endswith(".char"):
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            name = next((n for n in ("visual/puppet.inp", "visual/puppet.inx") if n in archive.namelist()), None)
            if not name:
                raise SystemExit("this character has no Inochi2D puppet")
            data = archive.read(name)
    return data


def view_of(bounds, size, margin=0.04):
    """The puppet's rest bounds, grown a little and to the picture's shape (as record_frames.py frames it)."""
    x0, y0, x1, y1 = bounds
    w, h = x1 - x0, y1 - y0
    x0, y0, x1, y1 = x0 - margin * w, y0 - margin * h, x1 + margin * w, y1 + margin * h
    want = size[0] / size[1]
    w, h = x1 - x0, y1 - y0
    if w / h < want:
        grow = (h * want - w) / 2
        return [x0 - grow, y0, x1 + grow, y1]
    grow = (w / want - h) / 2
    return [x0, y0 - grow, x1, y1 + grow]


def poses_of(index, max_poses, seed=5):
    """(name, settings) to show: rest, each setting's ends, a few random mixes. The hair's settings are left to the
    hair's physics, as both stages always run it."""
    by_physics = {index["params"][p["param"]]["name"] for p in index["pendulums"]}
    params = [p for p in index["params"] if p["name"] not in by_physics]
    out = [("rest", {})]
    for p in params:
        if p.get("y"):
            y = p["y"]
            for label, value in (("x min", [p["min"], y["default"]]), ("x max", [p["max"], y["default"]]),
                                 ("y min", [p["default"], y["min"]]), ("y max", [p["default"], y["max"]])):
                out.append(("%s %s" % (p["name"], label), {p["name"]: value}))
        else:
            for label, value in (("min", p["min"]), ("max", p["max"])):
                if abs(value - p["default"]) > 1e-6:
                    out.append(("%s %s" % (p["name"], label), {p["name"]: value}))
    rng = random.Random(seed)
    if len(out) > max_poses - MIXES:
        out = out[:1] + sorted(rng.sample(out[1:], max_poses - MIXES - 1), key=out.index)
    for k in range(MIXES):
        mix = {}
        for p in params:
            x = rng.uniform(p["min"], p["max"])
            mix[p["name"]] = [round(x, 4), round(rng.uniform(p["y"]["min"], p["y"]["max"]), 4)] if p.get("y") \
                else round(x, 4)
        out.append(("mix %d" % (k + 1), mix))
    return out


def script_of(poses, hold):
    """The script both stages play, and the times to save pictures at. Times fall between frames (DT apart), so
    both stages handle each line, and save each picture, on the same frame."""
    lines, captures = [{"at": 0.11, "state": "idle"}], []
    for k, (_, values) in enumerate(poses):
        start = 1.0 + k * hold + DT / 2
        lines.append({"at": round(start, 3), "clear": True, "ease": 0})
        if values:
            lines.append({"at": round(start, 3), "set": values, "ease": 0})
        captures.append(round(start + hold - DT, 3))
    return lines, captures


def compare(mine, theirs):
    a = np.asarray(mine, np.int16)[..., :3]
    b = np.asarray(theirs, np.int16)[..., :3]
    d = np.abs(a - b)
    worst = d.max(-1)
    return {"mean": round(float(d.mean()), 3), "far": round(100.0 * float((worst > FAR).mean()), 3),
            "max": int(worst.max())}


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("stage")
    parser.add_argument("lite_host")
    parser.add_argument("character")
    parser.add_argument("out")
    parser.add_argument("--size", default="360x480")
    parser.add_argument("--hold", type=float, default=4.0, help="seconds each pose is held before it is saved")
    parser.add_argument("--max-poses", type=int, default=60)
    parser.add_argument("--exact", action="store_true", help="Lite's pictures in 32 bits per pixel")
    parser.add_argument("--gl", default="auto")
    parser.add_argument("--lively", help="a script of the core's commands to play with all movement")
    parser.add_argument("--every", type=float, default=0.5, help="--lively: seconds between pictures")
    parser.add_argument("--background", help="the colour behind the character (default 202028; black with a composite)")
    args = parser.parse_args(argv[1:])
    size = tuple(int(v) for v in args.size.split("x"))
    out = os.path.abspath(args.out)
    for sub in ("standard", "lite", "pairs"):
        shutil.rmtree(os.path.join(out, sub), ignore_errors=True)
        os.makedirs(os.path.join(out, sub))

    data = puppet_bytes(args.character)
    lpup, export_report = lite_export.export(data, exact=args.exact)
    puppet_path, lpup_path = os.path.join(out, "puppet.inp"), os.path.join(out, "puppet.lpup")
    with open(puppet_path, "wb") as f:
        f.write(data)
    with open(lpup_path, "wb") as f:
        f.write(lpup)
    index = lite_export.read(lpup)[0]
    if args.lively:
        with open(args.lively, encoding="utf-8") as f:
            lines = [json.loads(l) for l in f if l.strip() and not l.lstrip().startswith("#")]
        end = max(float(l.get("at", 0.0)) for l in lines) + 2.0
        captures = [round(args.every * k + DT / 2, 3) for k in range(1, int(end / args.every) + 1)]
        poses = [("t=%.2f" % c, None) for c in captures]
    else:
        poses = poses_of(index, args.max_poses)
        lines, captures = script_of(poses, args.hold)
    script = os.path.join(out, "script.jsonl")
    with open(script, "w", encoding="utf-8") as f:
        f.write("\n".join(json.dumps(line) for line in lines) + "\n")
    view = ",".join("%.3f" % v for v in view_of(index["bounds"], size))
    background = args.background or ("000000" if index.get("composites") else BACKGROUND)
    timing = ["--size", "%dx%d" % size, "--background", background, "--view", view,
              "--fixed-dt", str(DT), "--capture-at", ",".join("%.3f" % c for c in captures),
              "--exit-after", "%.3f" % (captures[-1] + DT)] + ([] if args.lively else ["--still"])

    xvfb = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "%dx%dx24" % (size[0] + 64, size[1] + 64)],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    env = dict(os.environ, DISPLAY=":" + xvfb.stdout.readline().strip(), LIBGL_ALWAYS_SOFTWARE="1")
    env.pop("WAYLAND_DISPLAY", None)
    try:
        standard = subprocess.run([args.stage, puppet_path, "--gl", args.gl, "--no-stdin", "--script", script,
                                   "--capture-dir", os.path.join(out, "standard")] + timing,
                                  env=env, capture_output=True, text=True, timeout=3600)
    finally:
        xvfb.terminate()
    # A script's setting the puppet does not have is reported and passed over, by both stages alike.
    problems = [l for l in standard.stdout.splitlines()
                if ('"error"' in l or '"fatal"' in l) and "has no parameter" not in l]
    if standard.returncode != 0 or problems:
        raise SystemExit("Standard's stage failed: %s %s" % (problems[:3], standard.stderr[-400:]))
    lite = subprocess.run([args.lite_host, "play", lpup_path, LIBRARY, script, os.path.join(out, "lite")] + timing,
                          capture_output=True, text=True, timeout=3600)
    if lite.returncode != 0:
        raise SystemExit("Lite's stage failed: %s" % lite.stderr[-400:])

    rows = []
    for k, (name, values) in enumerate(poses):
        theirs = Image.open(os.path.join(out, "standard", "frame_%03d.png" % k)).convert("RGB")
        mine = Image.open(os.path.join(out, "lite", "frame_%03d.png" % k)).convert("RGB")
        row = dict(compare(mine, theirs), pose=name)
        rows.append(row)
        both = Image.new("RGB", (2 * size[0], size[1]))
        both.paste(mine, (0, 0))
        both.paste(theirs, (size[0], 0))
        both.save(os.path.join(out, "pairs", "%02d.png" % k))
    worst = max(rows, key=lambda r: r["far"])
    report = {"character": os.path.basename(args.character), "size": list(size), "hold": args.hold,
              "export": export_report, "poses": rows,
              "summary": {"poses": len(rows), "mean": round(sum(r["mean"] for r in rows) / len(rows), 3),
                          "worst_far": worst["far"], "worst_pose": worst["pose"],
                          "worst_mean": max(r["mean"] for r in rows)}}
    with open(os.path.join(out, "report.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
    print(json.dumps(report["summary"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
