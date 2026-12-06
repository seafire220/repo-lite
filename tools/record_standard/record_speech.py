"""Record what Standard's conversation does with words and sound, for Lite's core to be checked against.

    python3 tools/record_standard/record_speech.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its core
(core/companion/speech_text.py, family.py, characters.py, conversation.py and performance.py) is run on fixed inputs:

  - replies streamed in pieces of several sizes, cut into sentences with their feelings, gestures, timers and
    alarms (speech_text.Splitter), and the smaller rules on their own (tags, durations, stage directions, what
    is said aloud, the speaking rules, family-safe softening, a persona's greeting);
  - the instructions a reply is given (conversation.system_prompt), at a fixed time;
  - where each syllable is heard in the four test recordings (fixtures/speech/), from the whole sound
    (performance.syllable_offsets) and as it streams in (performance.SyllableMarks).

The result goes to fixtures/speech_text.json. With --check, nothing is written: it fails if the recording is not
what MAIN's core gives now (so a change there is noticed, and Lite follows it).
"""
import datetime
import json
import os
import random
import sys
import wave
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURES = os.path.join(HERE, "..", "..", "fixtures")
FIXTURE = os.path.join(FIXTURES, "speech_text.json")

REPLIES = [
    "[happy] Hi there! It's so good to see you. How was your day?",
    "That's a long first sentence that keeps going on and on, with a comma in the middle, so the voice can "
    "start early. Then more words follow it.",
    "*giggles* Oh. You're funny! [nod] Yes, I agree with you completely.",
    "Of course! [timer 5m tea] I'll remind you about the tea. [alarm 07:30 wake up] And the alarm is set too.",
    "[emotion: sad] I'm so sorry to hear that. [surprised] Wait, really? That's quite something.",
    "I'm *really* glad you came (smiles). <happy> Me too, honestly.",
    "That's wonderful 😊 I love it so much! 😢 But it is also a little bit sad.",
    "**Bold** words and `code` here.\n- a list item that goes on\n- another item in the list",
    "[cancel tea] Done, the tea timer is gone. [search weather in Brisbane today]",
    "Hmm... let me think about it. [thinking] Maybe tomorrow would work? [1] That was a footnote.",
    "Okay then, see you a bit later [hap",
    "See you soon, my friend! [wave] [happy]",
    "Oh. Ah. Well, that is something else entirely, isn't it?",
    "Café?! Ça va… très bien, merci beaucoup!",
    "*smiles warmly* Welcome home. *waves* I missed you today.",
    "[timer 1h30m bread] [timer 90s eggs] Two timers, as you asked.",
    "I said no.\nThen I said yes, and that settled it.",
]
CHUNKINGS = [[1], [3], [7], [2, 5, 1, 11], [1000]]

DURATIONS = ["5m", "90s", "1h30m", "2 minutes", "10", "abc", "0m", "1.5h", "45 seconds"]
TAGS = ["happy", "Happy", "wave", "timer 5m tea", "timer 1h30m", "alarm 7:05 up", "alarm 25:00 x", "cancel tea",
        "search news today", "nod twice", "", "unknown thing"]
DIRECTIONS = [("smiles", False), ("giggles softly", True), ("emotion: happy", False), ("1", False),
              ("looks away shyly", True), ("really", True), ("hands on hips", True), ("nervously", True),
              ("a very long direction with many words in it", True), ("2023", True)]
SPOKEN = ["**Hi** there 😊 *waves*", "Hello , world .", "  spaced   out  ", "# Heading\n- item one"]
SOFTEN = ["What the hell, that's damn good.", "Oh shit, it fell.", "Nothing to soften here.",
          "That bastard, honestly!", "Pissed off, really."]
PERSONAS = ["You are Ada.\n\nYou like trains.\n\n## Greeting\n\nHello! I'm Ada.\nNice to meet you.\n\n## Notes\n\nKind.",
            "You are Bo, with no greeting at all.", "## Greeting\nHi!"]
