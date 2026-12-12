"""Record how Standard checks gestures changed or added on the device, for Lite's (core/src/lite/core/motions.*).

    python3 tools/record_standard/record_motions.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. From its
core/companion/motions.py: entries from the settings page's editor and the phone, each kept as Standard keeps it or
refused in its words (names, kinds, what a clip needs, its tracks and keys, other takes, its flags, what plays
instead, what it holds, when it lands, what it means); the words the language model is told for the added gestures;
and its limits. The result goes to fixtures/motions.json. With --check, nothing is written: it fails if the
recording is not what MAIN gives now.
"""
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "motions.json")

T = {"head_roll": [[0, 0], [0.3, 0.4], [0.6, 0]]}
CASES = [
    ("wiggle", {"tracks": T}),
    ("wiggle", {"kind": "idle", "needs": ["head_roll", "arm_left|arm_right"], "tracks": T}),
    ("wiggle", {"kind": "reaction", "tracks": T}),
    ("wiggle", {"kind": "dance", "tracks": T}),
    ("wiggle", {"kind": None, "tracks": T}),
    ("Wiggle", {"tracks": T}),
    ("wig gle", {"tracks": T}),
    ("", {"tracks": T}),
    ("a" * 40, {"tracks": T}),
    ("a" * 41, {"tracks": T}),
    ("_try", {"tracks": T}),
    ("wiggle", []),
    ("wiggle", "tracks"),
    ("wiggle", None),
    (5, {"tracks": T}),
    ("wiggle", {}),
    ("wiggle", {"tracks": {}}),
    ("wiggle", {"tracks": []}),
    ("wiggle", {"tracks": {"tail": [[0, 0], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0]] * 201}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.5, 0.2]] + [[i + 1, 0] for i in range(198)]}}),
    ("wiggle", {"tracks": {"head_roll": "keys"}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [1]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [1, 0, 2]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], ["1", 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [True, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [1, None]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0.5, 0], [0.2, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[-0.1, 0], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [30, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [30.0004, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [30.001, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0.1], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [1, 0.0004]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [1, 0.0005]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.5, 1.5], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.5, 1.5004], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.5, -1.6], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.12345, 0.98765], [0.2, -0.0015], [0.3, 0.0025], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.0005, 0.1], [1, 0]]}}),
    ("wiggle", {"tracks": {"head_roll": [[0, 0], [0.0004, 0.1], [1, 0]]}}),
    ("wiggle", {"tracks": {"smile": [[0, 0], [1, 0]], "head_roll": [[0, 0], [1, 0]], "arm_left": [[0, 0], [1, 0.3]]}}),
    ("wiggle", {"needs": "head_roll", "tracks": T}),
    ("wiggle", {"needs": [""], "tracks": T}),
    ("wiggle", {"needs": ["tail"], "tracks": T}),
    ("wiggle", {"needs": ["head_roll|tail"], "tracks": T}),
    ("wiggle", {"needs": [5], "tracks": T}),
    ("wiggle", {"needs": None, "tracks": T}),
    ("wiggle", {"takes": [{"tracks": T}, {"tracks": {"smile": [[0, 0], [1, 0.5], [2, 0]]}}], "tracks": T}),
    ("wiggle", {"takes": [], "tracks": T}),
    ("wiggle", {"takes": None, "tracks": T}),
    ("wiggle", {"takes": [{"tracks": T}] * 9, "tracks": T}),
    ("wiggle", {"takes": [{"tracks": T}] * 8, "tracks": T}),
    ("wiggle", {"takes": {"tracks": T}, "tracks": T}),
    ("wiggle", {"takes": [5], "tracks": T}),
    ("wiggle", {"takes": [None], "tracks": T}),
    ("wiggle", {"takes": [{"tracks": {"tail": [[0, 0], [1, 0]]}}], "tracks": T}),
    ("wiggle", {"big": True, "mirror": 1, "exact": "yes", "tracks": T}),
    ("wiggle", {"big": False, "mirror": 0, "exact": "", "tracks": T}),
    ("wiggle", {"instead": "nod", "tracks": T}),
    ("wiggle", {"instead": "", "tracks": T}),
    ("wiggle", {"instead": "Nod", "tracks": T}),
    ("wiggle", {"instead": 5, "tracks": T}),
    ("wiggle", {"holds": ["head", "eyes"], "tracks": T}),
    ("wiggle", {"holds": [], "tracks": T}),
    ("wiggle", {"holds": ["tail"], "tracks": T}),
    ("wiggle", {"holds": "head", "tracks": T}),
    ("wiggle", {"stroke": 0.4, "tracks": T}),
    ("wiggle", {"stroke": 0, "tracks": T}),
    ("wiggle", {"stroke": 30, "tracks": T}),
    ("wiggle", {"stroke": 30.5, "tracks": T}),
    ("wiggle", {"stroke": -1, "tracks": T}),
    ("wiggle", {"stroke": "soon", "tracks": T}),
    ("wiggle", {"stroke": True, "tracks": T}),
    ("wiggle", {"stroke": None, "tracks": T}),
    ("wiggle", {"words": "  do a   little\tdance ", "tracks": T}),
    ("wiggle", {"words": "", "tracks": T}),
    ("wiggle", {"words": "x" * 80, "tracks": T}),
    ("wiggle", {"words": "x" * 81, "tracks": T}),
    ("wiggle", {"words": "do [this]", "tracks": T}),
    ("wiggle", {"words": 5, "tracks": T}),
    ("wiggle", {"words": "fête ünïcode ok", "tracks": T}),
    ("wiggle", {"tracks": T, "extra": "ignored", "name": "other"}),
]


def record(main):
    sys.path.insert(0, os.path.join(main, "core"))
    from companion import motions as M  # noqa: E402  (the main project's)
    cases = []
    for name, entry in CASES:
        try:
            cases.append({"name": name, "entry": entry, "kept": M.clean(name, entry)})
        except ValueError as error:
            cases.append({"name": name, "entry": entry, "refused": str(error)})
    # The store: kept, replaced, taken away; the words for the language model.
    folder = tempfile.mkdtemp()
    store = M.CustomMotions(os.path.join(folder, "config", "custom-motions.json"))
    steps = []
    for op, name, entry in [("set", "little_dance", {"tracks": T, "words": "do a little dance"}),
                            ("set", "stretch", {"kind": "idle", "tracks": T}),
                            ("set", "nod", {"tracks": T}),
                            ("set", "big_wave", {"tracks": T, "big": True}),
                            ("remove", "nod", None), ("remove", "nod", None),
                            ("set", "little_dance", {"tracks": T, "words": "dance a bit"})]:
        result = store.set(name, entry) if op == "set" else store.remove(name)
        steps.append({"op": op, "name": name, "entry": entry, "result": result, "all": store.all(),
                      "words": store.words()})
    with open(store.path, encoding="utf-8") as f:
        written = f.read()
    return {"controls": list(M.CONTROLS), "channels": list(M.CHANNELS), "kinds": list(M.KINDS), "try": M.TRY,
            "max_seconds": M.MAX_SECONDS, "max_keys": M.MAX_KEYS, "cases": cases, "store": steps, "written": written}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    now = json.loads(json.dumps(record(os.path.abspath(argv[1]))))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's gesture store no longer does what fixtures/motions.json holds: record it again "
                  "(python3 tools/record_standard/record_motions.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/motions.json is what Standard's gesture store does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/motions.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
