"""Record what Standard's weather does, for Lite's (core/src/lite/core/weather.*) to be checked against.

    python3 tools/record_standard/record_weather.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. From its
core/companion/weather.py: names folded for matching (every town's in the list, and typed ones); each service's
conditions in the device's own names, words and pictures; a forecast from each service read into hours; the weather
summed up (now, the rest of today, tomorrow) at moments through two days, in both units; the sentence the character
is told and the line said aloud; each service's refusals in the device's words; time zones' main cities, units and
12-hour clocks (from Lite's copy of the zone tables, third_party/tzdata/, so both sides read the same); towns found
by what was typed; and the forecast kept and asked for again as time passes, keys are refused and the internet goes.
All in UTC. The result goes to fixtures/weather.json. With --check, nothing is written: it fails if the recording is
not what MAIN gives now.
"""
import asyncio
import hashlib
import json
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
FIXTURE = os.path.join(ROOT, "fixtures", "weather.json")
TABLES = (os.path.join(ROOT, "third_party", "tzdata", "zone1970.tab"), os.path.join(ROOT, "third_party", "tzdata", "zone.tab"))
PLACES = os.path.join(ROOT, "shared", "core", "companion", "data", "places.tsv.gz")

NOW = 1796626800          # Monday 7 December 2026, 07:00 UTC
HOUR = 3600


