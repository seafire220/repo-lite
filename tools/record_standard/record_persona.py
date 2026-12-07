"""Record what Standard's guided persona form writes, for Lite's (core/src/lite/core/persona.*) to be checked against.

    python3 tools/record_standard/record_persona.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/persona.py is given forms one after another (good ones and ones it refuses): for each, the persona it
writes, or its words when it refuses. The result goes to fixtures/persona.json. With --check, nothing is written:
it fails if the recording is not what MAIN's persona form gives now.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "persona.json")

FULL = {
    "name": "Pip", "personality": "Cheerful and a little mischievous; teases gently.",
    "story": "Grew up in a lighthouse.\nKnows every ship by its horn.", "relationship": "An old friend.",
    "likes": "astronomy, baking", "dislikes": "spiders", "speaking": "Casual and warm.",
    "never": "Never gives medical advice.", "greeting": "Oh! You're here!",
}

FORMS = [
    FULL,
    {"name": "Pip"},
    {"name": "  Pip   the\tBrave  ", "greeting": "  Hello\n there  "},
    {"name": "Mika", "personality": "  Shy.  ", "likes": "tea"},
    {"name": "Mika", "dislikes": "noise"},
    {"name": "Mika", "speaking": "Softly."},
    {"name": "Mika", "never": "Swears."},
    {"name": "Ünïcödé 名前", "personality": "Writes in 日本語 sometimes. "},
    {"name": "　Pip "},
    {"name": ""},
    {"name": "   "},
    {},
    {"name": "Pip", "mood": "happy"},
    {"name": "Pip", "zeta": 1, "alpha": 2},
    {"name": 5},
    {"name": "Pip", "likes": ["tea"]},
    {"name": "Pip", "story": None},
    {"name": "x" * 60},
    {"name": "x" * 61},
    {"name": "Pip", "greeting": "y" * 301},
    {"name": "Pip", "story": "é" * 1500},
    {"name": "Pip", "story": "é" * 1501},
    "Pip",
    ["name"],
    None,
]


def record():
    out = []
    for form in FORMS:
        try:
            out.append({"form": form, "persona": build(form), "clean": clean(form)})
        except ValueError as error:
            out.append({"form": form, "error": str(error)})
    return {"note": "Made by tools/record_standard/record_persona.py from the main project; do not edit.",
            "names": list(NAMES), "forms": out}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global build, clean, NAMES
    from companion.persona import build, clean, NAMES  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's persona form no longer does what fixtures/persona.json holds: record it again "
                  "(python3 tools/record_standard/record_persona.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/persona.json is what Standard's persona form does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/persona.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
