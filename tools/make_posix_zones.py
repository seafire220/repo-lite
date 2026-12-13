"""Write core/src/lite/core/posix_zones.inc: each time zone in Lite's tables (third_party/tzdata's zone1970.tab and
zone.tab), with the rule its TZif file ends with (RFC 8536's footer: a POSIX TZ string, such as
"AEST-10AEDT,M10.1.0,M4.1.0/3"), for the board's C library, which knows the time zone only from such a string: on a
computer the system's own tables answer.

    python3 tools/make_posix_zones.py [--check]

The rules come from this computer's tzdata (/usr/share/zoneinfo), which must be the release the tables are from
(third_party/tzdata/PINNED.md). tzdata is in the public domain. With --check, nothing is written: it fails if the
table is not what this tzdata gives, or, from another tzdata release, if a zone in the tables has no rule.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
TABLES = [os.path.join(ROOT, "third_party", "tzdata", name) for name in ("zone1970.tab", "zone.tab")]
PINNED = os.path.join(ROOT, "third_party", "tzdata", "PINNED.md")
OUT = os.path.join(ROOT, "core", "src", "lite", "core", "posix_zones.inc")
ZONEINFO = "/usr/share/zoneinfo"


def zones():
    names = set()
    for path in TABLES:
        with open(path, encoding="utf-8") as f:
            for line in f:
                if line.startswith("#") or not line.strip():
                    continue
                fields = line.rstrip("\n").split("\t")
                if len(fields) >= 3:
                    names.add(fields[2])
    return sorted(names)


def release(text):
    m = re.search(r"tzdata (\d{4}[a-z])", text)
    return m.group(1) if m else ""


def system_release():
    try:
        with open(os.path.join(ZONEINFO, "tzdata.zi"), encoding="utf-8") as f:
            return release("tzdata " + f.readline().replace("# version", "").strip())
    except OSError:
        return ""


def footer(zone):
    """The POSIX rule at the end of a TZif file (version 2 or later), or None."""
    with open(os.path.join(ZONEINFO, zone), "rb") as f:
        data = f.read()
    if not data.startswith(b"TZif") or data[4:5] not in (b"2", b"3", b"4"):
        return None
    end = data.rstrip(b"\n")
    rule = end[end.rfind(b"\n") + 1:].decode("ascii")
    return rule or None


def render(rows, version):
    lines = ["// Made by tools/make_posix_zones.py from tzdata %s (public domain): each time zone in Lite's tables" % version,
             "// (third_party/tzdata), with the POSIX rule its TZif file ends with, for the board's C library. Do not edit.",
             "// Sorted by name."]
    for zone, rule in rows:
        lines.append('    {"%s", "%s"},' % (zone, rule))
    return "\n".join(lines) + "\n"


def made_here(pinned):
    rows = []
    for zone in zones():
        rule = footer(zone)
        if not rule:
            raise SystemExit("no rule for %s in %s" % (zone, ZONEINFO))
        rows.append((zone, rule))
    return render(rows, pinned)


def main(argv):
    with open(PINNED, encoding="utf-8") as f:
        pinned = release(f.read())
    here = system_release()
    if "--check" in argv:
        with open(OUT, encoding="utf-8") as f:
            kept = f.read()
        if here == pinned:
            if kept != made_here(pinned):
                print("posix_zones.inc is not what tzdata %s gives: run tools/make_posix_zones.py" % pinned)
                return 1
            print("posix_zones.inc is what tzdata %s gives" % pinned)
            return 0
        listed = set(re.findall(r'^    \{"([^"]+)", "', kept, re.M))
        missing = [z for z in zones() if z not in listed]
        if missing or "from tzdata %s " % pinned not in kept:
            print("posix_zones.inc does not cover the tables (tzdata %s): %s" % (pinned, ", ".join(missing[:10]) or "made from another release"))
            return 1
        print("posix_zones.inc covers every zone in the tables (this computer has tzdata %s, not %s: its rules were not compared)"
              % (here or "none", pinned))
        return 0
    if here != pinned:
        print("this computer has tzdata %s; the tables are from %s: make it where the two match" % (here or "none", pinned))
        return 1
    text = made_here(pinned)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print("wrote %s (%d zones)" % (os.path.relpath(OUT), text.count('\n    {"')))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
