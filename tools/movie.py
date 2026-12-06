#!/usr/bin/env python3
"""A character living through a conversation on Lite's stage, as a video to watch.

    python3 tools/movie.py LITE_HOST CHARACTER OUT.mp4 [--script SCRIPT.jsonl] [--frame upper|full|screen]
                           [--fps 30] [--seconds S] [--background RRGGBB] [--scale K]

LITE_HOST is Lite's runner (build/host/lite-host). CHARACTER is a character Standard's Character Studio made (.char;
Character Studio Lite keeps one in its work folder, as standard.char) or an Inochi2D puppet: Character Studio Lite's
exporter makes Lite's puppet from it, as for the device. The stage plays the script (fixtures/showcase-script.jsonl
by default: listening, thinking, talking with lip sync, moods, a wave, glances, a shrug, a nod, hands on hips) with
all its own life (breathing, blinking, gaze, idle actions), a frame every 1/fps seconds, drawn as the board draws
them, and ffmpeg makes the video. --frame: head to hips (upper, the default; as tools/clip_sheets.py frames it),
the whole figure (full), or the whole 1024x600 screen as the board shows it (screen).

The video shows the character: write it outside the repository. Needs ffmpeg.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import clip_sheets  # noqa: E402  (reading a character, framing it)

SCRIPT = os.path.join(ROOT, "fixtures", "showcase-script.jsonl")
SIZES = {"upper": (480, 464), "full": (360, 640), "screen": (1024, 600)}


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("lite_host")
    parser.add_argument("character")
    parser.add_argument("out")
    parser.add_argument("--script", default=SCRIPT)
    parser.add_argument("--frame", choices=sorted(SIZES), default="upper")
    parser.add_argument("--fps", type=int, default=30)
    parser.add_argument("--seconds", type=float, help="how long (default: the script's last line and 2.5 s more)")
    parser.add_argument("--background", default="b4b4b4")
    parser.add_argument("--scale", type=float, default=1.0, help="draw at this multiple of the size")
    args = parser.parse_args(argv[1:])
    if not shutil.which("ffmpeg"):
        raise SystemExit("ffmpeg is needed to make the video")

    inp = clip_sheets.compare_tool.puppet_bytes(args.character)
    lpup, _ = clip_sheets.lite_export.export(inp)
    size = tuple(int(round(v * args.scale)) for v in SIZES[args.frame])
    with open(args.script, encoding="utf-8") as f:
        lines = [l for l in f if l.strip() and not l.lstrip().startswith("#")]
    last = max(float(clip_sheets.json.loads(l).get("at", 0.0)) for l in lines)
    seconds = args.seconds or last + 2.5
    frames = int(round(seconds * args.fps))
    options = ["--size", "%dx%d" % size, "--background", args.background, "--fixed-dt", "%.6f" % (1.0 / args.fps),
               "--frames", str(frames), "--every", "1"]
    if args.frame == "upper":
        view = clip_sheets.fit(clip_sheets.views(inp)["peaks"], size)
        options += ["--view", ",".join("%.3f" % v for v in view)]
    with tempfile.TemporaryDirectory() as work:
        lpup_path = os.path.join(work, "puppet.lpup")
        with open(lpup_path, "wb") as f:
            f.write(lpup)
        pictures = os.path.join(work, "frames")
        done = subprocess.run([args.lite_host, "play", lpup_path, clip_sheets.LIBRARY, args.script, pictures] + options,
                              capture_output=True, text=True, timeout=3600)
        if done.returncode != 0:
            raise SystemExit("Lite's stage failed: %s" % done.stderr[-500:])
        made = subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-framerate", str(args.fps), "-i",
                               os.path.join(pictures, "%05d.png"), "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "20",
                               "-vf", "pad=ceil(iw/2)*2:ceil(ih/2)*2", "-movflags", "+faststart", args.out],
                              capture_output=True, text=True)
        if made.returncode != 0:
            raise SystemExit("ffmpeg failed: %s" % made.stderr[-500:])
    errors = [l for l in done.stdout.splitlines() if '"error"' in l or '"fatal"' in l]
    print(clip_sheets.json.dumps({"video": args.out, "seconds": seconds, "frames": frames, "size": list(size),
                                  "stage_errors": errors[:5]}))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
