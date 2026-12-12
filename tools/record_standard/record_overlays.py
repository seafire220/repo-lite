"""Record the pictures Standard shows over the character, for Lite's (core/src/lite/core/overlays.*) to be checked
against.

    python3 tools/record_standard/record_overlays.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/overlays.py draws each picture as on the device (captions, what it heard, hints, the microphone-off
sign, the weather's pictures and the clock), here with the DejaVu fonts Lite carries (third_party/dejavu), on Lite's
screen held either way (1024 by 600, and 600 by 1024). The pictures go to fixtures/overlays/ as PNGs, with
fixtures/overlays/index.json saying what each one is. With --check, nothing is written: it fails if MAIN draws any
picture differently now (compared pixel by pixel, so a newer Pillow's PNG encoder does not matter).
"""
import io
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
OUT = os.path.join(ROOT, "fixtures", "overlays")
FONTS = os.path.join(ROOT, "third_party", "dejavu")

SCREENS = [(1024, 600), (600, 1024)]
CAPTIONS = [
    ("short", "Good morning, Sam!", "normal"),
    ("long", "I was thinking about what you said yesterday, about the garden and the old apple tree by the fence. "
             "Shall we plan where the new beds go this weekend, before the rain comes back on Monday?", "normal"),
    ("word", "Supercalifragilisticexpialidociousnessly-wonderfully-marvellous, isn't it?", "normal"),
    ("large", "It's half past seven. Time to get up, sleepyhead!", "large"),
    ("accents", "Crème brûlée in Zürich, señor — “fine”, naïve café…", "normal"),
]
HEARD = [
    ("short", "What's the weather like today?"),
    ("long", "Can you remind me to take the bins out tonight, and then tell me the weather for tomorrow morning, "
             "and also whether I need an umbrella for the walk to the station at eight?"),
]
HINTS = [
    ("mute", "Microphone off"),
    ("long", "Keep holding to forget the Wi-Fi and the settings-page password"),
]
ICONS = ["clear", "clear-night", "fair", "fair-night", "partly", "partly-night", "cloud", "rain", "snow", "thunder", "fog"]
CLOCKS = [
    ("morning", "7:05", "am", "Wed 9 Dec", ["partly", 21]),
    ("evening", "19:45", "", "Sat 31 Jan", ["rain-night", -3]),
    ("plain", "12:00", "pm", "Mon 1 Jun", None),
]


def record(overlays):
    """Every picture: (name, PNG bytes, what it is)."""
    out = []
    for w, h in SCREENS:
        screen = (w, h)
        tag = "%dx%d" % (w, h)
        for name, text, size in CAPTIONS:
            pages, shares = overlays.caption_pages(text, screen, size)
            for i, png in enumerate(pages):
                out.append(("caption-%s-%s-%d.png" % (name, tag, i), png,
                            {"kind": "caption", "text": text, "size": size, "screen": screen, "page": i,
                             "pages": len(pages), "share": shares[i]}))
        for name, text in HEARD:
            out.append(("heard-%s-%s.png" % (name, tag), overlays.heard_png(text, screen),
                        {"kind": "heard", "text": text, "screen": screen}))
        for name, text in HINTS:
            out.append(("hint-%s-%s.png" % (name, tag), overlays.hint_png(text, screen),
                        {"kind": "hint", "text": text, "screen": screen}))
        out.append(("mic-off-%s.png" % tag, overlays.mic_off_png(screen), {"kind": "mic-off", "screen": screen}))
        for name, shown, suffix, date, glance in CLOCKS:
            out.append(("clock-%s-%s.png" % (name, tag),
                        overlays.clock_png(shown, suffix, date, tuple(glance) if glance else None, screen),
                        {"kind": "clock", "time": shown, "suffix": suffix, "date": date, "glance": glance, "screen": screen}))
    for kind in ICONS:
        for size in (39, 96):
            image = overlays.weather_icon(kind, size)
            data = io.BytesIO()
            image.save(data, "PNG")
            out.append(("icon-%s-%d.png" % (kind, size), data.getvalue(), {"kind": "icon", "icon": kind, "size": size}))
    return out


def pixels(png):
    from PIL import Image
    with Image.open(io.BytesIO(png)) as im:
        return im.size, im.convert("RGBA").tobytes()


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    from PIL import ImageFont
    import companion.overlays as overlays  # noqa: E402  (the main project's)

    def font(size, bold=True):   # Lite's copy of the fonts Standard finds on the device
        return ImageFont.truetype(os.path.join(FONTS, "DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"), size)

    overlays._font = font
    pictures = record(overlays)
    index = [dict(meta, file=name) for name, _, meta in pictures]
    if "--check" in argv:
        with open(os.path.join(OUT, "index.json"), encoding="utf-8") as f:
            kept = json.load(f)
        wrong = [] if json.loads(json.dumps(index)) == kept else ["index.json"]
        for name, png, _ in pictures:
            path = os.path.join(OUT, name)
            if not os.path.exists(path):
                wrong.append(name)
                continue
            with open(path, "rb") as f:
                if pixels(f.read()) != pixels(png):
                    wrong.append(name)
        if wrong:
            print("Standard's overlays no longer draw what fixtures/overlays/ holds (%s): record them again "
                  "(python3 tools/record_standard/record_overlays.py MAIN) and make Lite's follow" % ", ".join(wrong[:8]))
            return 1
        print("fixtures/overlays/ is what Standard's overlays draw (%d pictures)" % len(pictures))
        return 0
    os.makedirs(OUT, exist_ok=True)
    for old in os.listdir(OUT):
        if old.endswith(".png"):
            os.remove(os.path.join(OUT, old))
    for name, png, _ in pictures:
        with open(os.path.join(OUT, name), "wb") as f:
            f.write(png)
    with open(os.path.join(OUT, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote %d pictures to fixtures/overlays/" % len(pictures))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
