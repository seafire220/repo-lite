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
