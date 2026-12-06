# Notes for Claude

- This is the **Lite** tier (ESP32-P4 firmware). The main project, the Standard tier, is **seafire220/repo**: open
  both in a session when working here. Character Studio, the character file format, the animation library, the
  original animation director (Rust, `stage/` there), memory (`docs/31-memory.md`), the speech planner
  (`core/companion/performance.py`) and the update system (`docs/32-updates.md`) are there; Lite follows them.
- Nothing of Lite's goes into the main project, and nothing there is changed for Lite (L-008; its D-089). Lite has
  its own Character Studio version here (`studio/`, Character Studio Lite), which runs Standard's picture-to-puppet
  steps from the pinned copy, unchanged.
- `shared/` is a copy of the main project's files, from the commit in `shared/SOURCE`. Never edit it here: change
  the main project, then run `python3 tools/sync_shared.py PATH/TO/seafire220/repo`. The **Shared files** check
  fails on a hand edit. After refreshing it, record Standard again (`tools/record_standard/`,
  `docs/04-following-standard.md`): the **Standard's recordings** check fails until the recordings match.
- `third_party/` holds others' code, pinned and unchanged (each folder's `PINNED.md` says from where, and how to
  refresh it); Lite's own additions there are named as such. Never edit their files in place.
- Before changing how Lite draws or stores a puppet, compare it with Standard on real characters
  (`tools/record_standard/compare_with_standard.py`, `docs/04-following-standard.md`; results in
  `docs/06-real-characters.md`). Lite follows Standard's renderer's rules, quirks included, except the one fault
  `docs/04-following-standard.md` names.
- The plan is `docs/01-plan.md`; decisions are `docs/decisions.md` (L-001 and up), and the main project's
  `docs/decision-log.md` (D-001 and up) holds too unless an L- decision says otherwise.
- The main project's rules hold here: the buyer's API keys stay on the device only (never in firmware, packages,
  exports, backups, logs or the page after entry); nothing copied from proprietary firmware, source or character
  art; nothing from visio-app (EUPL-1.2); the owner's test pictures and the Live2D samples never committed.
- The firmware links only permissively licensed code (Apache-2.0, MIT, BSD, CC0, ISC, and Espressif's modified MIT,
  which allows it only with Espressif chips, as Lite's board is): never GPL or LGPL code (not espeak-ng: use the
  spelling-based syllable rules of the main project's `performance.py`), and never the Live2D Cubism SDK. Every
  third-party part and its licence is listed in `docs/05-licences.md`, whose notices ship with the device.
- Commit and push to `main` regularly (the owner has not asked for branches); commit messages end with the
  attribution lines the session gives.
