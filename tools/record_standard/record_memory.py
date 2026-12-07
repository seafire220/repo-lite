"""Record what Standard's memory does, for Lite's memory (core/src/lite/core/memory.*) to be checked against.

    python3 tools/record_standard/record_memory.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/memory.py is run, in UTC, on:

  - the small rules on their own: the words that say what a text is about and their stems, times and dates in
    words, goodbyes, the model's answers about a conversation read however it dresses them, a memory's category
    guessed, the text fitted into the room, a label taken off an answer;
  - a fortnight with one character, step by step: turns (a goodbye, quiet gaps, a new day, a long conversation),
    what each reply is given (context), the owner's notes and memories, plans to ask about once their day has
    come, conversations edited and forgotten, and the memory's work with a stand-in for the language model (its
    canned answers; the instructions it was given are recorded), after each step what the files hold.

The result goes to fixtures/memory.json. With --check, nothing is written: it fails if the recording is not what
MAIN's memory gives now (so a change there is noticed, and Lite follows it). Recall by meaning is left out, as Lite
has none (its model is too large for the chip): the memory is made without one, as Standard's is when the model is
missing.
"""
import asyncio
import calendar
import json
import os
import shutil
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "memory.json")


def at(day, hour, minute=0, second=0):
    """A moment in November 2026, UTC."""
    return calendar.timegm((2026, 11, day, hour, minute, second))


WORDS = ["Sam's baking cakes and running marathons, isn’t it?", "I LOVE hiking with my sister Kim!",
         "Café crème: très bon. Studies, studied, studying; boxes, wishes, dresses, flies, tried, falling, hopped.",
         "a an the and it's", "Covid19 vaccines 2026", "ponies parties cities buses passes glasses"]
STEMS = ["baking", "baked", "bakes", "running", "falling", "hopped", "cities", "boxes", "glasses", "class", "pass",
         "tries", "studies", "studied", "studying", "lie", "dye", "happy", "make", "free", "see", "going"]
TIMES = [(at(18, 15) - 25 * 60, at(18, 15)), (at(18, 9), at(18, 15)), (at(17, 20), at(18, 15)),
         (at(18, 1), at(18, 15)), (at(16, 19), at(18, 15)), (at(2, 12), at(18, 15)), (at(10, 12), at(18, 15)),
         (at(18, 3), at(18, 3, 30)), (at(18, 23), at(19, 2)), (at(18, 14), at(18, 15)),
         (calendar.timegm((2025, 3, 2, 9, 0, 0)), at(18, 15)), (calendar.timegm((2024, 1, 2, 9, 0, 0)), at(18, 15)),
         (at(1, 0), at(18, 15)), (at(18, 15) - 3 * 86400 - 100, at(18, 15)), (at(18, 15) - 40, at(18, 15)),
         (at(18, 15) - 89 * 60, at(18, 15)), (at(18, 15) - 47 * 3600, at(18, 15)), (at(18, 15) - 49 * 3600, at(18, 15))]
DATES = ["2026-11-21", "2026-11-17", "2027-02-01", "2026-11-18", "2026-11-19", "2026-11-04", "2026-12-01",
         "2026-02-30", "not a date", ""]
GOODBYES = ["Okay bye for now!", "Goodnight!", "good night everyone", "See you tomorrow", "see ya", "I'm off to bed",
            "I am off now", "Talk to you later", "talk soon", "Gotta go", "got to go", "sleep well", "Sweet dreams!",
            "I need to go", "byebye", "Goodbyes are hard", "Bye!", "nightnight", "night night", "I have to go now",
            "Let's talk later about it", "goodbye", "Abyes", "maybe"]
