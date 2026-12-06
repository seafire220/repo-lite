# Real characters on Lite (2026-12-06)

The owner asked for Lite's animation to be tested with real characters, the two kinds the product takes: one made
from a picture of a character (Character Studio rigs it), and one a person rigged themselves in Inochi2D. Each was
made Lite's by Character Studio Lite, then played on Lite's stage and on Standard's stage with the same script
(`tools/record_standard/compare_with_standard.py`), and the pictures compared pixel by pixel.

The owner's test pictures are not in this repository and the comparisons' pictures are not kept here (they show the
owner's test characters); the numbers are.

## How each is compared

- **Still**: the character at rest, then every setting at each end in turn (both ends of both axes for a two-axis
  setting) and six random mixes of all of them, each held four seconds so the hair settles, saved at the end of
  its hold. Pictures 360 by 480; "far" is a pixel whose colour differs by more than 32 of 255.
- **Lively** (`--lively fixtures/director-script.jsonl`): a 44-second conversation (listening, thinking,
  speaking with moods and gestures, idle life, blinking, breathing), with all the stages' own movement and the same
  random choices from the same seed, saved every half second: 88 pictures.

## Made from a picture (Character Studio's own steps)

The eleven test characters (Standard's Character Studio made them from the owner's test pictures; their puppets
went through Character Studio Lite unchanged), and one made straight from a picture by Character Studio Lite's own
command:

| Test character | Poses | Mean difference (of 255) | Most pixels far apart | File | Drawing at 1024 x 600 on this computer |
|---|---|---|---|---|---|
| 1 | 32 | 0.42 | 0.010% | 0.66 MB | 3.5 ms |
| 2 | 36 | 0.29 | 0.003% | 0.66 MB | 2.2 ms |
| 3 | 36 | 0.20 | 0.002% | 0.33 MB | 2.3 ms |
| 4 | 28 | 0.35 | 0.002% | 0.33 MB | 2.8 ms |
| 5 | 28 | 0.45 | 0.006% | 4.2 MB | 3.6 ms |
| 6 | 28 | 0.28 | 0.020% | 0.49 MB | 3.1 ms |
| 7 | 32 | 0.20 | 0.003% | 0.30 MB | 2.4 ms |
| 8 | 28 | 0.46 | 0.003% | 1.8 MB | 4.5 ms |
| 9 | 28 | 0.48 | 0.002% | 1.3 MB | 3.4 ms |
| 10 | 32 | 0.23 | 0.002% | 1.0 MB | 2.9 ms |
| 11 | 28 | 0.38 | 0.003% | 2.6 MB | 3.9 ms |
| 3, made from its picture by Character Studio Lite | 36 | 0.20 | 0.002% | 0.31 MB | |
| 3, lively | 88 | 0.20 | 0.003% | | |

The average difference is the cost of storing the pictures in 256 colours or 16 bits (about half a level in 255);
the few pixels far apart lie along edges. During the lively run the character moved (half a percent of its pixels
changed between pictures half a second apart, up to 4%), and Lite matched Standard at every one of the 88 moments.

### Every clip, on all eleven (2026-12-06)

The test the main project ran on Standard (its `docs/27-character-tests.md`), run on Lite: each test picture made
into a Lite character by Character Studio Lite (Standard's steps from the copy pinned at `b95f8e7`), then every
gesture, idle action, mood and state played on Lite's stage, with the face close up through a blink, the mouth,
each mood, head turns, nods and glances (`tools/clip_sheets.py`), and the same played on Standard's stage and
compared picture by picture. Labelled as in the main project's test:

| Character | Made in | File | Parts, triangles | Arms that move | Gestures and idle actions it can make | Stand-ins | Mean difference from Standard (of 255), per sheet | Most pixels far apart |
|---|---|---|---|---|---|---|---|---|
| Alice | 12 s | 0.3 MB | 15, 3822 | Left | 20 and 8 | 2 | 0.54 to 0.64 | 0.068% |
| t1 | 5 s | 0.3 MB | 16, 3834 | Right | 20 and 8 | 2 | 0.27 to 0.47 | 0.035% |
| t2 | 7 s | 0.5 MB | 14, 3056 | None | 20 and 8 | 5 | 0.48 to 0.64 | 0.020% |
| t3 | 14 s | 0.5 MB | 12, 3030 | None | 20 and 8 | 5 | 0.36 to 0.66 | 0.014% |
| t4 | 8 s | 0.5 MB | 14, 3690 | Right | 20 and 8 | 2 | 0.46 to 0.65 | 0.033% |
| t5 | 21 s | 0.8 MB | 13, 3452 | None | 20 and 8 | 5 | 0.47 to 0.88 | 0.019% |
| f1 | 10 s | 0.4 MB | 17, 3926 | Both | 20 and 8 | 2 | 0.39 to 0.64 | 0.007% |
| f2 | 4 s | 0.3 MB | 17, 3858 | Both | 20 and 8 | 2 | 0.47 to 0.73 | 0.029% |
| f3 | 3 s | 0.3 MB | 13, 3400 | None | 20 and 8 | 5 | 0.71 to 0.87 | 0.024% |
| f4 | 26 s | 1.1 MB | 12, 2814 | None | 20 and 8 | 5 | 0.25 to 0.56 | 0.017% |
| f5 | 3 s | 0.3 MB | 13, 3462 | None | 20 and 8 | 5 | 0.39 to 0.54 | 0.050% |

On all eleven: no errors and nothing skipped; the arms that move are the same as on Standard (including t4's and
f1's, which should not, as the main project's test notes); Lite's stage lists exactly what Standard's lists
(gestures, idle actions, moods, controls, and when each gesture lands); and it plays the same stand-ins for what a
character cannot make: a look away for looking back and a nod for the brow flash on every one (no eyebrows yet),
and, where no arm moves, a greeting for the wave, leaning back for hands on hips and a tilt for the shrug. Looked at
by eye: the same faces and movement as Standard's, the known faults included (`docs/07-road-to-standard.md`).
`tools/movie.py` makes a video of a character living through a short conversation
(`fixtures/showcase-script.jsonl`), as the owner was sent for all eleven.

## Rigged by a person (Inochi2D)

**Aka**, Inochi2D's own example model (design and rigging by seagetch, Creative Commons Attribution 4.0; used here
for testing, not kept in the repository): 76 parts, 3 composites, 22 masked parts (16 drawn masked; the other 6
are inside a composite, where Standard draws no masks), blend modes (multiply, clip to lower), 22 settings with two axes ("Head:: Yaw-Pitch", "Mouth:: Shape"...), 5 that
change the drawing order, 19 spring pendulums giving two-axis settings. Lite could not play it before this round
(format 1 refused two-axis settings, masks, blend modes and composites); it now does, as Standard does:

| Run | Pictures | Mean difference | Most pixels far apart |
|---|---|---|---|
| Still, 38 poses | 38 | 0.64 | 0.43% |
| Lively, the 44-second conversation | 88 | 0.63 | 0.44% |
| At rest, with the pictures kept at 13 million texels instead of 4 million | 1 | 0.22 | 0.08% |

The far pixels lie along edges all over the figure, the same in every pose: Aka's pictures are much larger than
Lite keeps (about 21 million texels against Lite's 4 million, 5.3 MB in Lite's file), and kept larger, the
difference shrinks (last row). Drawing it at 1024 by 600 takes 6.3 ms a frame on this computer (masks and
composites cost about twice the plain drawing).

**Midori**, Inochi2D's other example model, uses mesh groups, which Standard's renderer does not play ("this
puppet uses features the renderer does not support yet: MeshGroup"); Character Studio Lite refuses it with the
same reason.

## A made-up hand-rigged character, kept for the tests

`fixtures/rig/` (`studio/lite_fixture_rig.py`, plain shapes) holds everything above in a small character: two-axis
settings, a binding to the nearest key, the drawing order changing (a hand going behind the body and in front), a
joint locked to the root, masks and a dodge mask, every blend mode, a tint and a screen tint, a composite, a spring
pendulum on a two-axis setting, a part switched off, and bindings Standard leaves out. Standard's stage drew it in
16 poses; Lite's tests check against those pictures (mean 0.22 of 255, at most 0.13% of pixels far apart, whole and
in strips), and against Standard's rules for where every part is (within 0.0002 units), how opaque, and in what
order.

## Found on the way

- **A pendulum that never starts**: a spring pendulum whose anchor is at the canvas origin gives no number, and
  Standard's maths library then holds its setting at its minimum. Lite kept the old value; it now does as
  Standard does (a skirt hung to one side on a test puppet that has one).
- **Standard loses its background colour after drawing a composite**: Inox2D's renderer sets the screen's clear
  colour to transparent black for a composite's layer and never sets it back, so every later frame is cleared to
  black whatever background was chosen. Characters made from a picture have no composites; hand-rigged ones often
  do (Aka has three). Lite always drew the background it is given. The main project has since fixed it (commit
  `b95f8e7`, the stage setting its background colour before every frame); the comparisons above were made on
  black, and from that commit on Lite records and compares every puppet on the usual background.
- **Standard draws parts that are switched off** ("enabled": false), and **leaves out bindings it cannot read**
  (cubic interpolation, depth moves) and **masks on a composite's own parts**: Lite does the same, and Character
  Studio Lite lists what is left out, so a person knows why their character looks as it does.
