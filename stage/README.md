# Lite's stage

What draws and moves the character, in portable C++20 with nothing board-specific: the same code runs in the tests
on a computer and in the firmware.

| File | What |
|---|---|
| `src/lite/puppet.*` | Reads Lite's puppet file (`.lpup`, `shared/docs/40-lite-puppet-format.md`), refusing anything damaged or pointing outside the file, and works out a pose: every joint's transform, every part's points and opacity, by Standard's renderer's rule |
| `src/lite/physics.*` | The hair: Inox2D's rigid and spring pendulums, the same steps and output as Standard |
| `src/lite/raster.*` | The renderer: parts back to front, a strip of screen rows at a time, triangles filled as a graphics card fills them (1/16-pixel corners, shared edges drawn once), pictures in 256 colours, 16-bit or 32-bit colour sampled bilinearly (or nearest, the cheaper setting), premultiplied blending, an opaque fast path |
| `src/lite/stage.*` | Each frame as Standard's stage does it: the director, behaviour, mood and gestures, speech, mapping and overrides, then the hair physics and the pose; the core's commands in, events out |
| `src/lite/director/` | Standard's animation director rewritten line for line (its Rust `stage/src`): `director` (attention, boredom, sleepiness, energy; idle actions; dozing), `behaviour` (breathing, blinking, gaze, head and body, beats with speech), `motion` (moods and gestures from `shared/stage/motions/library.json`, channels, the budget), `speech` (mouth shapes per syllable), `mapping` (controls to the puppet's settings, and overrides), `commands` (the core's JSON lines) |
| `src/lite/json.*` | A small JSON reader for the puppet's index, the animation library and messages |
| `src/lite/math.hpp` | Vectors and 4x4 matrices in 32-bit floats |

## How it is checked

- **Against Standard's puppet:** the test character's points in 16 poses, to within a thousandth of a unit of
  where the main project's puppet puts them (`tests/test_puppet.cpp`).
- **Against Standard's physics:** the hair's settings while the head turns back and forth, frame by frame, to
  within a millionth of the reference (`tests/test_physics.cpp`).
- **Against Standard's director:** the main project's recording of its own stage playing the test character through
  45 seconds of a scripted conversation (`shared/studio/fixtures/lite/director.json`), replayed here: every setting,
  every frame, within 0.00001 of Standard's, and the same gestures started on the same frames, by the same random
  choices (`tests/test_director.cpp`). The main project's test of that recording fails when its director changes, so
  the two cannot drift apart unnoticed.
- **Against Standard's stage:** each pose drawn and compared with the picture Standard's own stage (OpenGL) drew of
  it: on average less than 0.2 of 255 apart, under 0.1% of pixels noticeably different, at the edges
  (`tests/test_raster.cpp`). Drawing in strips gives exactly the same picture as drawing all at once, and
  half-transparent meshes show no seams.

## Speed

On a desktop computer, a frame of a test character (about 2,600 triangles, 1024x600) takes about 0.1 ms to place
and 3 ms to draw (1.3 ms with nearest sampling). The ESP32-P4 is much slower per core; the first measurements on
the board (step 5 of the plan) decide what to tune: fixed-point sampling, the chip's vector instructions, both
cores drawing alternate strips, and leaving out strips where nothing changed.
