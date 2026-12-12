# stb_truetype, as Lite uses it

`stb_truetype.h` (v1.28) from Sean Barrett's stb (https://github.com/nothings/stb, commit
`6b5799bae8a1fe3792691ef4b72ae26434c3e799`, the commit `host/third_party/stb/` is pinned at), unchanged:

| File | SHA-256 |
|---|---|
| `stb_truetype.h` | `428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f` |

It offers the MIT licence or the public domain (the text is at the end of the file); Lite uses it under the MIT
licence. Lite draws the words over the character with it (`stage/src/lite/paint.*`: captions, the clock, hints),
in the firmware and on a computer, with the DejaVu fonts (`third_party/dejavu/`), as Standard's core draws them
with Pillow and FreeType. Its widths are Standard's exactly: each advance and kerning pair is rounded to 1/64 of a
pixel, as HarfBuzz lays text out for Pillow (`tests/test_overlays.cpp`).

Lite's own files here: `lite_stb_truetype.c` (the one place the code is compiled, with its warnings off),
`CMakeLists.txt` (the computer's build; the board's is `firmware/components/stb_truetype/`), and this note.

To refresh: copy `stb_truetype.h` from a newer commit, update the checksum above, and run the tests.
