#!/usr/bin/env python3
"""Every gesture, idle action, mood and state played on Lite's stage for one character, in sheets of frames to look
at; with --standard, played on Standard's stage too and compared with it, picture by picture.

    python3 tools/clip_sheets.py LITE_HOST CHARACTER OUT_DIR [--name NAME] [--background RRGGBB]
                                 [--standard STAGE_BINARY] [--gl auto|es|desktop]

LITE_HOST is Lite's runner (build/host/lite-host). CHARACTER is a character Standard's Character Studio made (.char;
Character Studio Lite keeps the one it made on the way in its work folder, as standard.char) or an Inochi2D puppet
(.inp, .inx): Character Studio Lite's exporter makes Lite's puppet from it, as it does for the device. The scripts
are the main project's (its stage/tools/clip_sheets.py), so the sheets can be laid beside Standard's:

  NAME_peaks.png     each gesture and idle action at its largest moment, then each mood and state, head to hips
  NAME_face.png      the head close up: at rest, through a blink, the mouth opening, each mood, head turns and nods,
                     looking around
  NAME_motion.png    six moments through the wave, hands on hips, shrug, stretch, yawn and nodding off
  NAME_report.json   what Lite's stage said: what the character can make (its "ready"), the stand-ins it played for
                     gestures the character cannot make, anything skipped, any error; with --standard, the same from
                     Standard's stage, whether the two agree, and how far apart each sheet's pictures are (and
                     Standard's sheets, NAME_KIND_standard.png)

Both stages hold still but for what the scripts ask (no idle movement, no breathing) at the same fixed frame time,
and every command and picture falls between two frames, so with --standard the pictures should match. Clips made only
for 3D avatars are left out, as the device never asks a 2D character for them. The pictures show the character:
OUT_DIR belongs outside the repository. Needs numpy and Pillow; --standard needs Xvfb as well.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(HERE, "record_standard"))
sys.path.insert(0, os.path.join(ROOT, "studio"))
import compare_with_standard as compare_tool  # noqa: E402  (reading a character, comparing pictures)
import lite_export  # noqa: E402  (Character Studio Lite's)

LIBRARY = os.path.join(ROOT, "shared", "stage", "motions", "library.json")
DT = 0.02
HALF = DT / 2      # every command and picture between two frames, so both stages take it on the same frame
MOTION = ["wave", "hands_on_hips", "shrug", "stretch", "yawn", "nod_off"]
SHEETS = (("peaks", (300, 290), 7), ("face", (220, 220), 8), ("motion", (300, 290), 6))
CANNOT = re.compile(r"this character cannot make the gesture '(\w+)'")


def at(t):
    return round(t + HALF, 3)


def value_at(track, t):
    if t <= track[0][0]:
        return track[0][1]
    for (t0, v0), (t1, v1) in zip(track, track[1:]):
        if t0 <= t <= t1:
            return v0 + (v1 - v0) * (t - t0) / max(t1 - t0, 1e-6)
    return track[-1][1]


def clip_timing(clip):
    """(length, moment of its largest pose) of a clip's first take; arms count double (as the main project's)."""
    tracks = clip.get("tracks") or clip["takes"][0]["tracks"]
    length = max(p[0] for track in tracks.values() for p in track)
    best, best_t, t = -1.0, length / 2, 0.0
    while t <= length:
        size = sum((2.0 if key.startswith("arm") else 1.0) * abs(value_at(track, t)) for key, track in tracks.items())
        if size > best:
            best, best_t = size, t
        t += 0.02
    return length, best_t


def without_3d_only(library):
    out, dropped = dict(library), []
    for section in ("gestures", "actions"):
        out[section] = {}
        for name, clip in library[section].items():
            if isinstance(clip, dict) and clip.get("clip_only"):
                dropped.append(name)
            else:
                out[section][name] = clip
    return out, dropped


def peaks_script(library):
    lines, caps, names, t = [{"at": at(0.2), "state": "idle"}], [], [], 1.5
    for section in ("gestures", "actions"):
        for name, clip in library[section].items():
            if name.startswith("_"):
                continue
            length, peak = clip_timing(clip)
            lines.append({"at": at(t), "gesture": name})
            caps.append(at(t + peak))
            names.append(name)
            t += length + 0.8
    for mood in library["moods"]:
        lines.append({"at": at(t), "emotion": mood})
        caps.append(at(t + 2.4))
        names.append("mood " + mood)
        t += 3.2
    lines.append({"at": at(t), "emotion": "neutral"})
    t += 1.0
    for state in ("listening", "thinking"):
        lines.append({"at": at(t), "state": state})
        caps.append(at(t + 1.8))
        names.append("state " + state)
        t += 2.2
    lines += [{"at": at(t), "state": "speaking"}, {"at": at(t + 0.06), "mouth": 0.8}]
    caps.append(at(t + 0.6))
    names.append("speaking")
    lines.append({"at": at(t + 1.0), "state": "idle"})
    return lines, caps, names


def face_script(library):
    lines, caps, names, t = [{"at": at(0.2), "state": "idle"}], [at(1.0)], ["rest"], 1.5
    lines.append({"at": at(t), "blink": True})
    for dt in (0.04, 0.08, 0.12, 0.16):
        caps.append(at(t + dt))
        names.append("blink +%.2f" % dt)
    t += 1.0
    lines.append({"at": at(t), "state": "speaking"})
    for m in (0.3, 0.6, 1.0):
        lines.append({"at": at(t), "mouth": m})
        caps.append(at(t + 0.4))
        names.append("mouth %.1f" % m)
        t += 0.6
    lines += [{"at": at(t), "mouth": 0.0}, {"at": at(t + 0.1), "state": "idle"}]
    t += 0.8
    for mood in library["moods"]:
        lines.append({"at": at(t), "emotion": mood})
        caps.append(at(t + 2.4))
        names.append(mood)
        t += 3.2
    lines.append({"at": at(t), "emotion": "neutral"})
    t += 1.2
    for name, params in (("turn +30", {"ParamAngleX": 30}), ("turn -30", {"ParamAngleX": -30}),
                         ("nod up", {"ParamAngleY": 30}), ("nod down", {"ParamAngleY": -30}),
                         ("tilt", {"ParamAngleZ": 20}), ("diagonal", {"ParamAngleX": 25, "ParamAngleY": 20})):
        lines += [{"at": at(t), "clear": True, "ease": 0}, {"at": at(t + 0.02), "set": params, "ease": 0.25}]
        caps.append(at(t + 1.0))
        names.append(name)
        t += 1.2
    lines.append({"at": at(t), "clear": True, "ease": 0})
    t += 0.5
    for name, xy in (("look left", [-1, 0]), ("look right", [1, 0]), ("look up", [0, 1])):
        lines.append({"at": at(t), "look": xy})
        caps.append(at(t + 1.0))
        names.append(name)
        t += 1.2
    return lines, caps, names


def motion_script(library):
    lines, caps, names, t = [{"at": at(0.2), "state": "idle"}], [], [], 1.5
    for name in MOTION:
        section = "gestures" if name in library["gestures"] else "actions"
        length, _ = clip_timing(library[section][name])
        lines.append({"at": at(t), "gesture": name})
        for k in range(6):
            moment = length * (k + 0.5) / 6
            caps.append(at(t + moment))
            names.append("%s %.1fs" % (name, moment))
        t += length + 0.8
    return lines, caps, names


def part_boxes(node, origin=(0.0, 0.0)):
    """(name, box) of every mesh part, in the puppet's units (its joints' moves added up, as the main project's
    pose_sheet.py finds them)."""
    trans = node.get("transform", {}).get("trans", [0.0, 0.0])
    here = (origin[0] + trans[0], origin[1] + trans[1])
    verts = node.get("mesh", {}).get("verts") if node.get("type") == "Part" else None
    if verts:
        xs, ys = verts[0::2], verts[1::2]
        yield node.get("name", ""), (min(xs) + here[0], min(ys) + here[1], max(xs) + here[0], max(ys) + here[1])
    for child in node.get("children") or []:
        yield from part_boxes(child, here)


def views(inp):
    """The head close up and head to hips, framed as the main project's clip sheets frame them."""
    if inp[:8] != b"TRNSRTS\0":
        raise SystemExit("not an Inochi2D puppet")
    length = int.from_bytes(inp[8:12], "big")
    boxes = list(part_boxes(json.loads(inp[12:12 + length])["nodes"]))
    x0, y0 = min(b[1][0] for b in boxes), min(b[1][1] for b in boxes)
    x1, y1 = max(b[1][2] for b in boxes), max(b[1][3] for b in boxes)
    face = next((b[1] for b in boxes if b[0].endswith("face_base")), None)
    if face is None:                    # a hand-made puppet: the head as the top fifth of the figure
        size = (y1 - y0) * 0.2
        cx, cy = (x0 + x1) / 2.0, y0 + size * 0.5
    else:
        size = (face[2] - face[0]) * 2.6
        cx, cy = (face[0] + face[2]) / 2.0, (face[1] + face[3]) / 2.0 - 0.1 * size
    head = (cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2)
    h = y1 - y0
    upper = (cx - 1.2 * size, head[1], cx + 1.2 * size, min(head[1] + 2.6 * size, y1 + 0.02 * h))
    close = (head[0] - 0.1 * size, head[1] - 0.05 * size, head[2] + 0.1 * size, head[3] + 0.15 * size)
    return {"peaks": upper, "face": close, "motion": upper}