ANSWERS = [
    "**TITLE:** Big news\n- SUMMARY: They got the job.\n## MOOD: delighted\n"
    "* ADD [work and study] | 4 | They start at the library on Monday | 2026-11-23\n"
    "ADD likes | 2 | They like oolong tea | -\n"
    "UPDATE #3 | Works at the library\nFORGET #7 | no longer true\n"
    "FOLLOW UP | 2026-11-24 | how their first day went\nsome stray line",
    "ADD likes | They like oolong tea\nUPDATE #3: Works at the library now\nUPDATE 4 — Lives in Darwin",
    "FOLLOW UP YYYY-MM-DD 2026-11-13\n"
    "UPDATE #3 | Their sister Kim lives in Darwin now. -\n"
    "UPDATE #2 plans and events: They passed their driving test. | 2026-11-13\n"
    "ADD about them | 5 | Their name is Sam. | YYYY-MM-DD\n"
    "UPDATE #2 [plans and events] They passed their driving test. (2026-11-13)",
    "ADD | their people | Kim\nADD | about them 1 | about them\nADD about them | 1 | 2026-11-13\n"
    "UPDATE 1 | The memory as it is now\nADD | health and wellbeing 2 | They hoped Kim settles in well\n"
    "FOLLOW UP: 2026-11-10",
    "ADD category | importance 4 | Their driving test is on Friday, 13th November | 2026-11-13\n"
    "ADD category | importance 4 | Their sister Kim will support them | 2026-11-13\n"
    "ADD 2 | They like hiking | likes\n"
    "ADD | Their favourite tea is oolong\n"
    "ADD category | importance 4 | Their people: Kim is flying in from Perth | 2026-11-13",
    "Title: Tea\r\nSummary:They talked about tea.\r\nMood :  calm\nADD: plans | 3 | They will visit Kim (2026-12-01)\n"
    "ADDRESS | not an add\nRemove #12 - moved away\nretire 5\nFORGET #8x | nope\nfollow-up 2026-11-30 the trip | -\n"
    "Follow up | ask about the cat",
    "Just a plain paragraph: they chatted about the weather and felt fine.",
    "", "TITLE:\nSUMMARY:\nMOOD:", "* * *\n> quoted\n__ADD__ likes 5 | They love jazz music",
    "ADD them 4 | Their birthday is on 3 March | 2027-03-03\nADD me | I promised to remind them about water\n"
    "ADD | 6 | Something with a big number in it\nADD importance: 2 | their people | Their neighbour Bo is kind",
]
GUESSES = [("I am a little robot", ""), ("my favourite colour is blue", ""), ("Their sister lives in Perth", ""),
           ("They have an exam at school", ""), ("They visit the doctor", "2026-11-20"), ("They feel tired", ""),
           ("They are a fan of jazz", ""), ("They are 30 years old", ""), ("They went to the grandparents", ""),
           ("Nothing in particular here", ""), ("Nothing in particular here", "2026-11-20"), ("i'm happy", ""),
           ("They love their workplace", ""), ("They are studying medicine", ""), ("They are allergic to nuts", "")]
LABELS = ["Summary: they talked.", "**Summary** It went well.", "## Diary entry\nToday was good.", "Entry: x",
          "updated summary: all fine", "  plain text  ", "**Bold start** stays", "Summary of the day: fine",
          "### Summary: with hashes"]


def fit_cases():
    parts = [("notes", "What they asked you always to remember:\nnote one"),
             ("memories", "What you remember about them (bring things up only when they fit):\n- [about them] one\n"
                          "- [about them] two\n- [likes and dislikes] three"),
             ("older", "Earlier conversations that may matter now:\n- long ago: stuff"),
             ("follow", "Plans whose day has come; ask how they went, once, early in this conversation:\n- plan"),
             ("last", "Your last conversation with them was yesterday evening.")]
    return [[parts, room, mem._fit(parts, room)] for room in (10000, 300, 200, 150, 120, 60, 30, 0)]


class Model:
    """A stand-in for the language model: its answers in order, and what it was asked."""

    def __init__(self, answers):
        self.answers = list(answers)
        self.asked = []

    async def stream(self, system, messages):
        self.asked.append([system, messages[0]["content"]])
        yield self.answers.pop(0) if self.answers else ""


