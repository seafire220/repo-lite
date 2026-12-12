# The time zone tables, as Lite uses them

`zone1970.tab` and `zone.tab` from the IANA time zone database (tzdata 2026e, as Ubuntu 24.04's `tzdata` package
2026e-0ubuntu0.24.04.1 installs them in `/usr/share/zoneinfo/`; the same files are in IANA's release,
https://www.iana.org/time-zones). Public domain (each file says so). Unchanged:

| File | SHA-256 |
|---|---|
| `zone1970.tab` | `5f23781702bf51408ff1581daa109ab3b9257fb433b1554e579d92172892c0cf` |
| `zone.tab` | `e2e8e31c4e10f44576c79345e76060591dbb3eef6ce14e006afc8a373caa9593` |

Standard reads them from the system (its `core/companion/weather.py`, `zone_info`): each time zone's main city and
where it is, and its countries, for the weather's place until the owner chooses theirs, its units (Fahrenheit in a
few countries) and the clock's 12 or 24 hours. The board has no system tables, so Lite keeps these copies: built into
the firmware, and read by the tests and `lite-host` here. Standard's recording for Lite
(`tools/record_standard/record_weather.py`) reads these same copies, so both sides use the same tables.

To refresh: copy the two files from a newer tzdata, update the checksums above, record Standard again
(`tools/record_standard/record_weather.py`), and run the tests (`tests/test_weather.cpp`).
