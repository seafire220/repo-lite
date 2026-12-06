# The plan

From the research handoff (`handoff-2026-11-28-esp32p4.md`) and the owner's decisions (`decisions.md`). As with
Standard, almost all of it is built and tested on a computer before a board arrives: the code for the puppet and
the conversation has no board-specific parts, and runs on Linux in tests.

| Step | What | Where | Needs the board | Status (2026-12-06) |
|---|---|---|---|---|
| 1 | **Lite's puppet file** (`.lpup`): its format, and Character Studio's exporter, which makes it from the same character as Standard's puppet (fewer triangles, pictures packed small) and adds it to the `.char` file | Main project: `studio/lite_export.py`, `core/companion/package.py`; the format's description copied here | No | Done (main project, D-088) |
| 2 | **The stage**: the animation director rewritten in C++ (the same library and behaviour as Standard) and a renderer that draws the puppet in strips, checked against Standard's stage frame by frame on the test characters | Here: `stage/`, `host/` | No | Done: puppet, physics, renderer and director, matching Standard's frame for frame |
| 3 | **The core**: the conversation (the buyer's AI services, streamed), the speech planner (feelings, gestures, lip sync), memory on the microSD card, the settings page's API (so Character Studio's "Send to device" works as with Standard), tested against stand-in services | Here: `core/` | No | Started: the speech planner (matches Standard's) and the language models' client |
| 4 | **The firmware**: the board's screen, touch, sound (with echo cancellation), Wi-Fi, signed updates; built on GitHub, with a page that flashes a board from Chrome or Edge | Here: `firmware/` | Partly | Started: shows the test character on the screen; built for the chip on GitHub |
| 5 | **On the board**: frame rates, memory, talking over it, start-up time and power, measured | Here: `docs/` | Yes | Waiting for the board |

## Layout of this repository

| Folder | What |
|---|---|
| `stage/` | The puppet renderer and the animation director (C++20, nothing board-specific) |
| `core/` | The conversation, speech planning and memory (C++20, nothing board-specific) |
| `host/` | The Linux runner for tests and pose sheets |
| `firmware/` | The ESP-IDF project: the board's parts, joined to `stage/` and `core/` |
| `shared/` | Copies of the main project's files (never edited here: `README.md`, "Shared files") |
| `docs/` | This plan, the decisions, the handoff |
| `tools/` | Helper scripts |
