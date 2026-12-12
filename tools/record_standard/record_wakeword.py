"""Record what Standard's wake word does with words, for Lite's (core/src/lite/core/wakeword.*) to be checked against.

    python3 tools/record_standard/record_wakeword.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. From its
core/companion/wakeword.py: the words cleaned (typed names with accents, marks, other scripts, letter-like symbols,
and every town's name in the list, as one checksum), the words to listen for from a character's name and the owner's
own, what was said after the wake words in transcripts, the words as the page shows them, the similarity it compares
names with (difflib's), and its sensitivities; from its device.py, how long it listens after the words and after a
reply. The result goes to fixtures/wakeword.json. With --check, nothing is written: it fails if the recording is not
what MAIN gives now.
"""
import difflib
import gzip
import hashlib
import json
import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
FIXTURE = os.path.join(ROOT, "fixtures", "wakeword.json")
PLACES = os.path.join(ROOT, "shared", "core", "companion", "data", "places.tsv.gz")

TYPED = ["Mika", "  mika  ", "Zoë", "José María", "Chloé-Anne", "Renée", "O'Neil", "D’Arcy", "Mary-Jane", "Ægir",
         "Œdipus", "Straße", "ẞig", "Işıl", "İpek", "ǅemal", "ŉ", "ﬁona", "Ｍｉｋａ", "𝓜𝓲𝓴𝓪", "𝐋𝐮𝐜𝐲", "Ⓜⓘⓚⓐ",
         "🄼ika", "Mika2", "R2-D2", "Mika 🌸", "東京", "ミカ", "Миша", "Σοφία", "Hà Nội", "émile", "A⃝",
         "Ω", "Ⅻ", "½", "K", "Å", "ǈ", "ǰ", "ΐ", "x y", "tab\there", "new\nline", "'", "''", "a'", "Hey, Mika!",
         "HELLO   THERE", "", "   ", "dr. who?", "Tomato Face", "hey tomato-face", "l'Éa", "Ngũgĩ", "Þór", "Ðuro",
         "Ørsta", "Łukasz", "Ħal", "Ŋ", "ĸ", "ſam", "Ǆ", "ꝏ", "ꜳ", "Ꞵ", "ɐ", "ᴀ", "ᵃ", "ₐ", "ⓐ", "⒜", "℡", "™", "№"]

NAMES = ["Mika", "Mika Sato", "mika-chan", "Zoë", "  ", "", "Dr. Who", "O'Neil", "東京", "Ｍｉｋａ", "Lucy Rose", "'",
         "R2-D2", "Anne-Marie", "José", "Ægir the Bold", "42", "Hey"]
PHRASES = ["", "  ", "hey mika", "Hey, Mika!", "computer", "ok tomato face", "東京", "hello there friend", "'",
           "Mika", "HEY   YOU"]

TRANSCRIPTS = [
    "Hey Mika, what time is it?", "Hey Mika.", "hey mika", "Hamika what time is it", "A Mika, tell me a joke.",
    "Hey, Mika, what's the weather like?", "Hi Micah, how are you today?", "Hello Mika?", "Hello Mika what?",
    "Mika", "Mika?", "hey", "hey there", "Hey there, what time is it?", "OK Mika set a timer for ten minutes",
    "Okay. Mika. Set a timer.", "oh hi mika can you hear me", "Yo Meeka what's up", "Hello, Meika, play some music.",
    "Hey Mike, did you see the game?", "Mikaela, are you there?", "Hey Mika-chan, good morning.",
    "Hey Mika... um... never mind", "Hey Mika, stop.", "Hey Mika, stop?", "Hey Mika! Stop!", "", "   ",
    "Hey   Mika   what   time   is   it", "Hey Mika,what time is it", "hello' mika how are you", "HIYA MIKA HOW ARE YOU",
    "Hey Lucy, tell me a story.", "Hi Oliver! What's on today?", "hey tomato face what time is it",
    "hey tomato what time is it", "Tomato face, what's for dinner?", "One two three four five six",
    "a b c d e f", "Hey hey Mika what time is it", "Hey Mika Mika what time is it", "Mika is my favourite character.",
    "I told Mika about it.", "What time is it, Mika?", "hey mika what time is it", "Hey Mïka, what now?",
    "Hey Mika, ¿qué hora es?", "Hey 東京, what time is it?", "Hey Mika ,, what time is it?", "Hey Mika: what's up?",
    "Hey Mika; tell me.", "Hey Mika! What's up!", "Hey Mika. Yes.", "Hey Mika. Yes?", "Hey Mika yes", "hi",
]
WORD_SETS = [["HEY MIKA", "HI MIKA", "HELLO MIKA"], ["HEY LUCY", "HI LUCY", "HELLO LUCY"],
             ["HEY OLIVER", "HI OLIVER", "HELLO OLIVER"], ["OK TOMATO FACE"], ["hey mika"], [], [""],
             ["HEY 東京"], ["COMPUTER"]]


