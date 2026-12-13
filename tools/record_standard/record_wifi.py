"""Record what Standard's Wi-Fi does with what it is given (its core/companion/network.py WiFi: the networks it lists
from a scan, what it says to a name and password before joining, its setup hotspot's name), for Lite's
(core/src/lite/core/wifi.*) to be checked against.

    python3 tools/record_standard/record_wifi.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Standard asks
NetworkManager (nmcli); here a stand-in answers in nmcli's own form, so only Standard's own rules are recorded. The
result goes to fixtures/wifi.json. With --check, nothing is written: it fails if MAIN does otherwise now.
"""
import asyncio
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "wifi.json")

SCANS = [
    [("Home", 70, "WPA2"), ("Cafe", 40, ""), ("Home", 85, "WPA2"), ("", 90, "WPA2"), ("Neighbour", 85, "WPA1 WPA2")],
    [("B", 50, "--"), ("A", 50, "WPA3"), ("C", 50, ""), ("A", 49, "")],
    [("Café ☕", 12, "WPA2"), ("x:y\\z", 99, "")],
    [],
]
JOINS = [("Home", "correct horse"), ("", "password1"), ("x" * 32, ""), ("x" * 33, "password1"), ("Home", "short"),
         ("Home", "1234567"), ("Home", "12345678"), ("Home", "p" * 63), ("Home", "p" * 64), ("é" * 32, "ü" * 8),
         ("é" * 33, ""), ("Home", "")]
SUFFIXES = ["2345", "0000", "ab12"]


def escape(field):
    return field.replace("\\", "\\\\").replace(":", "\\:")


def record(network):
    out = {"note": "Made by tools/record_standard/record_wifi.py from the main project; do not edit.",
           "scans": [], "joins": [], "hotspots": []}

    for scan in SCANS:
        listing = "\n".join("%s:%d:%s" % (escape(s), sig, sec) for s, sig, sec in scan)

        async def run(*args, timeout=40, listing=listing):
            return listing if "list" in args else ""

        found = asyncio.run(network.WiFi(run=run).networks())
        out["scans"].append({"scan": [{"ssid": s, "signal": sig, "secure": sec not in ("", "--")} for s, sig, sec in scan],
                             "networks": found})

    for ssid, password in JOINS:
        sent = []

        async def run(*args, timeout=40, sent=sent):
            sent.append(list(args))
            return ""

        try:
            asyncio.run(network.WiFi(run=run).join(ssid, password))
            out["joins"].append({"ssid": ssid, "password": password, "ok": True})
        except network.NetworkError as error:
            out["joins"].append({"ssid": ssid, "password": password, "ok": False, "why": str(error)})

    for suffix in SUFFIXES:
        async def run(*args, timeout=40):
            return ""

        wifi = network.WiFi(run=run)
        ssid, password = asyncio.run(wifi.start_hotspot(suffix))
        out["hotspots"].append({"suffix": suffix, "ssid": ssid, "password_digits": len(password),
                                "password_from": "".join(sorted(set("23456789")))})
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    import companion.network as network  # noqa: E402  (the main project's)
    now = json.loads(json.dumps(record(network)))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's Wi-Fi no longer does what fixtures/wifi.json holds: record it again "
                  "(python3 tools/record_standard/record_wifi.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/wifi.json is what Standard's Wi-Fi does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote fixtures/wifi.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
