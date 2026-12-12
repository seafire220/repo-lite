# Lite's stage

What draws and moves the character, in portable C++20 with nothing board-specific: the same code runs in the tests
on a computer and in the firmware.

| File | What |
|---|---|
| `src/lite/puppet.*` | Reads Lite's puppet file (`.lpup`, `docs/02-puppet-format.md`), refusing anything damaged or pointing outside the file, and works out a pose: every joint's transform, every part's points and opacity, by Standard's renderer's rule |
| `src/lite/physics.*` | The hair: Inox2D's rigid and spring pendulums, the same steps and output as Standard |
| `src/lite/raster.*` | The renderer: parts back to front, a strip of screen rows at a time, triangles filled as a graphics card fills them (1/16-pixel corners, shared edges drawn once), pictures in 256 colours, 16-bit or 32-bit colour sampled bilinearly (or nearest, the cheaper setting), premultiplied blending, an opaque fast path |
| `src/lite/stage.*` | Each frame as Standard's stage does it: the director, behaviour, mood and gestures, speech, mapping and overrides, then the hair physics and the pose; the core's commands in, events out, and what the character can do (its `ready` event, as Standard's); where the camera looks (`view()`: the whole figure, from the waist up, or the head and shoulders, easing between them as Standard's camera does) |
| `src/lite/director/` | Standard's animation director rewritten line for line (its Rust `stage/src`): `director` (attention, boredom, sleepiness, energy; idle actions; dozing), `behaviour` (breathing, blinking, gaze, head and body, beats with speech), `motion` (moods and gestures from `shared/stage/motions/library.json`, channels, the budget), `speech` (mouth shapes per syllable), `mapping` (controls to the puppet's settings, and overrides), `motion`'s library described as Standard's stage describes it (each clip as the library writes it, changed or added on the device, whether this character can make it) and the once-a-second heartbeat in `stage` (state, feeling, drives, the parts gestures hold, the budget, its speed), for the settings page's Animation tab; `live` (a person's movement copied live, as Standard's `live.rs`: followed smoothly, faded in and out, given back after half a second without an update; no gestures of the character's own meanwhile), `commands` (the core's JSON lines) |
| `src/lite/backdrop.*` | The picture behind the character, as Standard's stage draws it (its `background.rs`): filling the screen from its middle, drifting the other way as the head turns and nods, darkened if asked, fading from one picture to the next; drawn into each strip before the character. The platform reads the picture (`Stage::load_picture`) |
| `src/lite/paint.*` | Pictures drawn in code, as Standard's core draws its overlays with Pillow: shapes filled as Pillow fills them (drawn larger, then shrunk with Pillow's own Lanczos filter, through premultiplied alpha as Pillow does), alpha compositing, and words in the DejaVu fonts through stb_truetype, measured exactly as Pillow measures them (each advance and kerning pair rounded to 1/64 of a pixel, as HarfBuzz does) and wrapped as Standard wraps a caption |
| `src/lite/overlay.*` | The pictures over the character and the screen at night, as Standard's stage draws them (its `overlay.rs`): each slot's picture where its anchor says, by layer, fading in and out, sliding, a scrim behind if asked; the veil that dims the screen or darkens it (the character neither moved nor drawn while dark), pictures from layer 80 over it. The core leaves each picture on a shelf in memory under the name its command gives (on Standard, a file) |
| `src/lite/json.*` | A small JSON reader for the puppet's index, the animation library and messages |
| `src/lite/math.hpp` | Vectors and 4x4 matrices in 32-bit floats |

## How it is checked

- **Against Standard's puppet:** the test character's points in 16 poses, to within a thousandth of a unit of
  where the main project's puppet puts them (`tests/test_puppet.cpp`).
- **Against Standard's physics:** the hair's settings while the head turns back and forth, frame by frame, to
  within a millionth of the reference (`tests/test_physics.cpp`).
- **Against Standard's director:** the main project's recording of its own stage playing the test character through
  45 seconds of a scripted conversation (`fixtures/director.json`, made by `tools/record_standard/record_director.py`), replayed here: every setting,
  every frame, within 0.00001 of Standard's, and the same gestures started on the same frames, by the same random
  choices (`tests/test_director.cpp`). The **Standard's recordings** check records it again from the main project at
  the commit Lite follows (`shared/SOURCE`) and fails if it differs, so the two cannot drift apart unnoticed.
- **Gestures changed or added on the device:** Standard's own test of its library on the device, ported (a gesture
  added, played and taken away, one changed and put back, mistakes refused, the library as written with what this
  character can make and with which stand-in, written as read); the stage saying what changed and, asked, the whole
  library, as Standard's stage does; and its heartbeat once a second (`tests/test_gestures.cpp`).
- **A person's movement copied live:** Standard's own tests of its `live.rs`, ported (the named controls follow and
  the rest are left alone, updates followed smoothly, the controls given back, values kept in range), the command
  read as Standard's stage reads it, in its words, and on the stage no gestures of the character's own while it is
  live (`tests/test_live.cpp`).
- **Pictures behind the character:** Standard's stage's frames of a script of pictures fading in, drifting with the
  head, darkened, crossfaded and taken away (`fixtures/backdrop/`, `tools/record_standard/record_backdrop.py`): on
  average under half a level of 255 apart, the same events in the same order (`tests/test_backdrop.cpp`).
- **The camera's shots:** Standard's stage's frames of the hand-rigged test character through a script of shots,
  the camera easing between them (`fixtures/shots/`, `tools/record_standard/record_shots.py`): on average under
  half a level of 255 apart, the same events (`tests/test_shots.cpp`); the head found as Standard finds it, from
  the face or from the top of the figure.
- **On real characters:** `tools/clip_sheets.py` plays every gesture, idle action, mood and state on Lite's stage and
  on Standard's for any character, and compares the pictures, what each says the character can make, and the
  stand-ins each plays (all eleven test characters in `docs/06-real-characters.md`); `tools/movie.py` makes a video
  of a character living through a conversation.
- **Against Standard's stage:** each pose drawn and compared with the picture Standard's own stage (OpenGL) drew of
  it: on average less than 0.2 of 255 apart, under 0.1% of pixels noticeably different, at the edges
  (`tests/test_raster.cpp`). Drawing in strips gives exactly the same picture as drawing all at once, and
  half-transparent meshes show no seams.

## Speed

On a desktop computer, a frame of a test character (about 2,600 triangles, 1024x600) takes about 0.1 ms to place
and 3 ms to draw (1.3 ms with nearest sampling). The ESP32-P4 is much slower per core; the first measurements on
the board (step 5 of the plan) decide what to tune: fixed-point sampling, the chip's vector instructions, both
cores drawing alternate strips, and leaving out strips where nothing changed. A picture behind the character is
sampled afresh for every pixel of every frame here (the exact rule); on the board, where it only drifts by a
sub-pixel amount from one frame to the next, it can be scaled to the screen once and then shifted (or handed to the
chip's picture processor, which scales and blends), and redrawn only where it moved.
