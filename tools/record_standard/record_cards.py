"""Record the messages Standard shows on its screen in place of the character (its core/companion/screen.py: the
welcome card, the Wi-Fi setup card, a message), for Lite's (core/src/lite/core/cards.*) to be checked against.

    python3 tools/record_standard/record_cards.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Recorded: what each
card says (title, lines, the QR code's text); each card drawn by Standard's card_png, with the DejaVu Sans Lite carries
(third_party/dejavu), at Standard's size (720 by 1280) and on Lite's screen held upright (600 by 1024); and the QR
codes module by module, read off the pictures Standard's qr_code makes (the Python qrcode package's choice of mask
included). Needs Pillow and qrcode. The pictures go to fixtures/cards/ as PNGs, with fixtures/cards/index.json. With
--check, nothing is written: it fails if MAIN says or draws anything differently now (pictures compared pixel by pixel).
"""
import io
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
OUT = os.path.join(ROOT, "fixtures", "cards")
FONT = os.path.join(ROOT, "third_party", "dejavu", "DejaVuSans.ttf")

SIZES = [(720, 1280), (600, 1024)]
ADDRESS = "192.168.1.20"
HOTSPOT = ("Companion-1A2B", "23456789")
MESSAGE = ("Joining Wi-Fi", "Connecting to Home Network 5G…")
QR_TEXTS = ["http://192.168.1.20", "http://10.42.0.1", "http://192.168.100.200",
            "WIFI:T:WPA;S:Companion-1A2B;P:23456789;;", "WIFI:T:WPA;S:Companion-0000;P:98765432;;",
            "WIFI:T:WPA;S:My\\;Home\\:Net;P:pass\\,word\\\\1;;", "http://lite.local:8080/setup?step=2"]


def said(screen):
    """What each card says, as Standard's functions give it to card_png."""
    got = []
    real = screen.card_png

    def capture(title, lines, size=screen.SIZE, qr=None):
        got.append({"title": title, "lines": list(lines), "qr": qr or ""})
        return b""

    screen.card_png = capture
    try:
        screen.setup_card()
        screen.setup_card(ADDRESS)
        screen.hotspot_card(*HOTSPOT)
        screen.message_card(*MESSAGE)
    finally:
        screen.card_png = real
    names = ["setup", "setup-address", "hotspot", "message"]
    return [dict(card, name=name) for name, card in zip(names, got)]


def modules(screen, text):
    """The QR code's modules, from Standard's picture of it (8 pixels a module, 2 modules of quiet zone)."""
    from PIL import Image
    image = screen.qr_code(text)
    n = image.size[0] // 8 - 4
    grey = image.convert("L")
    return ["".join("1" if grey.getpixel(((x + 2) * 8 + 4, (y + 2) * 8 + 4)) < 128 else "0" for x in range(n)) for y in range(n)]


def record(screen):
    cards = said(screen)
    pictures = []
    for card in cards:
        lines = card["lines"]
        if card["name"] == "hotspot":   # Lite has no USB network yet: its card leaves that line out
            lines = [l for l in lines if "USB-C" not in l]
        for w, h in SIZES:
            png = screen.card_png(card["title"], lines, size=(w, h), qr=card["qr"] or None)
            pictures.append(("%s-%dx%d.png" % (card["name"], w, h), png,
                             {"card": card["name"], "screen": [w, h], "lines": lines}))
    qr = [{"text": t, "modules": modules(screen, t)} for t in QR_TEXTS]
    return cards, pictures, qr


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
    import companion.screen as screen  # noqa: E402  (the main project's)

    screen._font = lambda size: ImageFont.truetype(FONT, size)   # Lite's copy of the font Standard finds on the device
    cards, pictures, qr = record(screen)
    index = {"note": "Made by tools/record_standard/record_cards.py from the main project; do not edit.",
             "cards": cards, "pictures": [dict(meta, file=name) for name, _, meta in pictures], "qr": qr}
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
            print("Standard's screen cards are no longer what fixtures/cards/ holds (%s): record them again "
                  "(python3 tools/record_standard/record_cards.py MAIN) and make Lite's follow" % ", ".join(wrong[:8]))
            return 1
        print("fixtures/cards/ is what Standard's screen cards say and draw (%d pictures)" % len(pictures))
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
    print("wrote %d pictures and %d QR codes to fixtures/cards/" % (len(pictures), len(qr)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
