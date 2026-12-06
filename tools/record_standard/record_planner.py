"""Record what Standard's speech planner plans, for Lite's planner to be checked against.

    python3 tools/record_standard/record_planner.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/performance.py plans a set of sentences (syllables from the spelling, as Lite has no espeak-ng; seeded
random choices; its memory of big movements kept across them, as in a conversation) and guesses their feelings; the
result goes to fixtures/planner.json. With --check, nothing is written: it fails if the recording is not what MAIN's
planner gives now (so a change to Standard's planner is noticed, and Lite follows it).
"""
import json
import os
import random
import sys
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "planner.json")

EVERYTHING = ["nod", "shake", "tilt", "wave", "laugh", "shrug", "look_down", "brow_flash", "bow"]
NO_ARMS = ["nod", "shake", "tilt", "look_down", "brow_flash"]

# (text, gestures the character can make, asked for, first sentence, strokes, expressiveness, seed)
CASES = [
    ("Hello there! How are you today?", EVERYTHING, [], True, None, 1.0, 1),
    ("Hi, it's so good to see you again.", EVERYTHING, [], True, None, 1.0, 2),
    ("Yes, I think that's a wonderful idea!", EVERYTHING, [], False, None, 1.0, 3),
    ("No, I don't think we should do that.", EVERYTHING, [], False, None, 1.0, 4),
    ("No problem at all, happy to help.", EVERYTHING, [], False, None, 1.0, 5),
    ("Haha, that's really funny.", EVERYTHING, [], False, None, 1.0, 6),
    ("Maybe we could try something else?", EVERYTHING, [], False, None, 1.0, 7),
    ("Maybe we could try something else?", NO_ARMS, [], False, None, 1.0, 7),
    ("Thank you so much for asking.", EVERYTHING, [], False, None, 1.0, 8),
    ("I'm sorry to hear that, it sounds rough.", EVERYTHING, [], False, None, 1.0, 9),
    ("First, open the box. Then, take out the card. Finally, plug it in.", EVERYTHING, [], False, None, 1.0, 10),
    ("That is AMAZING news!", EVERYTHING, [], False, None, 1.0, 11),
    ("Goodbye, take care and talk soon.", EVERYTHING, [], False, {"wave": 0.5}, 1.0, 12),
    ("Do you really want to know?", EVERYTHING, ["tilt"], False, None, 1.0, 13),
    ("Absolutely, I'd love to!", EVERYTHING, ["nod"], False, None, 1.4, 14),
    ("Well, I guess it's sort of complicated; let me think.", EVERYTHING, [], False, None, 0.6, 15),
    ("The meeting is at 10 tomorrow, in room 204.", EVERYTHING, [], False, None, 1.0, 16),
    ("Queue the beautiful audio, you've earned it.", EVERYTHING, [], False, None, 1.0, 17),
    ("Couldn't we, perhaps, wait—just a little?", EVERYTHING, [], False, None, 1.0, 18),
    ("Okay… okay. Let's see what happens next!", EVERYTHING, [], False, {"nod": 0.1}, 1.0, 19),
    ("Wow, I can't believe it's already Friday!", EVERYTHING, [], False, None, 1.0, 20),
    ("Never mind, it's not a big deal.", EVERYTHING, [], False, None, 1.0, 21),
    ("Hey you, welcome back home!", EVERYTHING, [], True, {"wave": 0.9}, 1.0, 22),
    ("Sure thing, see you later then.", EVERYTHING, [], False, None, 1.0, 23),
    ("¿Qué tal? Café con leche, por favor.", EVERYTHING, [], False, None, 1.0, 24),
    ("Hmm.", EVERYTHING, [], False, None, 1.0, 25),
    ("...", EVERYTHING, [], False, None, 1.0, 26),
]

FEELINGS = [
    "I love this so much, it's wonderful!",
    "I'm so sorry, that must have been awful.",
    "Ugh, that's so unfair and ridiculous.",
    "Wow, no way, really?",
    "Um, oops, that's a bit embarrassing.",
    "Hmm, let me think, maybe.",
    "The train leaves at nine.",
    "Great, but also a bit sad.",
    "Haha, that's hilarious!",
]


def record():
    """The recording: each case's plan (the planner kept from one case to the next, as in a conversation, for
    its memory of big movements), and each sentence's guessed feeling."""
    with mock.patch.object(performance.phonemes, "espeak_path", return_value=None):
        plans = []
        planner = performance.Planner(random.Random(0))
        for text, available, asked, first, strokes, expressiveness, seed in CASES:
            planner.rng = random.Random(seed)
            planner.expressiveness = expressiveness
            plans.append({"text": text, "available": available, "asked": asked, "first": first, "strokes": strokes,
                          "expressiveness": expressiveness, "seed": seed,
                          "plan": planner.plan(text, available, asked=asked, first=first, strokes=strokes)})
        return {"note": "Made by tools/record_standard/record_planner.py from the main project; do not edit.",
                "plans": plans,
                "feelings": [{"text": t, "feeling": performance.guess_feeling(t)} for t in FEELINGS],
                "random": [random.Random(seed).random() for seed in (0, 1, 42, 2 ** 40 + 7)]}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global performance
    from companion import performance  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's planner no longer plans what fixtures/planner.json holds: record it again "
                  "(python3 tools/record_standard/record_planner.py MAIN) and make Lite's planner follow")
            return 1
        print("fixtures/planner.json is what Standard's planner plans")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/planner.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
