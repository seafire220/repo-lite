#!/usr/bin/env python3
"""The camera's shots as Standard's stage frames them: the recording Lite's framing must match.

    python3 tools/record_standard/record_shots.py STAGE_BINARY [--gl auto|es|desktop]

STAGE_BINARY is Standard's stage, built from a checkout of the main project at the commit in shared/SOURCE. It plays
Lite's hand-rigged test character (fixtures/rig/fixture.inp; it has no face named, so its head is the top of the
figure, and the close shots really are closer: the picture-made test character's face is so large that they would
show all of it) through a script of shots: the head and shoulders, from the waist up, the whole figure, and the head
and shoulders again while the head turns, the camera easing between them; the frames are kept along the way, in
fixtures/shots/ (script.jsonl, frames/NN.png, frames.json, with the "shot" events).
tests/test_shots.cpp plays the same on Lite's stage and compares. Needs Xvfb and Pillow.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import record_backdrop  # noqa: E402  (the same way of recording a script)

OUT = os.path.join(record_backdrop.ROOT, "fixtures", "shots")
# Every command and picture between two frames, so both stages take each on the same frame.
SCRIPT = [
    {"at": 0.11, "state": "idle"},
    {"at": 0.21, "shot": "bust"},
    {"at": 1.41, "shot": "upper"},
    {"at": 2.61, "shot": "full"},
    {"at": 3.81, "shot": "bust"},
    {"at": 4.01, "look": [1, 0.3]},
]
CAPTURES = [0.31, 0.51, 1.21, 1.51, 2.41, 2.71, 2.91, 3.61, 4.21, 5.01]


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("stage")
    parser.add_argument("--gl", default="es")
    args = parser.parse_args(argv[1:])
    os.makedirs(OUT, exist_ok=True)
    events = record_backdrop.record(args.stage, args.gl, OUT, SCRIPT, CAPTURES, "The camera's shots",
                                    lambda ev: {"shot_events": [e["shot"] for e in ev if e.get("event") == "shot"]},
                                    character=os.path.join("fixtures", "rig"))
    print(json.dumps({"frames": len(CAPTURES), "shot_events": [e["shot"] for e in events if e.get("event") == "shot"],
                      "out": OUT}))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
