# Lite: the AI character device on an ESP32-P4 touch screen

The budget tier of the AI character desk device. The Standard tier, a Raspberry Pi or a TV box running Linux,
lives in the main project, [seafire220/repo](https://github.com/seafire220/repo). Lite runs on one ready-made
board: an ESP32-P4 microcontroller with a 7-inch touch screen, two microphones, a speaker connection and Wi-Fi
built in.

**The aim:** the same character, on cheaper hardware. A live 2D puppet driven by the same animation director as
Standard (moods, gestures, listening nods, lip sync, idle life), the same conversation with the buyer's own AI
keys, the same memory. Its characters come from its own version of Character Studio, Character Studio Lite
(`studio/`), from a picture, from a person's own Inochi2D puppet, or from a character made for Standard. Nothing in
the main project is changed for Lite.

**Status:** being built, on a computer first (no board yet). Done: Lite's puppet file and Character Studio Lite, which
makes it; the stage's puppet, hair physics and renderer, which draw characters the same as Standard's stage, pose for pose:
those made from a picture and people's own Inochi2D puppets, masks, blend modes and composites included
([`docs/06-real-characters.md`](docs/06-real-characters.md)); and Standard's animation director rewritten for the
chip, which moves a character exactly as Standard's does, frame for frame. Started: the core (the speech planner, which plans as
Standard's does; the language models' client; every voice service Standard has; listening through Groq, OpenAI or
the buyer's own computer, and on the board itself, free, with BabyTalk's speech-to-text) and the firmware, which shows the test character on the board's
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
| [`studio/`](studio/README.md) | Character Studio Lite (Python, on the buyer's computer): Lite's characters from a picture, an Inochi2D puppet or a Standard character |
| `host/` | The Linux runner, and reading and writing pictures for it and the tests (stb, never in the firmware) |
| `tests/` | The tests, run on every push by the **Stage** check |
| `fixtures/` | Two made-up test characters (one studio-style, one hand-rigged in `rig/`), and recordings of Standard's director, planner and drawings that Lite is checked against |
| `tools/` | Refreshing `shared/` (`sync_shared.py`), recording Standard's behaviour from a checkout of the main project (`record_standard/`, [`docs/04-following-standard.md`](docs/04-following-standard.md)), and fetching the on-board speech model (`fetch_speech_model.sh`) |
| `third_party/` | Others' code Lite builds in, pinned and unchanged: BabyTalk's speech-to-text engine (MIT), for listening on the board |

## What lives where

| Here (seafire220/repo-lite) | In the main project (seafire220/repo) |
|---|---|
| The Lite firmware (C++ on ESP-IDF): the puppet renderer, the animation director and conversation core rewritten for the chip, the board's screen, touch, sound and Wi-Fi | Standard's Character Studio, which makes Standard's characters only; its steps from a picture to a rigged puppet, which Character Studio Lite runs from a pinned copy |
| Character Studio Lite, Lite's puppet format and its character file | Standard's character file (`.char`), the animation library, and the original animation director (Rust) and speech planner that Lite's are checked against |
| Its tests, its builds, the recordings of Standard it is checked against, and the page that flashes a board from a browser | The update signing key setup and the release desk |
| `shared/`: a copy of the files Lite takes from the main project, with the commit they came from | |

## Shared files

`shared/` holds copies of the main project's files that Lite uses (the list is in `tools/sync_shared.py`), and
`shared/SOURCE` the commit they came from. **Never edit them here.** Change them in the main project, then copy
them again:

```bash
python3 tools/sync_shared.py PATH/TO/seafire220/repo
```

On every push, the **Shared files** check fails if `shared/` is not exactly that commit's files, and notes (without
failing) which of them the main project has changed since.