def ratio_pairs():
    rng = random.Random(11)
    pairs = [("MIKA", "MIKA"), ("MICAH", "MIKA"), ("MIKE", "MIKA"), ("HAMIKA", "MIKA"), ("MEEKA", "MIKA"),
             ("", ""), ("", "MIKA"), ("MIKA", ""), ("ABCD", "BCDA"), ("AAAA", "AA"), ("ABAB", "BABA"),
             ("HEY MIKA", "MIKA"), ("TOMATO FACE", "FACE"), ("MIKAELA", "MIKA"), ("M", "MIKA")]
    letters = "ABMIKAE '"
    for _ in range(400):
        a = "".join(rng.choice(letters) for _ in range(rng.randint(0, 9)))
        b = "".join(rng.choice(letters) for _ in range(rng.randint(0, 9)))
        pairs.append((a, b))
    # Long enough for difflib's "autojunk" (a second string of 200 or more).
    for _ in range(12):
        a = "".join(rng.choice("ABC") for _ in range(rng.randint(150, 260)))
        b = "".join(rng.choice("ABCD") for _ in range(rng.randint(190, 260)))
        pairs.append((a, b))
    return pairs


def record(main):
    sys.path.insert(0, os.path.join(main, "core"))
    from companion import wakeword as K  # noqa: E402  (the main project's)
    device_py = open(os.path.join(main, "core", "companion", "device.py"), encoding="utf-8").read()
    windows = {name: float(re.search(r"^%s = ([0-9.]+)" % name, device_py, re.M).group(1))
               for name in ("WAKE_WINDOW", "FOLLOW_UP_WINDOW")}
    names = []
    with gzip.open(PLACES, "rt", encoding="utf-8") as f:
        for line in f:
            if line[0] in "#@":
                continue
            names.append(line.split("\t")[0])
    cleaned = [K.clean(n) for n in names]
    out = {
        "clean": {"typed": {t: K.clean(t) for t in TYPED},
                  "towns": {"count": len(names), "sha256": hashlib.sha256("\n".join(cleaned).encode()).hexdigest()}},
        "phrases": [[n, p, K.phrases(n, p)] for n in NAMES for p in PHRASES],
        "after_wake": [[t, w, K.after_wake(t, w)] for w in WORD_SETS for t in TRANSCRIPTS],
        "title": {w: w.title() for w in sorted({x for n in NAMES for p in PHRASES for x in K.phrases(n, p)} |
                                               {"DON'T STOP", "O'NEIL", "A B", "'TIS", "X'Y'Z", ""})},
        "ratio": [[a, b, difflib.SequenceMatcher(None, a, b).ratio()] for a, b in ratio_pairs()],
        "sensitivity": sorted(K.SENSITIVITY),
        "windows": windows,
    }
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    now = json.loads(json.dumps(record(os.path.abspath(argv[1]))))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's wake word no longer does what fixtures/wakeword.json holds: record it again "
                  "(python3 tools/record_standard/record_wakeword.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/wakeword.json is what Standard's wake word does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/wakeword.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
