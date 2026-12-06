# Lite's puppet file (`.lpup`), format 2

Lite draws the character in software on an ESP32-P4. Character Studio Lite (`studio/`, decision L-008) makes its
puppet file, `visual/lite.lpup` in Lite's character file (`docs/03-character-file.md`), from an Inochi2D puppet:
one Character Studio's own steps rigged from a picture, one a person rigged themselves (in Inochi Creator, for
instance), or the one in a character Standard's Character Studio made. `studio/lite_export.py` writes it; Lite's
stage reads it.

It holds the same character, moving the same way, worked out by the same rules as Standard's renderer (Inox2D,
written out in Character Studio Lite's reader, `studio/inochi.py`): the same parts and meshes, settings with one
axis or two, joints, deforms, opacities, the drawing order and the settings that change it, joints locked to the
root, masks, blend modes, tints, composites and the hair physics. Lite and Standard show the same thing frame for
frame (`docs/04-following-standard.md`, `docs/06-real-characters.md`). Only how it is stored differs, so the chip
can use the file where it lies in memory without unpacking it:

- each part's picture is cut down to the area its mesh uses, stored premultiplied (colours already multiplied by
  their opacity), in 8 bits per pixel with a palette of 256 colours when that is as good as the original (40 dB or
  better), otherwise in 16-bit colour with an 8-bit opacity; all of a character's pictures together are kept to
  about 4 million texels (the larger hand-made puppets' pictures are reduced to fit);
- each part's movements are whole numbers (16 bits) with a scale per movement: at most a few hundredths of a
  pixel from the original (`studio/lite_export.py` checks this, and the drawing order, at 200 random poses every
  time it writes one).

What Standard's renderer cannot play, the exporter refuses with the same reason: node kinds other than plain
nodes, parts, composites and simple physics (a mesh group, for instance: Standard says "this puppet uses
features the renderer does not support yet"), a composite inside a composite or used as a mask, two pendulums
on one setting, a puppet without its physics settings. What Standard leaves out, Lite leaves out too, and
Character Studio Lite lists it: bindings of a kind Standard does not read (a depth move, `transform.t.z`) or with
an interpolation other than linear and nearest (cubic), and masks on a composite's own parts. Where Standard
differs from Inochi Creator, Lite follows Standard: parts switched off ("enabled": false) are drawn, and a
setting given no number by its pendulum counts as its minimum.

Sizes, on the test characters: picture-made, 12 to 17 parts, 1,900 to 4,100 triangles, 0.3 to 4.2 MB a file;
Inochi2D's example model Aka, 76 parts, 5,353 triangles, 5.3 MB.

## Layout

All numbers are little-endian.

| Bytes | What |
|---|---|
| 0–3 | `LPUP` |
| 4–7 | format version, 2 (unsigned 32-bit) |
| 8–11 | the index's length in bytes (unsigned 32-bit); the index is padded with spaces so the data starts on a 16-byte boundary |
| 12–15 | the data block's length in bytes (unsigned 32-bit), padded with zeros to a multiple of 16 |
| 16– | the index: UTF-8 JSON, described below |
| after the index | the data block: the arrays the index points to, each at an offset (`at`) from the start of the block, aligned to 4 bytes (pictures and palettes to 16) |

The file's length is exactly 16 + the index's length + the data block's length; a reader refuses any other, and
any other format (format 1, Lite's first, had one-axis settings only and a fixed drawing order; such a file is
made again with Character Studio Lite).

## The index

```json
{
  "format": 2,
  "name": "Aria",
  "bounds": [x0, y0, x1, y1],
  "face": [x0, y0, x1, y1],
  "physics": {"pixels_per_meter": 1000.0, "gravity": 9.8},
  "params": [{"name": "ParamAngleX", "min": -30.0, "max": 30.0, "default": 0.0, "keys": [0.0, 0.5, 1.0]},
             {"name": "Head:: Yaw-Pitch", "min": -1.0, "max": 1.0, "default": 0.0, "keys": [0.0, 0.5, 1.0],
              "y": {"min": -1.0, "max": 1.0, "default": 0.0, "keys": [0.0, 0.5, 1.0]}}],
  "nodes": [{"name": "Root", "parent": -1, "trans": [0, 0, 0], "rot": [0, 0, 0], "scale": [1, 1], "z": 0.0,
             "moves": [{"param": 14, "kind": "rz", "values": [-0.1, 0.0, 0.1]}]},
            {"name": "ground", "parent": 3, "trans": [500, 900, 0], "rot": [0, 0, 0], "scale": [1, 1], "z": 0.0,
             "lock": true}],
  "parts": [{"name": "24_face_base", "node": 7, "texture": 3, "opacity": 1.0,
             "points": 196, "at": 1024, "uvs": 2592, "triangles": 334, "indices": 4160,
             "deforms": [{"param": 7, "scale": 0.0006, "keys": [5168, -1, 5952]}],
             "fades": [{"param": 0, "values": [0.0, 1.0], "nearest": true}],
             "blend": "multiply", "tint": [1.0, 0.9, 0.9], "screen": [0.1, 0.0, 0.0],
             "masks": {"threshold": 0.5, "by": [{"part": 4, "dodge": false}]}}],
  "composites": [{"name": "Hair shadows", "node": 30, "opacity": 0.8, "blend": "multiply", "parts": [17, 18, 19]}],
  "draw": [{"part": 0}, {"part": 1}, {"composite": 0}],
  "pendulums": [{"node": 9, "param": 10, "model": "rigid", "map": "angle_length", "gravity": 9.8,
                 "length": 126.0, "frequency": 1.0, "angle_damping": 0.5, "length_damping": 0.5,
                 "output_scale": [3.0, 1.0], "local_only": false}],
  "textures": [{"width": 243, "height": 233, "encoding": "p8", "at": 81920, "palette": 138560, "colours": 256}]
}
```

- **bounds**: where the parts are in the rest pose, in the puppet's units (the box a camera frames).
- **face** (optional): where the part Character Studio names `face_base` is in the rest pose: the stage finds the head from it, as Standard's stage does, to frame the closer shots. Without it, the head is the top fifth of the figure.
- **params**: the settings, in the puppet's order. A setting's value is a pair (x, y); a one-axis setting has no
  `y` (its y has a single key and moves nothing). Each axis has a range, a default and key positions as shares of
  the range (increasing, from 0 to 1).
- **Finding the keys** (per axis, as Inox2D finds them): the value is kept within the range (a value that is not
  a number counts as the minimum, as Standard's maths library makes it), and `n = (v - min) / (max - min)`. If `n`
  is exactly a key, the pair is that key and the next (the last two keys at the end); otherwise the keys either
  side. `t` is `n` kept between the pair's two keys. An axis with one key always gives its one key.
- **Bound values**: every value bound to a setting (a move, a fade, a deform's offsets) is a list with one entry
  per key, x keys by y keys, x first (entry `ix * ny + iy`). Between the four keys around the value, it blends
  linearly along x on both rows, then along y; or, with `"nearest": true`, it takes the nearer key along each axis
  (the first when exactly halfway).
- **nodes**: the joints, parents before children in the tree's order (`parent` is an index into this list, -1 for
  the root). Each has its own translation, rotation (radians, about x, y and z), scale and place in the drawing
  order (`z`), and `moves` change them by setting: `tx`, `ty` and `rx`, `ry`, `rz` add the bound value; `sx`, `sy`
  multiply by it; `z` adds to the place. A node's transform is translate · rotate x · rotate y · rotate z · scale
  (4 by 4); its place on the canvas is its parent's times its own, and its place in the drawing order its own plus
  its parent's. A node with `"lock": true` is placed from the root instead of its parent (both its transform and
  its place in the order).
- **parts**: the drawn pieces, each a node of its own (`node`).
  - `points` points as 32-bit floats (x, y) at `at`, in the node's units; texture positions as 32-bit floats
    (u, v, from 0 to 1 across the part's own picture) at `uvs`; `triangles` triangles as three 16-bit point
    numbers each at `indices`.
  - `deforms`: per setting, an offset for every point at each key, as 16-bit signed (dx, dy) pairs at the key's
    `at`, times `scale`; -1 for a key that moves nothing (all zeros). Every deform adds its bound offsets to the
    points. A part's points on the canvas: (its points + all its deforms' offsets), then its node's transform.
  - `opacity` times each fade's bound value is how opaque the part is (not inherited from the joints above it).
  - `blend` (`normal` when absent; `multiply`, `color_dodge`, `linear_dodge`, `screen`, `clip_to_lower`,
    `slice_from_lower`), `tint` (three numbers, 1 when absent) and `screen` (the screen tint, three numbers, 0
    when absent): how it is laid down (below).
  - `masks`: drawn only where its mask parts' pictures are more opaque than `threshold` (`dodge`: only where
    they are not).
- **composites**: parts drawn together onto a layer of their own, then onto the picture as one, with the
  composite's own opacity (and fades), blend mode, tints and masks. `parts` are its own parts (its direct
  children that are parts); they are drawn without masks, as Standard draws them.