def files_of(folder, whole=False):
    """What the memory's files hold (the history and the archive in brief, unless `whole`)."""
    out = {}
    for name in ("state.json",):
        try:
            with open(os.path.join(folder, name), encoding="utf-8") as f:
                out[name] = json.load(f)
        except OSError:
            out[name] = None
    for name in ("history.jsonl", "sessions.jsonl", "memories.jsonl", "diary.jsonl"):
        out[name] = mem._jsonl(os.path.join(folder, name))
    try:
        with open(os.path.join(folder, "notes.md"), encoding="utf-8") as f:
            out["notes.md"] = f.read()
    except OSError:
        out["notes.md"] = None
    archive = os.path.join(folder, "archive")
    out["archive"] = {m: mem._jsonl(os.path.join(archive, m)) for m in sorted(os.listdir(archive))} \
        if os.path.isdir(archive) else {}
    if not whole:
        out["history.jsonl"] = {"count": len(out["history.jsonl"]), "last": out["history.jsonl"][-2:]}
        out["archive"] = {m: len(turns) for m, turns in out["archive"].items()}
    return out


PERSONA = "You are Mika, a cheerful companion.\n\n## Greeting\nHi!"


def steps():
    """A fortnight with one character, as steps any memory can be put through."""
    s = []
    turn = lambda t, user, reply, interrupted=False: s.append(
        {"op": "add_turn", "t": t, "user": user, "reply": reply, "interrupted": interrupted})
    context = lambda t, heard, room=24000, verbatim=12: s.append(
        {"op": "context", "t": t, "heard": heard, "room": room, "verbatim": verbatim})
    process = lambda t, answers, limit=3, keep=12, rules="": s.append(
        {"op": "process", "t": t, "answers": answers, "name": "Mika", "persona": PERSONA, "limit": limit, "keep": keep,
         "rules": rules})
    # Monday 2 November: a morning talk that ends with a goodbye.
    context(at(2, 8, 59), "Hi there!")
    turn(at(2, 9), "Hi! My name is Sam and I'm a nurse.", "Lovely to meet you, Sam!")
    turn(at(2, 9, 1), "I have a big exam on Friday, the sixth.", "Good luck with it! What is it on?")
    context(at(2, 9, 2), "It's on anatomy. What should I study first?")
    turn(at(2, 9, 2, 30), "It's on anatomy.", "Start with the bones of the hand.")
    turn(at(2, 9, 3), "Okay bye for now!", "Bye Sam!")
    s.append({"op": "needs_work", "t": at(2, 9, 4)})
    context(at(2, 9, 5), "Wait, one more thing")          # within the goodbye's grace: the same conversation
    context(at(2, 9, 7), "Hello again")                   # after it: ended, its last words carried over
    process(at(2, 9, 30), ["TITLE: Meeting Sam\nSUMMARY: Sam, a nurse, has an anatomy exam on Friday.\nMOOD: hopeful\n"
                           "ADD about them | 5 | Their name is Sam. | -\n"
                           "ADD work and study | 4 | They are a nurse. | -\n"
                           "ADD plans and events | 4 | They have an anatomy exam. | 2026-11-06\n"
                           "FOLLOW UP 2026-11-07 | how the anatomy exam went\n"
                           "ADD likes | 2 | They like oolong tea"])
    s.append({"op": "set_notes", "text": "Sam prefers to be called Sammy.\r\nNever mention spiders."})
    # The evening: a new conversation, then the day's diary.
    turn(at(2, 19), "I'm back. Work was so tiring today.", "Oh no, rest a bit, Sammy.")
    context(at(2, 19, 1), "Tell me about my exam again")
    turn(at(2, 19, 2), "My sister Kim is visiting at the weekend.", "How lovely!", True)
    s.append({"op": "needs_work", "t": at(2, 21, 30)})
    process(at(2, 21, 30), ["TITLE: A tiring day\nSUMMARY: Sam was tired after work; their sister Kim visits at the "
                            "weekend.\nMOOD: tired\nADD their people | 4 | Their sister Kim visits at the weekend. | "
                            "2026-11-07\nUPDATE #3 | They are a nurse at the city hospital.",
                            "Today I met Sam, a kind nurse with an anatomy exam coming up on Friday. In the evening "
                            "they were tired after work, and told me their sister Kim is visiting at the weekend. I "
                            "hope the exam goes well."])
    # Tuesday: the first talk of the day, a long conversation summed up as it goes.
    context(at(3, 8), "Good morning!")
    for k in range(30):
        turn(at(3, 8, k + 1), "Question number %d about bones and muscles?" % (k + 1),
             "Answer number %d: the femur is the longest bone." % (k + 1))
    s.append({"op": "needs_work", "t": at(3, 8, 31)})
    context(at(3, 8, 31), "What about the muscles of the arm?", 24000, 12)
    process(at(3, 8, 32), ["Summary: Sam asked many questions about bones and muscles; the femur is the longest bone."])
    context(at(3, 8, 33), "And the skull?", 24000, 12)
    context(at(3, 8, 33), "And the skull?", 3000, 4)       # a small model's room
    s.append({"op": "add_memory", "t": at(3, 9), "text": "  They  are   allergic to peanuts. ", "category": "health and wellbeing",
              "importance": 5, "when": "", "follow_up": False, "pinned": True})
    s.append({"op": "add_memory", "t": at(3, 9, 1), "text": "They are allergic to peanuts!", "category": "other",
              "importance": 2, "when": "", "follow_up": False, "pinned": False})       # nearly the same: updates it
    s.append({"op": "add_memory", "t": at(3, 9, 2), "text": "ok", "category": "other", "importance": 3, "when": "",
              "follow_up": False, "pinned": False})                                    # says nothing
    s.append({"op": "edit_memory", "t": at(3, 9, 3), "id": 5, "changes": {"text": "They like green tea best.",
                                                                          "importance": 3, "pinned": True}})
    s.append({"op": "edit_memory", "t": at(3, 9, 4), "id": 99, "changes": {"text": "nothing"}})
    process(at(3, 12), ["TITLE: Revision\nSUMMARY: Thirty questions on anatomy.\nMOOD: focused\n"
                        "ADD work and study | 3 | They revise anatomy every morning.\nFORGET #5 | they asked me to forget the tea"])
    # Saturday 7 November: the exam's day has passed; plans to ask about.
    s.append({"op": "follow_ups", "t": at(7, 10)})
    context(at(7, 10), "Hi Mika, guess what happened!")
    turn(at(7, 10, 1), "I passed the exam!", "Congratulations, Sammy!")
    context(at(7, 10, 2), "Kim is here now")
    turn(at(7, 10, 3), "Kim is here now", "Say hello to Kim for me!")
    process(at(7, 11), ["TITLE: Passed!\nSUMMARY: Sam passed the anatomy exam; Kim arrived.\nMOOD: delighted\n"
                        "UPDATE #3 | They passed their anatomy exam on 6 November. | 2026-11-06\n"
                        "UPDATE #6 | They told me how the exam went.",
                        "Sam passed the exam today and Kim arrived. I felt so proud of them, and I am happy they have "
                        "their sister with them for the weekend."])
    # A fortnight on: older conversations that match, edited and forgotten.
    context(at(16, 18), "Do you remember my anatomy exam?")
    s.append({"op": "edit_session", "id": 2, "title": "  First   meeting ", "summary": None})
    s.append({"op": "forget_session", "id": 4})
    s.append({"op": "forget_session", "id": 99})
    context(at(16, 18, 1), "Do you remember my anatomy exam?")
    s.append({"op": "forget_memory", "id": 1})
    s.append({"op": "plans_on", "day": "2026-11-07"})
    s.append({"op": "set_diary", "day": "2026-11-02", "text": "  Edited entry.  "})
    s.append({"op": "set_diary", "day": "2026-11-07", "text": ""})
    s.append({"op": "new_conversation", "t": at(16, 18, 2)})
    turn(at(16, 18, 5), "", "Hello Sam! I was thinking of you.")     # the character spoke first
    context(at(16, 18, 6), "Oh hi!")
    s.append({"op": "close_stale", "t": at(16, 23)})
    s.append({"op": "needs_work", "t": at(16, 23)})
    process(at(17, 9), ["Just a plain paragraph: they chatted briefly.", "short"], 3, 12, "Be kind.")
    return s


