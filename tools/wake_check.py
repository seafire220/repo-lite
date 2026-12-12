"""How well Lite's wake word works, measured as Standard measures its own (its core/tools/wake_check.py).

    python3 tools/wake_check.py MAIN --voice VOICE_DIR [--name Mika] [--voices 40] [--sweep] [--keep DIR]

MAIN is a checkout of the main project (seafire220/repo). Standard's tool makes the phrases: its device's voice
(Piper LibriTTS-R, 904 speakers, through sherpa-onnx and espeak-ng, on this computer only) says the wake phrases
("hey Mika", "hi Mika", "hello Mika", and "hey Mika" followed by a question) in many voices over a little room
noise, and everyday sentences that must not wake it, among them near misses ("hey Mike", "hi Mia") and the name
without a greeting: the same voices, noise and sentences as Standard's own measurement. Lite's wake word then
listens to them as the device does (`lite-host wake`: the sound cut into utterances, each heard once by the board's
speech model and scored against the words). For each sensitivity it prints how many phrases were heard, how often
everyday speech woke it (per hour of speech), and how much of one processor core listening took on this computer.
With --sweep, the same for every threshold, to choose them (core/src/lite/core/wakeword.cpp); and how much was said
after the words in the phrases with and without a question, to choose kMoreAfter.

Synthetic speech is cleaner than a room: treat the numbers as a first check, and try it on the board too.
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LEVELS = ("low", "normal", "high")


def make_clips(main, voice, name, voices, everyday_voices, seed):
    """Standard's phrases and everyday sentences, made exactly as its wake_check.py makes them."""
    sys.path.insert(0, os.path.join(main, "core"))
    sys.path.insert(0, os.path.join(main, "core", "tools"))
    import wake_check as standard  # noqa: E402  (the main project's)
    from companion.providers import LocalTTS  # noqa: E402

    rng = np.random.default_rng(seed)
    tts = LocalTTS(voice, threads=2)
    speakers = sorted(random.Random(seed).sample(range(tts.speakers), max(voices, everyday_voices)))

    def say(text, sid):
        tts.sid = sid
        return standard.resample(tts._speak(text), tts.rate)

    wanted = ["Hey %s." % name, "Hi %s!" % name, "Hello %s." % name, "Hey %s, what time is it?" % name]
    positives = [(text, standard.clip(say(text, sid), rng)) for sid in speakers[:voices] for text in wanted]
    everyday = [(text, standard.clip(say(text, sid), rng, before=0.2, after=0.3))
                for sid in speakers[:everyday_voices] for text in standard.EVERYDAY]
    return positives, everyday