- **draw**: what is drawn in its own turn, in the tree's order: the parts not inside a composite, and the
  composites.
- **pendulums**: the hair physics, Inox2D's simple physics (below).
- **textures**: one picture per part. `p8`: one byte per texel at `at` (rows top to bottom, no padding), each the
  number of a palette entry; the palette (`colours` entries of 4 bytes, R, G, B, A) at `palette`; entry 0 is
  transparent. `rgb565a8`: 16-bit colour per texel at `at` (red in the top 5 bits, then green in 6, blue in 5) and
  one byte of opacity per texel at `alpha`; a 5- or 6-bit value is widened to 8 bits by repeating its top bits
  (`r8 = r5 << 3 | r5 >> 2`, `g8 = g6 << 2 | g6 >> 4`). `rgba8`: 4 bytes per texel (only from `--exact`, for
  tests). All are premultiplied: no colour is above its texel's opacity.

## Drawing

Each frame, everything in `draw` is sorted by its node's place in the drawing order, largest first (further
back), equals keeping the tree's order; each composite's parts likewise. Then, back to front:

- **A part** whose opacity is above zero: each triangle, its corners placed as above and then by the camera,
  filled with the part's picture at the corners' texture positions (bilinear, or nearest at the lowest quality).
  Each texel colour `c` (premultiplied, opacity `a`) becomes, as Standard's part shader makes it:
  `rgb = (1 - (1 - c)(1 - screen × a)) × tint × opacity`, `alpha = a × opacity`; then it is laid over what is
  there by the blend mode, each channel kept between 0 and 1, as OpenGL blends: normal `src + dst (1 - src.a)`;
  multiply `src × dst + dst (1 - src.a)`; colour dodge `src × dst + dst`; linear dodge `src + dst`; screen
  `src + dst (1 - src)`; clip to lower `src × dst.a + dst (1 - src.a)`; slice from lower
  `src (1 - dst.a) - dst (1 - src.a)`.