def openweather_docs(now, temps, ids, rain_from=None):
    """A current-weather reply and a five-day forecast in OpenWeather's own shape."""
    current = {"dt": now - 600, "weather": [{"id": ids[0], "icon": "01d"}], "main": {"temp": temps[0]},
               "rain": {"1h": 0.0}}
    entries = []
    for i in range(1, 30):
        t = now - (now % (3 * HOUR)) + 3 * HOUR * i
        e = {"dt": t, "main": {"temp": temps[i % len(temps)]},
             "weather": [{"id": ids[i % len(ids)], "icon": "10%s" % ("n" if (t // HOUR) % 24 < 6 else "d")}]}
        if rain_from is not None and i >= rain_from:
            e["rain"] = {"3h": 1.5 + (i % 3) * 0.4}
        entries.append(e)
    return current, {"list": entries}


def weatherapi_doc(now, temps, codes, rain_hours=()):
    """A forecast with its current weather, in WeatherAPI.com's own shape."""
    start = now - (now % 86400)
    days = []
    for d in range(2):
        hours = []
        for h in range(24):
            t = start + d * 86400 + h * HOUR
            hours.append({"time_epoch": t, "temp_c": temps[(d * 24 + h) % len(temps)],
                          "condition": {"code": codes[(d * 24 + h) % len(codes)]}, "is_day": 1 if 6 <= h < 19 else 0,
                          "precip_mm": 0.6 if (d * 24 + h) in rain_hours else 0.0})
        days.append({"hour": hours})
    return {"current": {"last_updated_epoch": now - 900, "temp_c": temps[0], "condition": {"code": codes[0]},
                        "is_day": 1, "precip_mm": 0.0},
            "forecast": {"forecastday": days}}


def record():
    out = {}
    # ----- folding names, for finding towns
    names = []
    import gzip
    with gzip.open(PLACES, "rt", encoding="utf-8") as f:
        for line in f:
            if line[0] in "#@":
                continue
            names.append(line.split("\t")[0])
    folded = [W.fold(n) for n in names]
    out["fold"] = {"count": len(names), "sha256": hashlib.sha256("\n".join(folded).encode()).hexdigest(),
                   "typed": {t: W.fold(t) for t in ["Perth", "  são  PAULO ", "Zürich", "Ålesund", "Straße", "Bhālki",
                                                     "Mu'tah", "Saint-Étienne", "Œuf", "ǝ", "İzmir", "Ørsta", "Ðakovo",
                                                     "Nghĩa Lộ", "Hà Nội", "x–y", "‘Ajlūn", "東京", "Москва", "ﬁne", "Ⅻ",
                                                     "１２３", "áb", ""]}}
    # ----- conditions
    codes = sorted(set(W.OPENWEATHER.values()) | set(W.WEATHERAPI.values()) | {"nonsense", "", "fog_day"})
    out["symbols"] = {c: list(W.symbol(c)) for c in codes + [c + "_day" for c in codes] + [c + "_night" for c in codes]}
    out["openweather"] = {"%d%s" % (i, n): W.openweather_symbol(i, "01" + n) for i in list(W.OPENWEATHER) + [299, 450, 699, 999, 0]
                          for n in ("d", "n")}
    out["weatherapi"] = {"%d/%d" % (c, d): W.weatherapi_symbol(c, d) for c in list(W.WEATHERAPI) + [1, 9999] for d in (0, 1)}
    # ----- forecasts read, summed up, said
    current, forecast = openweather_docs(NOW, [12.4, 9.0, 15.6, 18.2, 7.5, -3.6], [800, 801, 500, 802, 804, 600], rain_from=5)
    dry, dry_forecast = openweather_docs(NOW, [21.0, 24.5, 26.1, 19.9], [800, 800, 801, 800])
    api = weatherapi_doc(NOW, [5.0, 4.5, 6.1, 9.9, 12.2, 3.3, -1.5], [1000, 1003, 1183, 1006, 1063, 1195, 1213], rain_hours=range(14, 18))
    forecasts = {"openweather": W.parse_openweather(current, forecast, NOW),
                 "openweather-dry": W.parse_openweather(dry, dry_forecast, NOW),
                 "weatherapi": W.parse_weatherapi(api, NOW)}
    out["docs"] = {"openweather": [current, forecast], "openweather-dry": [dry, dry_forecast], "weatherapi": api}
    out["hours"] = forecasts
    sums = []
    for name, hours in forecasts.items():
        for k in range(0, 48, 3):
            t = NOW + k * HOUR + 17 * 60
            for units in ("celsius", "fahrenheit"):
                s = W.summary({"hours": hours, "place": "Perth"}, t, units)
                sums.append({"forecast": name, "t": t, "units": units, "summary": s, "described": W.describe(s),
                             "spoken": W.spoken(s)})
    out["summaries"] = sums
    # ----- refusals, in the device's words
    out["refused"] = [{"provider": p, "status": st, "body": b, "message": str(W._refused(p, st, b.encode())),
                       "key_refused": isinstance(W._refused(p, st, b.encode()), W.KeyRefused)}
                      for p in ("openweather", "weatherapi")
                      for st, b in ((401, ""), (403, '{"error":{"code":2008,"message":"x"}}'),
                                    (400, '{"error":{"code":1002}}'), (400, '{"error":{"code":2006}}'),
                                    (403, '{"error":{"code":2007}}'), (429, ""), (500, "oops"), (404, "not json"))]
    # ----- time zones
    W.zone_info.__defaults__ = (TABLES,)
    zones = ["Australia/Perth", "America/New_York", "Europe/London", "Asia/Kolkata", "America/Indiana/Indianapolis",
             "Pacific/Auckland", "Europe/Oslo", "Africa/Monrovia", "America/Nassau", "Asia/Tokyo", "UTC", "",
             "Nowhere/Land", "America/Argentina/Buenos_Aires", "Antarctica/Troll", "America/St_Johns"]
    out["zones"] = {z: {"info": W.zone_info(z), "units": W.guess_units(z), "twelve": W.guess_12_hour(z)} for z in zones}
    # ----- towns found by what was typed
    places = W.Places(PLACES)
    out["search"] = [{"q": q, "zone": z, "found": places.search(q, z)}
                     for q, z in [("perth", "Australia/Perth"), ("perth", "Europe/London"), ("Perth, Scotland", ""),
                                  ("perth, au", ""), ("sao", "America/Sao_Paulo"), ("São Paulo", ""), ("zur", "Europe/Zurich"),
                                  ("springfield", "America/Chicago"), ("springfield, illinois", ""), ("x", ""),
                                  ("hanoi", ""), ("ha noi", "Asia/Ho_Chi_Minh"), ("new", "America/New_York"),
                                  ("saint-etienne", ""), ("london, ca", ""), ("", ""), ("  syd  ", "Australia/Sydney")]]
    out["countries"] = len(places.countries)
    # ----- the forecast kept and asked for again
    out["flow"] = flow(out["docs"])
    return out


def flow(docs):
    """Settings changing, keys refused, the internet going, and time passing: what the Weather says at each step,
    and what it asked for."""
    folder = tempfile.mkdtemp()
    keys = {}
    answers = []          # what the services answer next: (status, body) for each ask
    asked = []

    async def fetch(url, headers):
        shown = url
        for k in keys.values():
            if k:
                shown = shown.replace(k, "KEY")
        asked.append(shown)
        if not answers:
            raise OSError("no connection")
        status, body = answers.pop(0)
        if status == "down":
            raise OSError("no connection")
        return status, {}, body.encode() if isinstance(body, str) else json.dumps(body).encode()

    weather = W.Weather(folder, fetch=fetch, places=W.Places(PLACES), secret=lambda name: keys.get(name, ""))
    zone = "Australia/Perth"
    perth = {"name": "Perth", "label": "Perth, Western Australia, Australia", "latitude": -31.95224, "longitude": 115.8614}
    ow, owf = docs["openweather"]
    steps = []

    def look(what, settings, t, refresh=False, answer=()):
        answers[:] = list(answer)
        before = len(asked)
        got = asyncio.run(weather.refresh(settings, zone, t)) if refresh else None
        steps.append({"step": what, "settings": settings, "keys": dict(keys), "t": t, "refreshed": refresh,
                      "answers": list(answer), "asked": asked[before:],
                      "got": bool(got), "on": weather.on(settings), "place": weather.place(settings, zone),
                      "units": weather.units(settings, zone), "due": weather.due(settings, zone, t),
                      "cached": bool(weather.cached(settings, zone, t)), "problem": weather.problem(settings, zone),
                      "now": weather.now(settings, zone, t)})

    none = {"weather": {"provider": "", "place": {}, "units": "auto"}}
    ow_town = {"weather": {"provider": "openweather", "place": {}, "units": "auto"}}
    ow_perth = {"weather": {"provider": "openweather", "place": perth, "units": "celsius"}}
    api_perth = {"weather": {"provider": "weatherapi", "place": perth, "units": "fahrenheit"}}
    look("nothing chosen", none, NOW)
    look("a service but no key", ow_town, NOW, refresh=True)
    keys["openweather"] = "ow-key-not-real-1234"
    look("the time zone's city", ow_town, NOW, refresh=True, answer=[(200, ow), (200, owf)])
    look("asked again too soon: kept", ow_town, NOW + 600, refresh=True)
    look("their own town: asked again", ow_perth, NOW + 700, refresh=True, answer=[(200, ow), (200, owf)])
    look("half an hour on", ow_perth, NOW + 700 + 1800, refresh=True, answer=[(401, '{"cod":401}')])
    look("refused: not again for an hour", ow_perth, NOW + 700 + 1800 + 1200, refresh=True)
    keys["openweather"] = "ow-key-new-5678"
    look("a new key is tried at once", ow_perth, NOW + 700 + 1800 + 1300, refresh=True, answer=[(200, ow), (200, owf)])
    look("the internet goes", ow_perth, NOW + 700 + 1800 + 1300 + 1900, refresh=True, answer=[("down", "")])
    look("still kept, ten minutes on", ow_perth, NOW + 700 + 1800 + 1300 + 1900 + 300, refresh=True)
    look("six hours without", ow_perth, NOW + 700 + 1800 + 1300 + 6 * 3600 + 10, refresh=False)
    look("something unexpected", ow_perth, NOW + 8 * 3600, refresh=True, answer=[(200, ow), (200, "not json")])
    look("no temperatures", ow_perth, NOW + 8 * 3600 + 700, refresh=True,
         answer=[(200, {"dt": NOW, "weather": [], "main": {}}), (200, {"list": []})])
    keys["weatherapi"] = "wa-key-not-real-9999"
    look("the other service", api_perth, NOW + 9 * 3600, refresh=True, answer=[(200, docs["weatherapi"])])
    look("used up this month", api_perth, NOW + 9 * 3600 + 1900, refresh=True,
         answer=[(403, '{"error":{"code":2007,"message":"quota"}}')])
    return {"steps": steps, "zone": zone}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    os.environ["TZ"] = "UTC"
    time.tzset()
    sys.path.insert(0, os.path.join(os.path.abspath(argv[1]), "core"))
    global W
    from companion import weather as W  # noqa: E402  (the main project's)
    W._version = lambda: "lite-recording"
    now = json.loads(json.dumps(record()))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's weather no longer does what fixtures/weather.json holds: record it again "
                  "(python3 tools/record_standard/record_weather.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/weather.json is what Standard's weather does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/weather.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
