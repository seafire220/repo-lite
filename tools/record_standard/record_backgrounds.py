"""Record the background pictures Standard draws in code, for Lite to show (it has no drawing code of Standard's
size to make them on the chip): its soft gradients, skies, a room, and the festive pictures for special days.

    python3 tools/record_standard/record_backgrounds.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its
core/companion/backgrounds.py draws each built-in picture (draw_builtin, with its own fixed random numbers, at its
size, 1080 by 1920) and keeps it as a JPEG of quality 90, as Standard keeps them on its card; the same here, into
card/backgrounds/, which goes on Lite's microSD card. With --check, nothing is written: it fails if MAIN draws any
picture differently now (compared pixel by pixel after decoding, within what JPEG's own rounding can change).
"""
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "card", "backgrounds")


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    import numpy as np
    from PIL import Image
    import companion.backgrounds as backgrounds  # noqa: E402  (the main project's)

    names = list(backgrounds.BUILTIN) + list(backgrounds.FESTIVE)
    if "--check" in argv:
        wrong = []
        for name in names:
            path = os.path.join(OUT, name + ".jpg")
            if not os.path.exists(path):
                wrong.append(name)
                continue
            drawn = np.asarray(backgrounds.draw_builtin(name).convert("RGB"), dtype=np.int16)
            with Image.open(path) as im:
                kept = np.asarray(im.convert("RGB"), dtype=np.int16)
            if kept.shape != drawn.shape or np.abs(kept - drawn).mean() > 2.0:
                wrong.append(name)
        if wrong:
            print("Standard draws these backgrounds differently now (%s): record them again "
                  "(python3 tools/record_standard/record_backgrounds.py MAIN)" % ", ".join(wrong))
            return 1
        print("card/backgrounds/ is what Standard draws (%d pictures)" % len(names))
        return 0
    os.makedirs(OUT, exist_ok=True)
    total = 0
    for name in names:
        out = io.BytesIO()
        backgrounds.draw_builtin(name).save(out, "JPEG", quality=90, optimize=True)   # as Standard keeps them
        with open(os.path.join(OUT, name + ".jpg"), "wb") as f:
            f.write(out.getvalue())
        total += len(out.getvalue())
    print("wrote %d pictures to card/backgrounds/ (%.1f MB)" % (len(names), total / 1e6))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
