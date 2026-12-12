"""Record what Standard says about the owner's day, for Lite's (core/src/lite/core/day.*) to be checked against.

    python3 tools/record_standard/record_day.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. From its
core/companion/special_days.py and device.py: Easter for two centuries; what is special about each day of a year
and a half with an owner's birthday, a character's arrival, dates the owner added (yearly and once) and the
holidays, with the switches off and on; the festive picture; the time in words for every minute of a day; what the
character says when a timer, an alarm or a wake-up rings without the language model, and the hint on the screen;
whether an hour is within a span; and the daily wake-ups: which ring at each moment of a week (each once a day, on
its days, within five minutes of its time) and which comes next; the time as the alarm prompts say it ("7 am"), the
prompts themselves, and how often and how long it rings; and speaking first (Device.greet): whether it greets
someone heard at each hour of a day, after each time apart, with each choice, and again a minute later, with the
prompt it gives the model. All in UTC. The result goes to fixtures/day.json.
With --check, nothing is written: it fails if the recording is not what MAIN gives now.
"""
import asyncio
import datetime
import json
import os
import sys
import tempfile
import time
import types

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "day.json")

SETTINGS = [
    {},
    {"owner": {"birthday": "03-14"}},
    {"owner": {"birthday": "1990-03-14"}, "special_days": {"dates": [
        {"date": "06-01", "what": "Mum's birthday"}, {"date": "2015-09-20", "what": "our wedding anniversary"},
        {"date": "2027-02-02", "what": "the dentist", "once": True}, {"date": "2027-02-03", "what": "  "},
        {"date": "2-3", "what": "a broken date"}, {"date": "02-29", "what": "a leap day"}]}},
    {"owner": {"birthday": "02-29"}},
    {"owner": {"birthday": "2000-02-29"}, "special_days": {"holidays": False}},
    {"owner": {"birthday": "03-14"}, "special_days": {"on": False}},
    {"special_days": {"festive": False, "dates": [{"date": "12-25", "what": "a quiet day"}]}},
]
ARRIVED = [None, "2026-01-15", "2025-12-25", "2024-02-29"]


def record():
    out = {"easter": [easter(y).isoformat() for y in range(1950, 2151)]}
    days = []
    start = datetime.date(2026, 1, 1)
    for n in range(0, 550):
        day = start + datetime.timedelta(days=n)
        for i, s in enumerate(SETTINGS):
            for a in ARRIVED:
                found = on(day, s, datetime.date.fromisoformat(a) if a else None)
                if found:
                    days.append({"day": day.isoformat(), "settings": i, "arrived": a, "special": found,
                                 "festive": festive(found, s)})
    out["settings"] = SETTINGS
    out["special"] = days
    base = int(datetime.datetime(2026, 12, 7, tzinfo=datetime.timezone.utc).timestamp())
    out["words"] = [time_in_words(base + 60 * m) for m in range(24 * 60)]
    lines = []
    for kind in ("wake", "alarm", "timer"):
        for label in ("", "timer", "alarm", "wake up", "Wake-up", "pasta", "the bins"):
            for name in ("", "Sam"):
                for attempt in range(5):
                    for weather in ("", "It's 12 degrees and cloudy."):
                        t = base + 7 * 3600 + 30 * 60 + attempt * 61
                        lines.append({"kind": kind, "label": label, "t": t, "name": name, "attempt": attempt,
                                      "weather": weather, "line": ring_line(kind, label, t, name, attempt, weather)})
    out["lines"] = lines
    out["hints"] = [{"label": label, "kind": kind, "hint": ring_hint(label, kind)}
                    for kind in ("wake", "alarm", "timer", "other") for label in ("", "Alarm", "pasta", " wake-up ")]
    out["within"] = [[within_hours(base + h * 3600 + 1800, s, e) for h in range(24)]
                     for s, e in ((22, 7), (7, 22), (0, 0), (23, 0), (0, 23), (5, 12), (12, 5), (8, 8))]
    out["wake_ups"] = wake_ups(base)
    out["clock_words"] = [clock_words(base + 60 * m) for m in range(24 * 60)]
    out["prompts"] = {kind: RING_PROMPTS[kind] % {"time": "7:30 am", "label": "the bins"} for kind in sorted(RING_PROMPTS)}
    out["ring"] = {"times": RING_TIMES, "again": RING_AGAIN, "louder": RING_LOUDER, "wait": RING_WAIT,
                   "answer": ANSWER_WINDOW, "late": WAKE_LATE}
    out["greet_choices"] = GREET_CHOICES
    out["greetings"] = greetings(base)
    out["greeting"] = {"presence": PRESENCE_SECONDS, "morning_hours": list(MORNING_HOURS), "answer": ANSWER_WINDOW}
    return out


WAKE_UPS = [
    {"id": "a1", "time": "07:00", "label": "work", "days": [0, 1, 2, 3, 4], "on": True},
    {"id": "b2", "time": "09:30", "label": "", "days": [5, 6]},
    {"id": "c3", "time": "06:15", "label": "the gym", "days": [2], "on": False},
    {"time": "23:59", "label": "late"},
    {"id": "e5", "time": "nonsense", "label": "broken"},
    {"id": "f6", "time": "00:00", "days": []},
]