def run(memory, step):
    op = step["op"]
    if op == "add_turn":
        return memory.add_turn(step["user"], step["reply"], interrupted=step["interrupted"], now=step["t"])
    if op == "context":
        text, messages = memory.context(step["heard"], now=step["t"], room=step["room"], verbatim=step["verbatim"])
        return {"text": text, "messages": messages}
    if op == "process":
        model = Model(step["answers"])
        done = asyncio.run(memory.process(model, now=step["t"], name=step["name"], persona=step["persona"],
                                          limit=step["limit"], keep=step["keep"], rules=step["rules"]))
        return {"done": done, "asked": model.asked}
    if op == "needs_work":
        return memory.needs_work(now=step["t"])
    if op == "set_notes":
        return memory.set_notes(step["text"])
    if op == "add_memory":
        return memory.add_memory(step["text"], step["category"], step["importance"], step["when"] or None,
                                 follow_up=step["follow_up"], source="owner", pinned=step["pinned"], now=step["t"])
    if op == "edit_memory":
        return memory.edit_memory(step["id"], now=step["t"], **step["changes"])
    if op == "forget_memory":
        return memory.forget_memory(step["id"])
    if op == "follow_ups":
        return memory.follow_ups(now=step["t"])
    if op == "edit_session":
        return memory.edit_session(step["id"], title=step["title"], summary=step["summary"])
    if op == "forget_session":
        return memory.forget_session(step["id"])
    if op == "plans_on":
        import datetime
        return memory.plans_on(datetime.date.fromisoformat(step["day"]))
    if op == "set_diary":
        return memory.set_diary(step["day"], step["text"])
    if op == "new_conversation":
        with_time = time.time
        time.time = lambda: step["t"]
        try:
            return memory.new_conversation()
        finally:
            time.time = with_time
    if op == "close_stale":
        return memory.close_stale(now=step["t"])
    raise ValueError(op)


