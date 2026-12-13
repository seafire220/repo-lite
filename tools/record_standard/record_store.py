"""Record what Standard's settings store says to changes, for Lite's (core/src/lite/core/settings.*) to be checked
against.

    python3 tools/record_standard/record_store.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/store.py is given changes one after another (good ones and ones it refuses), in a fresh folder:
each change's verdict (its words when refused), and the groups it changed as they then are; then keys set, refused,
shown only as set or not, and taken out of text. Lite has fewer settings than Standard (no 3D avatars:
"character_format" is Standard's alone), so only what both have is recorded. The result goes to fixtures/store.json.
With --check, nothing is written: it fails if the recording is not what MAIN's store gives now.
"""
import json
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "store.json")

CHANGES = [
    {"volume": 0.5},
    {"llm": {"provider": "groq", "model": "llama-3.3-70b"}},
    {"llm": {"temperature": 0.6}},
    {"nonsense": 1},
    {"zz": 1, "aa": 2},
    {"llm": "groq"},
    {"speak_first": {"on": "yes"}},
    {"speak_first": {"on": True, "after_hours": 0.25}},
    {"speak_first": {"after_hours": 4, "quiet_from": 21, "quiet_to": 7}},
    {"speak_first": {"quiet_to": 24}},
    {"speak_first": {"quiet_from": True}},
    {"captions": {"on": 1}},
    {"captions": {"on": True, "size": "huge"}},
    {"captions": {"size": "large"}},
    {"screen": {"sleep_from": 25}},
    {"screen": {"brightness": 5}},
    {"screen": {"how": "dim", "brightness": 40, "sleep": True}},
    {"touch": {"rotation": 45}},
    {"touch": {"rotation": 90, "reaction_cooldown": 4}},
    {"touch": {"rotation": 180, "auto_hide": 10}},
    {"background": {"choice": "Sunset!"}},
    {"background": {"choice": "my_photo_1", "dim": 0.9}},
    {"background": {"choice": "my_photo_1", "dim": 0.4, "every": 0}},
    {"background": {"every": 30}},
    {"weather": {"units": "kelvin"}},
    {"weather": {"provider": "darksky"}},
    {"weather": {"provider": "openweather", "units": "celsius"}},
    {"weather": {"place": {"name": "Brisbane", "label": "Brisbane, Australia", "latitude": -27.47, "longitude": 153.03}}},
    {"weather": {"place": {"name": "Nowhere", "label": "x", "latitude": 95, "longitude": 0}}},
    {"weather": {"place": {"name": "Bad\nname", "label": "x", "latitude": 1, "longitude": 1}}},
    {"weather": {"place": {}}},
    {"clock": {"show": "sometimes"}},
    {"clock": {"show": "idle", "hours": "24"}},
    {"wake_word": {"phrase": "hey mika2"}},
    {"wake_word": {"phrase": "hey Mika-chan's"}},
    {"wake_word": {"phrase": "a very long wake phrase that goes on and on"}},
    {"wake_word": {"sensitivity": "extreme"}},
    {"owner": {"name": "Sam"}},
    {"owner": {"name": "S" * 41}},
    {"owner": {"birthday": "02-29"}},
    {"owner": {"birthday": "1990-02-30"}},
    {"owner": {"birthday": "1985-06-15"}},
    {"owner": {"birthday": "13-01"}},
    {"owner": {"birthday": ""}},
    {"alarms": {"wake_ups": [{"time": "07:30", "label": "work", "id": "abc1"}]}},
    {"alarms": {"wake_ups": [{"time": "24:00", "id": "x1"}]}},
    {"alarms": {"wake_ups": [{"time": "06:15", "days": [0, 1, 1], "id": "x2"}]}},
    {"alarms": {"wake_ups": [{"time": "06:15", "days": [7], "id": "x3"}]}},
    {"alarms": {"wake_ups": [{"time": "06:15", "days": [], "id": "x4"}]}},
    {"alarms": {"wake_ups": [{"time": "06:15", "on": "yes", "id": "x5"}]}},
    {"alarms": {"wake_ups": [{"time": "06:15", "id": "Bad!"}]}},
    {"alarms": {"wake_ups": [{"time": "06:15", "days": [5, 6], "label": "weekend", "on": False, "id": "we1"}]}},
    {"alarms": {"wake_ups": [{"time": "6:15", "id": "x6"}]}},
    {"alarms": {"wake_ups": "07:00"}},
    {"alarms": {"repeat": False}},
    {"special_days": {"dates": [{"date": "12-25", "what": "Christmas"}]}},
    {"special_days": {"dates": [{"date": "2026-12-31", "what": "Party", "once": True}]}},
    {"special_days": {"dates": [{"date": "12-31", "what": "Party", "once": True}]}},
    {"special_days": {"dates": [{"date": "12-32", "what": "Nothing"}]}},
    {"special_days": {"dates": [{"date": "01-01", "what": "   "}]}},
    {"special_days": {"dates": [{"date": "01-01"}]}},
    {"special_days": {"dates": [{"date": "1850-01-01", "what": "Old"}]}},
    {"special_days": {"on": False, "holidays": "no"}},
    {"family_safe": {"on": True}},
    {"microphone": {"muted": True}},
    {"listening": {"mode": "push", "end_silence": 1.2}},
    {"conversation": {"history_turns": 20}},
    {"active_character": "test-character"},
    {"live": {"camera": True}},
    {"live": {"camera": "yes"}},
    {"live": {"mirror": False, "flip": True}},
    {"live": {"flip": None}},
    {"live": {"app": "ifm", "app_address": "192.168.1.40"}},
    {"live": {"app": "zoom"}},
    {"live": {"app_address": 5}},
    {"live": {"app_address": "x" * 65}},
    {"live": {"app_address": "ü" * 64}},
    {"tts": {"speed": 1.2}},
    {"tts": {"provider": "elevenlabs", "voice": "Rachel"}},
    {"tts": {"provider": "local", "voice": ""}},
]

KEYS = [("openai", "sk-test-not-real-0123456789"), ("groq", "  gsk_test_not_real_abcdef  "), ("nope", "x"),
        ("anthropic", "bad\nkey"), ("anthropic", "k" * 501), ("search", "tvly-test-not-real"), ("groq", "")]


def record():
    folder = tempfile.mkdtemp(prefix="store-")
    try:
        store = Store(folder)
        changes = []
        for change in CHANGES:
            try:
                merged = store.update_settings(json.loads(json.dumps(change)))
                result = {"ok": True, "groups": {k: merged[k] for k in change}}
            except ValueError as error:
                result = {"ok": False, "why": str(error)}
            changes.append([change, result])
        keys = []
        for name, value in KEYS:
            try:
                store.set_secret(name, value)
                keys.append([name, value, "kept"])
            except ValueError as error:
                keys.append([name, value, str(error)])
        status = store.secret_status()
        text = "Error with key sk-test-not-real-0123456789 and tvly-test-not-real, not gsk_test_not_real_abcdef."
        return {"note": "Made by tools/record_standard/record_store.py from the main project; do not edit.",
                "changes": changes, "keys": keys, "status": status, "redacted": [text, redact(text, store)]}
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global Store, redact
    from companion.store import Store, redact  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's settings store no longer does what fixtures/store.json holds: record it again "
                  "(python3 tools/record_standard/record_store.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/store.json is what Standard's settings store does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/store.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