def wake_ups(base):
    """Which wake-ups ring as a week goes by (as the device looks every minute, with a restart's gap), and the next
    one at each moment."""
    folder = tempfile.mkdtemp()
    settings = {"alarms": {"wake_ups": WAKE_UPS}}
    rung = []
    fake = types.SimpleNamespace(store=types.SimpleNamespace(settings=lambda: settings), data_dir=folder,
                                 _wake_rung_path=lambda: os.path.join(folder, "wake-ups.json"),
                                 _ring=lambda label, kind: rung.append([label, kind]))
    steps = []
    # base is a Monday. Every minute for a week, with the device off from Wednesday 06:00 to 07:03 (the wake-up at
    # 07:00 rings late, within five minutes) and from Thursday 06:58 to 07:06 (too late: not rung).
    for m in range(0, 7 * 24 * 60):
        t = base + m * 60
        off = (2 * 1440 + 360 <= m < 2 * 1440 + 423) or (3 * 1440 + 418 <= m < 3 * 1440 + 426)
        if off:
            continue
        before = len(rung)
        got = Device.wake_step(fake, t)
        if got or len(rung) != before:
            steps.append({"t": t, "rang": got})
    nexts = [{"t": base + k * 4111, "next": Device.next_wake_up(fake, base + k * 4111)} for k in range(0, 160)]
    return {"wake_ups": WAKE_UPS, "rang": steps, "next": nexts}


GREET_CHOICES = [
    {"on": False},
    {"on": True},
    {"on": True, "morning": False},
    {"on": True, "after_hours": 1, "quiet_from": 0, "quiet_to": 0},
    {"on": True, "after_hours": 24, "quiet_from": 23, "quiet_to": 5},
    {"on": True, "after_hours": 8, "quiet_from": 22, "quiet_to": 8, "morning": True},
]
# Seconds since the last thing said (None: nothing ever was), round the edges of the rules and of Python's rounding.
GREET_APART = [None, 0, 1800, 5400, 9000, 4 * 3600, 9 * 3600, 30 * 3600, 129600, 216000, 3 * 86400, 40 * 86400]


def greeter(choices, last_turn):
    """Standard's device as greet() sees it: idle, a character on the screen, nothing ringing; the model's reply
    recorded, not fetched."""
    told = []

    class Talk:
        busy = False

        def start(self, text, prompt=None):
            told.append(prompt)
            done = asyncio.get_running_loop().create_future()
            done.set_result(types.SimpleNamespace(error=None, interrupted=False))
            return done

    async def weather_now():
        return None

    settings = {"speak_first": choices, "listening": {"mode": "auto"}}
    fake = types.SimpleNamespace(
        store=types.SimpleNamespace(settings=lambda: settings), muted=False, state="idle", conversation=None,
        active_id=lambda: "aria", rings=[], last_greeting=0.0, listening=False, answer_until=0.0,
        memory=lambda cid: types.SimpleNamespace(last_turn_time=lambda: last_turn), make_conversation=lambda: Talk(),
        emit=lambda kind, data: told.append({kind: data}), weather_now=weather_now,
        set_state=lambda state: None, stage=types.SimpleNamespace(state=lambda state: None))
    return fake, told


def greetings(base):
    out = []
    for i, choices in enumerate(GREET_CHOICES):
        for hour in range(24):
            t = base + hour * 3600 + 17 * 60
            for apart in GREET_APART:
                fake, told = greeter(choices, 0 if apart is None else t - apart)
                tries = []
                for later in (0, 60):
                    del told[:]
                    asyncio.run(Device.greet(fake, t + later))
                    prompts = [x for x in told if not isinstance(x, dict)]
                    events = [x["speaking first"] for x in told if isinstance(x, dict) and "speaking first" in x]
                    tries.append({"prompt": prompts[0] if prompts else None, "event": events[0] if events else None,
                                  "listened": fake.listening})
                    fake.listening = False
                out.append({"choices": i, "t": t, "apart": apart, "tries": tries})
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    os.environ["TZ"] = "UTC"
    time.tzset()
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global easter, on, festive, time_in_words, ring_line, ring_hint, within_hours, Device, clock_words
    global RING_PROMPTS, RING_TIMES, RING_AGAIN, RING_LOUDER, RING_WAIT, ANSWER_WINDOW, WAKE_LATE
    global PRESENCE_SECONDS, MORNING_HOURS
    from companion.special_days import easter, on, festive  # noqa: E402  (the main project's)
    from companion.device import time_in_words, ring_line, ring_hint, within_hours, Device  # noqa: E402
    from companion.device import RING_PROMPTS, RING_TIMES, RING_AGAIN, RING_LOUDER, RING_WAIT  # noqa: E402
    from companion.device import ANSWER_WINDOW, WAKE_LATE, PRESENCE_SECONDS, MORNING_HOURS  # noqa: E402
    from companion.weather import clock_words  # noqa: E402
    now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's day no longer does what fixtures/day.json holds: record it again "
                  "(python3 tools/record_standard/record_day.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/day.json is what Standard's day does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/day.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