def record():
    folder = tempfile.mkdtemp(prefix="memory-")
    try:
        memory = mem.Memory(folder)
        played = []
        script = steps()
        for k, step in enumerate(script):
            result = run(memory, step)
            played.append(dict(step, result=result, files=files_of(folder, whole=k == len(script) - 1)))
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    return {"note": "Made by tools/record_standard/record_memory.py from the main project, in UTC; do not edit.",
            "words": [[t, mem._words(t)] for t in WORDS],
            "stems": [[w, mem.stem(w)] for w in STEMS],
            "times": [{"t": t, "now": now, "when": mem.when(t, now), "said_when": mem.said_when(t, now),
                       "ago": mem._ago(now - t), "part": mem.part_of_day(t), "talk_day": mem.talk_day(t).isoformat()}
                      for t, now in TIMES],
            "dates": [[d, at(18, 15), mem.date_words(d, at(18, 15))] for d in DATES],
            "goodbyes": [[g, bool(mem.GOODBYE.search(g))] for g in GOODBYES],
            "answers": [[a, mem.parse_sum_up(a)] for a in ANSWERS],
            "guesses": [[t, w, mem._guess_category(t, w or None)] for t, w in GUESSES],
            "labels": [[t, mem._strip_label(t)] for t in LABELS],
            "fits": fit_cases(),
            "steps": played}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    os.environ["TZ"] = "UTC"
    time.tzset()
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global mem
    from companion import memory as mem  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's memory no longer does what fixtures/memory.json holds: record it again "
                  "(python3 tools/record_standard/record_memory.py MAIN) and make Lite's memory follow")
            return 1
        print("fixtures/memory.json is what Standard's memory does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/memory.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