def listen(host, model, words, files):
    """What Lite's wake word makes of each file: its utterances' scores, and the thresholds."""
    found = {}
    thresholds = None
    for start in range(0, len(files), 200):
        out = subprocess.run([host, "wake", model, "|".join(words)] + files[start:start + 200],
                             check=True, capture_output=True, text=True).stdout
        for line in out.splitlines():
            row = json.loads(line)
            if "thresholds" in row:
                thresholds = row["thresholds"]
            else:
                found[row["file"]] = row
    return found, thresholds


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("main", help="a checkout of the main project")
    parser.add_argument("--voice", required=True, help="the voice's folder (Piper LibriTTS-R)")
    parser.add_argument("--model", default=os.path.join(ROOT, "build", "speech", "citrinet256_noisy_int8.mmrt"))
    parser.add_argument("--host", default=os.path.join(ROOT, "build", "host", "lite-host"))
    parser.add_argument("--name", default="Mika")
    parser.add_argument("--voices", type=int, default=40, help="how many of the voice's speakers to use")
    parser.add_argument("--everyday-voices", type=int, default=12)
    parser.add_argument("--seed", type=int, default=7)
    parser.add_argument("--sweep", action="store_true", help="every threshold, and what follows the words")
    parser.add_argument("--keep", help="a folder to keep the recordings in (made once, used again)")
    args = parser.parse_args(argv)

    folder = args.keep or tempfile.mkdtemp()
    os.makedirs(folder, exist_ok=True)
    index = os.path.join(folder, "index-%s-%d-%d-%d.json" % (args.name, args.voices, args.everyday_voices, args.seed))
    if os.path.exists(index):
        with open(index) as f:
            made = json.load(f)
    else:
        started = time.time()
        positives, everyday = make_clips(os.path.abspath(args.main), args.voice, args.name, args.voices,
                                         args.everyday_voices, args.seed)
        made = {"positives": [], "everyday": []}
        for kind, clips in (("positives", positives), ("everyday", everyday)):
            for i, (text, pcm) in enumerate(clips):
                path = os.path.join(folder, "%s-%s-%04d.raw" % (args.name, kind, i))
                with open(path, "wb") as f:
                    f.write(pcm)
                made[kind].append({"text": text, "file": path})
        with open(index, "w") as f:
            json.dump(made, f)
        print("Made %d wake phrases and %d everyday sentences in %.0f s" % (
            len(made["positives"]), len(made["everyday"]), time.time() - started))

    sys.path.insert(0, os.path.join(os.path.abspath(args.main), "core"))
    from companion import wakeword  # noqa: E402  (the main project's: the same words)
    words = wakeword.phrases(args.name)
    files = [c["file"] for c in made["positives"] + made["everyday"]]
    found, thresholds = listen(args.host, args.model, words, files)

    def best(clip):
        return max([u["score"] for u in found[clip["file"]]["utterances"]] or [-1e30])

    audio = sum(found[f]["seconds"] for f in files)
    took = sum(u["ms"] for f in files for u in found[f]["utterances"]) / 1000.0
    speech_hours = sum(found[c["file"]]["seconds"] for c in made["everyday"]) / 3600.0
    print("%d wake phrases, %.0f minutes of everyday speech; words: %s" % (
        len(made["positives"]), speech_hours * 60, ", ".join(w.title() for w in words)))
    print()

    def row(level, threshold):
        heard = sum(best(c) >= threshold for c in made["positives"])
        woke = [c for c in made["everyday"] if best(c) >= threshold]
        near = sum(any(w in c["text"] for w in ("Mike", "Mia", "Micah", "Mika", "Mikey", "mica")) for c in woke)
        return "| %s | %d of %d (%.0f%%) | %d times: %.1f an hour of speech | %d |" % (
            level, heard, len(made["positives"]), 100.0 * heard / len(made["positives"]), len(woke),
            len(woke) / speech_hours, near), woke

    print("| Sensitivity | Wake phrases heard | Woken by everyday speech | Of that, near misses |")
    print("|---|---|---|---|")
    for level in LEVELS:
        line, woke = row("%s (%g)" % (level, thresholds[level]), thresholds[level])
        print(line)
        for c in woke:
            print("  %s: woken by %r" % (level, c["text"]), file=sys.stderr)
    print()
    print("Listening took %.1f%% of one core of this computer (%.0f s for %.0f s of sound)." % (
        100.0 * took / audio, took, audio))

    if args.sweep:
        print()
        print("| Threshold | Wake phrases heard | Woken by everyday speech | Of that, near misses |")
        print("|---|---|---|---|")
        for t in range(-1, -25, -1):
            print(row("%d" % t, t)[0])
        # Each phrase on its own, at the usual setting.
        print()
        for text in sorted({c["text"] for c in made["positives"]}):
            clips = [c for c in made["positives"] if c["text"] == text]
            print("%-30s heard %d of %d at %g" % (text, sum(best(c) >= thresholds["normal"] for c in clips), len(clips),
                                                 thresholds["normal"]))
        # How much was said after the words, in the utterance that held them.
        print()
        for text in sorted({c["text"] for c in made["positives"]}):
            after = []
            for c in made["positives"]:
                if c["text"] != text:
                    continue
                us = found[c["file"]]["utterances"]
                if us:
                    u = max(us, key=lambda u: u["score"])
                    after.append(u["length"] - u["to"])
            after.sort()
            print("%-30s after the words: %s" % (text, " ".join("%.2f" % a for a in after[::max(1, len(after) // 10)])))
        # What the model heard, for a few of each.
        print()
        for c in made["positives"][:12]:
            us = found[c["file"]]["utterances"]
            print("%-30s %s" % (c["text"], "; ".join("%r %.1f" % (u["heard"], u["score"]) for u in us)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
