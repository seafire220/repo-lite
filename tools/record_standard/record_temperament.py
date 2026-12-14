"""Record what Standard makes of a character's temperament (its core/companion/temperament.py): the values it
suggests from a personality's words, what it keeps of the settings page's values, and what it tells the stage, for
Lite's (core/src/lite/core/temperament.*) to be checked against.

    python3 tools/record_standard/record_temperament.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. The result goes to
fixtures/temperament.json. With --check, nothing is written: it fails if MAIN does otherwise now.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "temperament.json")

PERSONALITIES = [
    "",
    "A calm, gentle librarian who speaks softly.",
    "Bubbly! Energetic, cheerful and outgoing; a bit chaotic, very playful.",
    "Shy and reserved. Quiet, a little awkward, but warm once you know her.",
    "She is calm and quiet, but dramatic and theatrical when excited; lively at parties.",
    "Tsundere, aloof and cold at first. Secretly affectionate.",
    "A soft-spoken, laid-back cat who is over-the-top dramatic about dinner.",
    "Calmness is not his thing: he is restless, hyperactive and loud. Calm-ish never.",
    "CHEERFUL and LOUD, Energetic, PLAYFUL, Outgoing, SPIRITED, Peppy.",
    "Stoic, stern, serious, formal, guarded; distant and taciturn.",
    "Calm—quiet—serene. Shy_ness? Warmth. Lively123 lively_ lively.",
    "Café owner, calm et élégant; quiet. Écoute bien. Energetic? Non.",
    "deadpan kuudere dandere introvert timid withdrawn bashful",
    "mischievous, adventurous, impulsive, fidgety, upbeat, vivacious, spunky, sporty, boisterous",
]
VALUES = [
    None, {}, {"liveliness": 0.7}, {"expressiveness": 0.2}, {"liveliness": 1.5, "expressiveness": -2},
    {"liveliness": "0.35", "expressiveness": "lots"}, {"liveliness": True, "expressiveness": False},
    {"liveliness": 0.333333, "expressiveness": 0.6666}, {"liveliness": 0.125, "expressiveness": 0.375},
    {"liveliness": 0.05, "expressiveness": 0.95}, {"liveliness": None, "expressiveness": [1]},
    {"liveliness": 0, "expressiveness": 1},
]


def record(temperament):
    out = {"note": "Made by tools/record_standard/record_temperament.py from the main project; do not edit.",
           "suggest": [], "clean": []}
    for text in PERSONALITIES:
        out["suggest"].append({"personality": text, "suggested": temperament.suggest(text)})
    for values in VALUES:
        energy, expressiveness = temperament.for_stage(values)
        out["clean"].append({"values": values, "clean": temperament.clean(values),
                             "for_stage": {"energy": energy, "expressiveness": expressiveness}})
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    import companion.temperament as temperament  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record(temperament)))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's temperament no longer does what fixtures/temperament.json holds: record it again "
                  "(python3 tools/record_standard/record_temperament.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/temperament.json is what Standard's temperament does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/temperament.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
