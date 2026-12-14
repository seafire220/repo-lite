# The plan

From the research handoff (`handoff-2026-11-28-esp32p4.md`) and the owner's decisions (`decisions.md`). `07-road-to-standard.md` takes every feature Standard has and says what Lite does of it, and in what order the rest comes. As with
Standard, almost all of it is built and tested on a computer before a board arrives: the code for the puppet and
the conversation has no board-specific parts, and runs on Linux in tests.

| Step | What | Where | Needs the board | Status (2026-12-06) |
|---|---|---|---|---|
| 1 | **Lite's puppet file** (`.lpup`) and **Character Studio Lite**, which makes Lite's characters from a picture, a person's own Inochi2D puppet or a Standard character | Here: `studio/`, `docs/02-puppet-format.md` | No | Done (L-008); format 2 plays people's own Inochi2D puppets as Standard does (L-009) |
| 2 | **The stage**: the animation director rewritten in C++ (the same library and behaviour as Standard) and a renderer that draws the puppet in strips, checked against Standard's stage frame by frame on the test characters | Here: `stage/`, `host/` | No | Done: puppet, physics, renderer and director, matching Standard's frame for frame, on the test characters and on real ones; every clip on all eleven test characters as Standard plays it (`docs/06-real-characters.md`). Still to come: Standard's stage features (pictures behind, shots, captions, touch, scenes: `docs/07-road-to-standard.md`) |
| 3 | **The core**: the conversation (the buyer's AI services, streamed), the speech planner (feelings, gestures, lip sync), memory on the microSD card, the settings page's API (so Character Studio's "Send to device" works as with Standard), tested against stand-in services | Here: `core/` | No | Started: the speech planner (matches Standard's), the language models' client, every voice service Standard has, and listening through a service or on the board itself (L-010) |
| 4 | **The firmware**: the board's screen, touch, sound (with echo cancellation), Wi-Fi, signed updates; built on GitHub, with a page that flashes a board from Chrome or Edge | Here: `firmware/` | Partly | Written, and built for the chip here and on GitHub: the whole device on the board (L-017), its Wi-Fi with a setup hotspot (L-015), the keys in encrypted flash (L-016), sound, the touch screen as the button, the card, and signed updates with going back by itself (L-018, `docs/08-updates.md`); the page that puts it on a board from Chrome or Edge, with the card's files (L-019, `docs/09-flashing.md`). Not yet: echo cancellation, and all of it tried on the board (item 5) |
| 5 | **On the board**: frame rates, memory, talking over it, start-up time and power, measured | Here: `docs/` | Yes | Waiting for the board |

## Layout of this repository

| Folder | What |
|---|---|
| `stage/` | The puppet renderer and the animation director (C++20, nothing board-specific) |
| `core/` | The conversation, speech planning and memory (C++20, nothing board-specific) |
| `host/` | The Linux runner for tests and pose sheets |
| `firmware/` | The ESP-IDF project: the board's parts, joined to `stage/` and `core/` |
| `flash/` | The page that puts Lite on a board from Chrome or Edge, published to GitHub Pages (`docs/09-flashing.md`) |
| `shared/` | Copies of the main project's files (never edited here: `README.md`, "Shared files") |
| `docs/` | This plan, the decisions, the handoff |
| `tools/` | Helper scripts |
