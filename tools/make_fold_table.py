"""Write core/src/lite/core/fold_table.inc: how Standard folds each character of a name for matching (its
weather.py's fold: NFKD, casefolded, combining marks dropped, anything not a letter or digit a space), for the
characters town names and typed searches hold beyond plain ASCII: Latin with every accent, Greek, Cyrillic, the
general punctuation, letter-like symbols and Roman numerals, ligatures, full-width forms. Each entry is a character
and what it becomes (nothing, a space, or letters). A character not listed is kept as it is (a letter of another
script: Python keeps those too). The board has no Unicode tables; this is the part of them the names need.

And core/src/lite/core/wake_table.inc: what Standard's wake word makes of each character of the words it listens
for (its wakeword.py's clean: NFKD, combining marks dropped, upper case, anything but A to Z and the apostrophe a
space), for the same characters and the combining marks, the mathematical letters and the enclosed ones (names
copied from a character card may be written in them). A character not listed becomes a space.

    python3 tools/make_fold_table.py [--check]

Checked against Standard's fold, and its wake word's clean, on every town in the list and on typed names
(tests/test_weather.cpp, fixtures/weather.json; tests/test_wakeword.cpp, fixtures/wakeword.json).
"""
import os
import re
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "core", "src", "lite", "core", "fold_table.inc")
WAKE_OUT = os.path.join(HERE, "..", "core", "src", "lite", "core", "wake_table.inc")
RANGES = [(0x00A0, 0x036F), (0x0370, 0x052F), (0x1D00, 0x1DFF), (0x1E00, 0x1FFF), (0x2000, 0x218F),
          (0x2460, 0x24FF), (0x2C60, 0x2C7F), (0x3000, 0x303F), (0xA720, 0xA7FF), (0xFB00, 0xFB4F),
          (0xFE00, 0xFE6F), (0xFF00, 0xFFEF)]
# The wake word's: the same, the combining marks' own blocks, the mathematical letters, the enclosed letters.
WAKE_RANGES = RANGES + [(0x0080, 0x009F), (0x0483, 0x0489), (0x0591, 0x05C7), (0x0610, 0x061A), (0x064B, 0x065F),
                        (0x1AB0, 0x1AFF), (0x20D0, 0x20FF), (0x2190, 0x245F), (0x2C00, 0x2C5F), (0x2D00, 0x2DFF),
                        (0x1D400, 0x1D7FF), (0x1F100, 0x1F1FF)]


def fold(text):
    """Standard's own (core/companion/weather.py)."""
    text = unicodedata.normalize("NFKD", str(text or "")).casefold()
    return "".join(c if c.isalnum() else " " for c in text if not unicodedata.combining(c))


def table():
    rows = []
    for start, end in RANGES:
        for cp in range(start, end + 1):
            c = chr(cp)
            if unicodedata.category(c) == "Cn":
                continue
            f = fold(c)
            if f != c:
                rows.append((cp, f))
    return rows


# The Unicode Character Database's notice, which goes with what is made from it (docs/05-licences.md has it too).
UNICODE_NOTICE = """UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright \u00a9 1991-2023 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY
DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

Permission is hereby granted, free of charge, to any person obtaining a
copy of data files and any associated documentation (the "Data Files") or
software and any associated documentation (the "Software") to deal in the
Data Files or Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, and/or sell
copies of the Data Files or Software, and to permit persons to whom the
Data Files or Software are furnished to do so, provided that either (a)
this copyright and permission notice appear with all copies of the Data
Files or Software, or (b) this copyright and permission notice appear in
associated Documentation.

THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
THIRD PARTY RIGHTS.

IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
FILES OR SOFTWARE.

Except as contained in this notice, the name of a copyright holder shall
not be used in advertising or otherwise to promote the sale, use or other
dealings in these Data Files or Software without prior written
authorization of the copyright holder."""


def clean(text):
    """Standard's own (core/companion/wakeword.py)."""
    text = unicodedata.normalize("NFKD", text or "")
    text = "".join(c for c in text if not unicodedata.combining(c)).upper()
    text = re.sub(r"[^A-Z' ]+", " ", text)
    return " ".join(text.split())


def wake_piece(c):
    """What clean makes of one character before the spaces are run together: clean works a character at a time
    (NFKD only decomposes, and the marks it might reorder are dropped; upper case is a character's own)."""
    text = unicodedata.normalize("NFKD", c)
    text = "".join(x for x in text if not unicodedata.combining(x)).upper()
    return re.sub(r"[^A-Z' ]+", " ", text)


def wake_table():
    rows = {}
    for start, end in sorted(set(WAKE_RANGES)):
        for cp in range(start, end + 1):
            c = chr(cp)
            if unicodedata.category(c) == "Cn":
                continue
            piece = wake_piece(c)
            if piece != " ":
                rows[cp] = piece
    return sorted(rows.items())


def render_wake(rows):
    lines = ["// Made by tools/make_fold_table.py from Python %s's Unicode data (%s); do not edit." %
             (".".join(map(str, sys.version_info[:2])), unicodedata.unidata_version),
             "// Made from the Unicode Character Database, whose notice is in fold_table.inc and docs/05-licences.md.",
             "//",
             "// Each character beyond ASCII that Standard's wake word keeps something of, and what (\"\" for nothing:",
             "// a combining mark); any other becomes a space.",
             "struct WakeEntry {", "    char32_t from;", "    const char* to;", "};",
             "constexpr WakeEntry kWakeTable[] = {"]
    for cp, piece in rows:
        assert all(ch in "ABCDEFGHIJKLMNOPQRSTUVWXYZ' " for ch in piece)
        lines.append("    {0x%04X, \"%s\"}," % (cp, piece))
    lines.append("};")
    return "\n".join(lines) + "\n"


def render(rows):
    lines = ["// Made by tools/make_fold_table.py from Python %s's Unicode data (%s); do not edit." %
             (".".join(map(str, sys.version_info[:2])), unicodedata.unidata_version),
             "// Made from the Unicode Character Database, whose notice follows.", "//"]
    lines += [("// " + line).rstrip() for line in UNICODE_NOTICE.split("\n")]
    lines += ["//",
             "// Each character, and what Standard's fold makes of it (UTF-8; \"\" for nothing).",
             "struct FoldEntry {", "    char32_t from;", "    const char* to;", "};",
             "constexpr FoldEntry kFoldTable[] = {"]
    for cp, f in rows:
        text = "".join(ch if 32 <= ord(ch) < 127 and ch not in '"\\' else "".join("\\x%02x" % b for b in ch.encode()) for ch in f)
        # A hex escape may swallow the letters after it: close and reopen the literal after each one.
        text = text.replace("\\x", "\"\"\\x").replace("\"\"\\x", "\\x", 1) if "\\x" in text else text
        lines.append("    {0x%04X, \"%s\"}," % (cp, text))
    lines.append("};")
    return "\n".join(lines) + "\n"


def main(argv):
    made = [(OUT, render(table())), (WAKE_OUT, render_wake(wake_table()))]
    if "--check" in argv:
        for path, text in made:
            with open(path, encoding="utf-8") as f:
                if f.read() != text:
                    print("%s is not what this Python makes: run tools/make_fold_table.py" % os.path.relpath(path))
                    return 1
        print("fold_table.inc and wake_table.inc are up to date")
        return 0
    for path, text in made:
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        print("wrote %s (%d characters)" % (os.path.relpath(path), text.count("\n    {")))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
