"""The free voice for the board: the permissive candidates side by side (L-014), on a computer.

    python3 tools/free_voice_check.py OUT_DIR [--model MODEL.mmrt]

Each candidate reads a morning greeting and the four test sentences of fixtures/speech/speech.json (which Standard's
Kokoro voice read): CMU Flite 2.2's voices (kal, slt, rms, awb; BSD-style) and SVOX Pico (British and American
English; Apache-2.0). For each: the processor time it took here per second of speech (the board's 400 MHz core is
taken as about 25 times slower), and how many words the board's own listening model (lite-host listen, the model
from tools/fetch_speech_model.sh) gets wrong on the test sentences, next to Kokoro's own recordings. A machine's ear
measures clarity, not how pleasant a voice is: the owner listens to the samples left in OUT_DIR.

Needs, on the computer only: flite and pico2wave (Debian or Ubuntu: apt install flite libttspico-utils), ffmpeg, and
a built lite-host. Nothing of them goes into the firmware unless the owner chooses one (L-014).
"""
import json
import os
import re
import resource
import subprocess
import sys
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
MORNING = ("Good morning! It's seven o'clock, and it looks like a sunny day in Perth, about twenty-four degrees. "
           "Shall I set a timer for your tea?")
VOICES = {
    "flite-kal16": lambda text, out: ["flite", "-voice", "kal16", "-t", text, "-o", out],
    "flite-slt": lambda text, out: ["flite", "-voice", "slt", "-t", text, "-o", out],
    "flite-rms": lambda text, out: ["flite", "-voice", "rms", "-t", text, "-o", out],
    "flite-awb": lambda text, out: ["flite", "-voice", "awb", "-t", text, "-o", out],
    "pico-en-GB": lambda text, out: ["pico2wave", "-l", "en-GB", "-w", out, text],
    "pico-en-US": lambda text, out: ["pico2wave", "-l", "en-US", "-w", out, text],
}


def words(text):
    return re.sub(r"[^a-z' ]", " ", text.lower().replace("tomorrow", "to morrow")).split()


def errors(said, heard):
    """Words wrong (substituted, left out or added), and the words said."""
    r, h = words(said), words(heard)
    d = [[i + j if i * j == 0 else 0 for j in range(len(h) + 1)] for i in range(len(r) + 1)]
    for i in range(1, len(r) + 1):
        for j in range(1, len(h) + 1):
            d[i][j] = min(d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (r[i - 1] != h[j - 1]))
    return d[len(r)][len(h)], len(r)


def make(command, out):
    """Run a voice; the processor time it took."""
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    subprocess.run(command, check=True, capture_output=True)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    return (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)


def seconds(path):
    with wave.open(path) as w:
        return w.getnframes() / w.getframerate()


def to_16k(path):
    out = path.replace(".wav", "-16k.wav")
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", path, "-ar", "16000", "-ac", "1",
                    "-sample_fmt", "s16", out], check=True)
    return out


def heard(model, files):
    lines = subprocess.run([os.path.join(ROOT, "build", "host", "lite-host"), "listen", model] + files,
                           capture_output=True, text=True, check=True).stdout.splitlines()
    return [line.strip() for line in lines if line.startswith("  ")]


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    out = argv[0]
    model = argv[argv.index("--model") + 1] if "--model" in argv else os.path.join(ROOT, "build", "speech",
                                                                                   "citrinet256_noisy_int8.mmrt")
    os.makedirs(out, exist_ok=True)
    tests = json.load(open(os.path.join(ROOT, "fixtures", "speech", "speech.json"), encoding="utf-8"))["recordings"]
    rows = []
    kokoro = heard(model, [os.path.join(ROOT, "fixtures", "speech", t["file"]) for t in tests])
    wrong = total = 0
    for t, h in zip(tests, kokoro):
        e, n = errors(t["said"], h)
        wrong, total = wrong + e, total + n
    rows.append(("kokoro (Standard's)", None, wrong, total))
    for name, command in VOICES.items():
        morning = os.path.join(out, name + "-morning.wav")
        cpu = min(make(command(MORNING, morning), morning) for _ in range(3))
        files = []
        for i, t in enumerate(tests):
            path = os.path.join(out, "%s-test-%02d.wav" % (name, i))
            make(command(t["said"], path), path)
            files.append(to_16k(path))
        wrong = total = 0
        for t, h in zip(tests, heard(model, files)):
            e, n = errors(t["said"], h)
            wrong, total = wrong + e, total + n
        rows.append((name, cpu / seconds(morning), wrong, total))
    print("%-22s %22s %26s" % ("voice", "processor per second", "words the board got wrong"))
    for name, per_second, wrong, total in rows:
        cpu = "-" if per_second is None else "%.1f ms here, ~%d ms on the chip" % (per_second * 1000, per_second * 25000)
        print("%-22s %32s %10s" % (name, cpu, "%d of %d" % (wrong, total)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