GESTURE_SETS = [["nod", "shake", "bow", "tilt"], ["nod", "wave", "laugh", "shrug", "brow_flash", "look_away"], []]
EVERYTHING = ["nod", "shake", "tilt", "wave", "laugh", "shrug", "look_down", "brow_flash", "bow"]


def pieces(text, sizes):
    out, at, k = [], 0, 0
    while at < len(text):
        n = sizes[k % len(sizes)]
        out.append(text[at:at + n])
        at += n
        k += 1
    return out


def split(text, sizes):
    s = speech_text.Splitter()
    out = []
    for piece in pieces(text, sizes):
        out += s.feed(piece)
    out += s.flush()
    return [[t, e, a] for t, e, a in out]


def samples(path):
    with wave.open(path, "rb") as w:
        return w.getframerate(), w.readframes(w.getnframes())


def record():
    replies = [{"text": r, "chunks": sizes, "pieces": split(r, sizes)} for r in REPLIES for sizes in CHUNKINGS]
    now = datetime.datetime(2026, 12, 6, 18, 30)
    prompts = []
    for persona in PERSONAS[:2]:
        for gestures in GESTURE_SETS:
            for family_safe in (False, True):
                for search in (False, True):
                    args = {"persona": persona, "remembered": "Their name is Sam.\nThey like tea.",
                            "gestures": gestures, "family_safe": family_safe, "search_tag": search,
                            "today": "Today is Sam's birthday."}
                    prompts.append(dict(args, prompt=conversation.system_prompt(
                        persona, args["remembered"], now=now, search_tag=search, gestures=gestures,
                        family_safe=family_safe, today=args["today"])))
    with open(os.path.join(FIXTURES, "speech", "speech.json"), encoding="utf-8") as f:
        recordings = json.load(f)["recordings"]
    heard = []
    for item in recordings:
        rate, pcm = samples(os.path.join(FIXTURES, "speech", item["file"]))
        plan = performance.Planner(random.Random(1)).plan(item["said"], EVERYTHING)
        timing = plan["timing"]
        marks, pos = [], 0
        sm = performance.SyllableMarks(rate, timing)
        for at in range(0, len(pcm), 3200):
            for piece in sm.feed(pcm[at:at + 3200]):
                if isinstance(piece, bytes):
                    pos += len(piece)
                else:
                    marks.append([pos, piece[1]])
        heard.append({"file": item["file"], "said": item["said"], "rate": rate, "timing": timing,
                      "offsets": performance.syllable_offsets(pcm, rate, timing), "streamed": marks})
    return {"note": "Made by tools/record_standard/record_speech.py from the main project; do not edit.",
            "replies": replies,
            "durations": [[d, speech_text.parse_duration(d)] for d in DURATIONS],
            "tags": [[t, speech_text.parse_tag(t)] for t in TAGS],
            "directions": [[d, s, speech_text.stage_direction(d, starred=s)] for d, s in DIRECTIONS],
            "spoken": [[t, speech_text.clean_for_speech(t)] for t in SPOKEN],
            "rules": [[g, speech_text.speech_rules(g)] for g in GESTURE_SETS],
            "soften": [[t, family.soften(t)] for t in SOFTEN],
            "personas": [[p, list(characters.split_persona(p))] for p in PERSONAS],
            "even_timing": [[n, performance.even_timing(n)] for n in (0, 1, 5)],
            "prompts": prompts,
            "heard": heard}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global speech_text, family, characters, conversation, performance
    from companion import characters, conversation, family, performance, speech_text  # noqa: E402  (the main project's)
    with mock.patch.object(performance.phonemes, "espeak_path", return_value=None):
        now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's conversation no longer does what fixtures/speech_text.json holds: record it again "
                  "(python3 tools/record_standard/record_speech.py MAIN) and make Lite's core follow")
            return 1
        print("fixtures/speech_text.json is what Standard's conversation does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/speech_text.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
