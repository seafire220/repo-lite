# Lite: the AI character device on an ESP32-P4 touch screen

The budget tier of the AI character desk device. The Standard tier, a Raspberry Pi or a TV box running Linux,
lives in the main project, [seafire220/repo](https://github.com/seafire220/repo). Lite runs on one ready-made
board: an ESP32-P4 microcontroller with a 7-inch touch screen, two microphones, a speaker connection and Wi-Fi
built in.

**The aim:** the same character, on cheaper hardware. A live 2D puppet driven by the same animation director as
Standard (moods, gestures, listening nods, lip sync, idle life), the same conversation with the buyer's own AI
keys, the same memory, and the same character files from Character Studio.

**Status:** being built, on a computer first (no board yet). Done: Lite's puppet file, made by Character Studio
in the main project; the stage's puppet, hair physics and renderer, which draw the test character the same as
Standard's stage, pose for pose; and Standard's animation director rewritten for the chip, which moves the test
character exactly as Standard's does, frame for frame. Started: the core (the speech planner, which plans as
Standard's does, and the language models' client) and the firmware, which shows the test character on the board's
screen and is built for the chip on GitHub. The plan: [`docs/01-plan.md`](docs/01-plan.md). Decisions:
[`docs/decisions.md`](docs/decisions.md). The research handoff it started from:
[`docs/handoff-2026-11-28-esp32p4.md`](docs/handoff-2026-11-28-esp32p4.md).

## Building and testing on a computer

Needs CMake 3.16 or newer and a C++20 compiler (GCC 12 or Clang 15 and up).

```bash
cmake -S . -B build -G Ninja
```

```bash
cmake --build build
```

```bash
./build/tests/lite-tests
```

`./build/host/lite-host` draws a puppet as the board will (`render`), sets the test character's poses beside
Standard's pictures of them (`frames`), times frames (`bench`), and plays a script of the core's commands with the
animation director, frame by frame (`play`); run it with no arguments for how.

| Folder | What |
|---|---|
| [`stage/`](stage/README.md) | The stage: the puppet file, its pose maths and hair physics, the renderer, and the animation director. C++20, nothing board-specific |
| [`core/`](core/README.md) | The conversation: the speech planner and the language models' client so far. C++20, nothing board-specific |
| `firmware/` | The ESP-IDF project for the board: its screen from the board maker's package, the stage and core built in |
| `host/` | The Linux runner, and reading and writing pictures for it and the tests (stb, never in the firmware) |
| `tests/` | The tests, run on every push by the **Stage** check |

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
