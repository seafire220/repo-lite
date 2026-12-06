# Lite: the AI character device on an ESP32-P4 touch screen

The budget tier of the AI character desk device. The Standard tier, a Raspberry Pi or a TV box running Linux,
lives in the main project, [seafire220/repo](https://github.com/seafire220/repo). Lite runs on one ready-made
board: an ESP32-P4 microcontroller with a 7-inch touch screen, two microphones, a speaker connection and Wi-Fi
built in.

**The aim:** the same character, on cheaper hardware. A live 2D puppet driven by the same animation director as
Standard (moods, gestures, listening nods, lip sync, idle life), the same conversation with the buyer's own AI
keys, the same memory, and the same character files from Character Studio.

**Status:** planned; nothing built yet. The plan: [`docs/01-plan.md`](docs/01-plan.md). Decisions:
[`docs/decisions.md`](docs/decisions.md). The research handoff it started from:
[`docs/handoff-2026-11-28-esp32p4.md`](docs/handoff-2026-11-28-esp32p4.md).

## What lives where

| Here (seafire220/repo-lite) | In the main project (seafire220/repo) |
|---|---|
| The Lite firmware (C++ on ESP-IDF): the puppet renderer, the animation director and conversation core rewritten for the chip, the board's screen, touch, sound and Wi-Fi | Character Studio, which makes characters for both tiers, Lite's puppet file (`visual/lite.lpup`) included |
| Its tests, its builds, and the page that flashes a board from a browser | The character file format (`.char`), the animation library, and the original animation director (Rust) that Lite's is checked against |
| `shared/`: a copy of the files Lite takes from the main project, with the commit they came from | The update signing key setup and the release desk (which will gain a Lite channel) |

## Shared files

`shared/` holds copies of the main project's files that Lite uses (the list is in `tools/sync_shared.py`), and
`shared/SOURCE` the commit they came from. **Never edit them here.** Change them in the main project, then copy
them again:

```bash
python3 tools/sync_shared.py PATH/TO/seafire220/repo
```

On every push, the **Shared files** check fails if `shared/` is not exactly that commit's files, and notes (without
failing) which of them the main project has changed since.