def fit(box, size):
    x0, y0, x1, y1 = box
    w, h = x1 - x0, y1 - y0
    want = size[0] / size[1]
    if w / h < want:
        grow = (h * want - w) / 2
        return (x0 - grow, y0, x1 + grow, y1)
    grow = (w / want - h) / 2
    return (x0, y0 - grow, x1, y1 + grow)


def run(command, captures, frames_dir, env=None):
    """Run a stage; returns (pictures, events)."""
    done = subprocess.run(command, env=env, capture_output=True, text=True, timeout=1800)
    if done.returncode != 0:
        raise RuntimeError("%s failed: %s" % (os.path.basename(command[0]), done.stderr[-500:]))
    events = []
    for line in done.stdout.splitlines():
        try:
            events.append(json.loads(line))
        except ValueError:
            pass
    frames = [Image.open(os.path.join(frames_dir, "frame_%03d.png" % i)).convert("RGB") for i in range(len(captures))]
    return frames, events


def sheet(frames, names, cols):
    try:
        font = ImageFont.truetype("DejaVuSans-Bold.ttf", 15)
    except OSError:
        font = ImageFont.load_default()
    w, h = frames[0].size
    out = Image.new("RGB", (w * cols, h * ((len(frames) + cols - 1) // cols)), (30, 30, 30))
    for i, (frame, name) in enumerate(zip(frames, names)):
        frame = frame.copy()
        draw = ImageDraw.Draw(frame)
        draw.rectangle((0, 0, 8 * len(name) + 10, 20), fill=(0, 0, 0))
        draw.text((4, 2), name, fill=(255, 255, 0), font=font)
        out.paste(frame, (w * (i % cols), h * (i // cols)))
    return out


def said(events):
    """What a stage said while playing the peaks: what it can make, the stand-ins, what it skipped, its errors."""
    ready = next((e for e in events if e.get("event") == "ready"), {})
    can = set(ready.get("gestures") or []) | set(ready.get("actions") or [])
    errors = [e for e in events if e.get("event") in ("error", "fatal")]
    # A clip the stage said at the start this character cannot make is never asked of it by the device.
    cannot = [e for e in errors if CANNOT.fullmatch(str(e.get("message", "")))
              and CANNOT.fullmatch(e["message"]).group(1) not in can]
    return {
        "gestures": sorted(ready.get("gestures") or []),
        "actions": sorted(ready.get("actions") or []),
        "emotions": sorted(ready.get("emotions") or []),
        "strokes": ready.get("strokes") or {},
        "controls": sorted((c["control"], c["param"], c["axis"]) for c in ready.get("controls") or []),
        "stand_ins": {e["name"]: e["played"] for e in events if e.get("event") == "gesture" and e.get("played")},
        "skipped": [e for e in events if e.get("event") == "gesture_skipped"],
        "not_for_this_character": sorted(CANNOT.fullmatch(e["message"]).group(1) for e in cannot),
        "errors": [e for e in errors if e not in cannot],
    }


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("lite_host")
    parser.add_argument("character")
    parser.add_argument("out")
    parser.add_argument("--name")
    parser.add_argument("--background", default="b4b4b4", help="a mid grey shows dark and light characters")
    parser.add_argument("--standard", help="Standard's stage, to play the same and compare")
    parser.add_argument("--gl", default="es")
    args = parser.parse_args(argv[1:])
    name = args.name or os.path.splitext(os.path.basename(args.character))[0]
    os.makedirs(args.out, exist_ok=True)
    with open(LIBRARY, encoding="utf-8") as f:
        library, for_3d_only = without_3d_only(json.load(f))
    inp = compare_tool.puppet_bytes(args.character)
    lpup, export_report = lite_export.export(inp)
    framing = views(inp)
    report = {"name": name, "for_3d_only": for_3d_only, "left_out": export_report.get("left_out", []),
              "sheets": {}}

    xvfb, env = None, None
    with tempfile.TemporaryDirectory() as work:
        inp_path, lpup_path = os.path.join(work, "puppet.inp"), os.path.join(work, "puppet.lpup")
        with open(inp_path, "wb") as f:
            f.write(inp)
        with open(lpup_path, "wb") as f:
            f.write(lpup)
        if args.standard:
            xvfb = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "1200x1200x24"],
                                    stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            env = dict(os.environ, DISPLAY=":" + xvfb.stdout.readline().strip(), LIBGL_ALWAYS_SOFTWARE="1")
            env.pop("WAYLAND_DISPLAY", None)
        try:
            for kind, tile, cols in SHEETS:
                lines, caps, names = {"peaks": peaks_script, "face": face_script, "motion": motion_script}[kind](library)
                script = os.path.join(work, kind + ".jsonl")
                with open(script, "w", encoding="utf-8") as f:
                    f.write("\n".join(json.dumps(line) for line in lines) + "\n")
                view = ",".join("%.3f" % v for v in fit(framing[kind], tile))
                timing = ["--size", "%dx%d" % tile, "--view", view, "--background", args.background, "--still",
                          "--fixed-dt", str(DT), "--capture-at", ",".join("%.3f" % c for c in caps),
                          "--exit-after", "%.3f" % (caps[-1] + DT)]
                lite_dir = os.path.join(work, kind, "lite")
                os.makedirs(lite_dir)
                mine, lite_events = run([args.lite_host, "play", lpup_path, LIBRARY, script, lite_dir] + timing, caps,
                                        lite_dir)
                sheet(mine, names, cols).save(os.path.join(args.out, "%s_%s.png" % (name, kind)))
                entry = {"pictures": len(caps)}
                if kind == "peaks":
                    report["lite"] = said(lite_events)
                if args.standard:
                    std_dir = os.path.join(work, kind, "standard")
                    theirs, std_events = run([args.standard, inp_path, "--gl", args.gl, "--no-stdin", "--script",
                                              script, "--capture-dir", std_dir] + timing, caps, std_dir, env)
                    sheet(theirs, names, cols).save(os.path.join(args.out, "%s_%s_standard.png" % (name, kind)))
                    rows = [dict(compare_tool.compare(a, b), picture=n) for a, b, n in zip(mine, theirs, names)]
                    worst = max(rows, key=lambda r: r["mean"])
                    entry.update({"mean": round(sum(r["mean"] for r in rows) / len(rows), 3),
                                  "worst_mean": worst["mean"], "worst_picture": worst["picture"],
                                  "worst_far": max(r["far"] for r in rows), "pictures_compared": rows})
                    if kind == "peaks":
                        report["standard"] = said(std_events)
                report["sheets"][kind] = entry
        finally:
            if xvfb:
                xvfb.terminate()

    if args.standard:
        lite, std = report["lite"], report["standard"]
        report["agree"] = {key: lite[key] == std[key] for key in
                           ("gestures", "actions", "emotions", "controls", "stand_ins", "not_for_this_character")}
        # Standard writes its 32-bit times out in full (0.15000000596...): the same times, to a float's precision.
        report["agree"]["strokes"] = lite["strokes"].keys() == std["strokes"].keys() and all(
            abs(lite["strokes"][k] - std["strokes"][k]) < 1e-4 for k in lite["strokes"])
    with open(os.path.join(args.out, name + "_report.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
    summary = {"name": name, "stand_ins": report["lite"]["stand_ins"], "errors": report["lite"]["errors"],
               "skipped": len(report["lite"]["skipped"])}
    if args.standard:
        summary["agree"] = report["agree"]
        summary["mean"] = {k: v.get("mean") for k, v in report["sheets"].items()}
        summary["worst_far"] = {k: v.get("worst_far") for k, v in report["sheets"].items()}
    print(json.dumps(summary))
    return 1 if report["lite"]["errors"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
