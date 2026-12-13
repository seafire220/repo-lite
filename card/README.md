# What goes on the microSD card

Besides what the device writes there itself (characters, memory, settings, the owner's pictures), Lite's microSD card
carries these files, copied on when the card is prepared (the board's parts: docs/07-road-to-standard.md, phase 2), and
read from here by `lite-host` and the tests:

| Folder | What | From |
|---|---|---|
| `backgrounds/` | The built-in pictures behind the character: eight (studio, soft morning, clear sky, sunset, starry night, a cosy room, blossom, paper) and six festive ones for special days, 1080 by 1920, JPEG | Standard's own drawing code (the main project's `core/companion/backgrounds.py`, the owner's work), recorded by `tools/record_standard/record_backgrounds.py`; Standard draws them on its card the first time each is wanted; the chip would need its memory and seconds a picture to draw them, so they come drawn, on the card |
| `voice/` | The board's own voice, British English: SVOX Pico's two language files (`en-GB_ta.bin`, the words and how they are said; `en-GB_kh0_sg.bin`, the voice), 1.0 MB, kept in the repository | Android's source, unchanged, under the Apache License 2.0 (`third_party/svox_pico/PINNED.md` has their checksums; `docs/05-licences.md`, L-014). The device loads them the first time its own voice is wanted |
| `mocap/` | What a phone needs to read movement in its browser when it records a gesture: MediaPipe for the web (`@mediapipe/tasks-vision` 1.2.3: `vision_bundle.mjs`, `vision_wasm_internal.js` and `.wasm`) and its face and body (lite) models (`face_landmarker.task`, `pose_landmarker_lite.task`), 25 MB, with a `LICENSE` note | Google's, under the Apache License 2.0 (`docs/05-licences.md`): put here by `tools/fetch_mocap_assets.py`, each file checked against the SHA-256 Standard uses; not kept in the repository. Standard downloads them the first time a phone records; the board gives them to the phone from the card |

The **Standard's recordings** check draws the backgrounds again from the pinned main project and fails if they
differ.
