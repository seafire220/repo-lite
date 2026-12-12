"""Write core/src/lite/core/fold_table.inc: how Standard folds each character of a name for matching (its
weather.py's fold: NFKD, casefolded, combining marks dropped, anything not a letter or digit a space), for the
characters town names and typed searches hold beyond plain ASCII: Latin with every accent, Greek, Cyrillic, the
general punctuation, letter-like symbols and Roman numerals, ligatures, full-width forms. Each entry is a character
and what it becomes (nothing, a space, or letters). A character not listed is kept as it is (a letter of another
script: Python keeps those too). The board has no Unicode tables; this is the part of them the names need.

    python3 tools/make_fold_table.py [--check]

Checked against Standard's fold on every town in the list and on typed names (tests/test_weather.cpp,
fixtures/weather.json).
"""
import os
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "core", "src", "lite", "core", "fold_table.inc")
RANGES = [(0x00A0, 0x036F), (0x0370, 0x052F), (0x1D00, 0x1DFF), (0x1E00, 0x1FFF), (0x2000, 0x218F),
          (0x2460, 0x24FF), (0x2C60, 0x2C7F), (0x3000, 0x303F), (0xA720, 0xA7FF), (0xFB00, 0xFB4F),
          (0xFE00, 0xFE6F), (0xFF00, 0xFFEF)]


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
    text = render(table())
    if "--check" in argv:
        with open(OUT, encoding="utf-8") as f:
            if f.read() != text:
                print("core/src/lite/core/fold_table.inc is not what this Python makes: run tools/make_fold_table.py")
                return 1
        print("fold_table.inc is up to date")
        return 0
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print("wrote %s (%d characters)" % (os.path.relpath(OUT), len(table())))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