- **A masked part or composite**: first, where it may draw, an area starts closed if any of its masks is a plain
  mask (open if all are dodges); each mask part in turn, drawn with its own points but none of its opacity, opens
  the area (a mask) or closes it (a dodge) wherever its picture's opacity is above the threshold. The masked thing
  is then drawn only where the area is open. (Standard does this with OpenGL's stencil.)
- **A composite** whose opacity is above zero: its parts are drawn as above onto a clear layer, then the layer is
  laid on the picture like a part, with the composite's opacity, tints, blend mode and masks.

Standard's camera shows a box (the bounds, or a closer shot) at `0.94 × min(width / box width, height / box
height)` pixels per unit, the box's middle in the middle of the screen, y down. Lite draws the screen in strips of
rows, with a strip-sized mask and layer when a frame needs them (`stage/src/lite/raster.hpp`).

## The hair physics

Each pendulum swings from its node's place on the canvas (`local_only`: its own translation instead), and sets its
setting every frame (replacing what the animation set), as in Inox2D:

- `g = gravity × physics.pixels_per_meter × physics.gravity`. Time advances in steps of at most 0.01 s, each one
  classical Runge-Kutta step; a step that would give a value that is not a finite number is not taken.
- **rigid**: the angle `θ = atan2(−(bob − anchor).x, (bob − anchor).y)`; `θ' = ω`,
  `ω' = −(g / length) sin θ − ω × angle_damping × 2 √(g / length)`; then `bob = anchor + (−sin θ, cos θ) × length`.
- **spring**: the bob's position and velocity, pulled down by `g` and back towards `length − g / k` from the anchor
  by a spring `k = (2π × frequency)²`, damped across and along (Inox2D's own formula, including its use of the
  velocity in the damping's second terms).
- The bob starts at the canvas origin, still. (A spring whose anchor is at the origin therefore never starts: its
  output is not a number, and its setting counts as its minimum, as on Standard.)
- Output: the bob in the node's own space (`local_only`: as it is) gives a direction `d` (normalised) and
  `length_share = |bob − anchor| / length`. `angle_length`: `(atan2(−d.x, d.y) / π, length_share)`;
  `length_angle`: the two swapped; `xy`: `d × length_share − (0, 1)`, with y negated; `yx`: that swapped. Times
  `output_scale`; both numbers are set (a one-axis setting uses the first).

`studio/lite_export.py` has the reference for all of this in Python (`LitePuppet`, `Physics`), and `fixtures/` two
made-up test characters with what Lite must make of them: the studio-style one (`studio/lite_fixture.py`) and a
hand-rigged one with everything above (`fixtures/rig/`, `studio/lite_fixture_rig.py`): where each part is, how
opaque, and in what order in a set of poses, the pendulums' settings while the head or body moves, and how
Standard's stage draws each pose (`tools/record_standard/record_frames.py`). Lite's tests read them.
