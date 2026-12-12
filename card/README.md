# What goes on the microSD card

Besides what the device writes there itself (characters, memory, settings, the owner's pictures), Lite's microSD card
carries these files, copied on when the card is prepared (the board's parts: docs/07-road-to-standard.md, phase 2), and
read from here by `lite-host` and the tests:

| Folder | What | From |
|---|---|---|
| `backgrounds/` | The built-in pictures behind the character: eight (studio, soft morning, clear sky, sunset, starry night, a cosy room, blossom, paper) and six festive ones for special days, 1080 by 1920, JPEG | Standard's own drawing code (the main project's `core/companion/backgrounds.py`, the owner's work), recorded by `tools/record_standard/record_backgrounds.py`; Standard draws them on its card the first time each is wanted, and the chip would need its memory and seconds a picture to |

The **Standard's recordings** check draws them again from the pinned main project and fails if they differ.
