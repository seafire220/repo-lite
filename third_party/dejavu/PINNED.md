# The DejaVu fonts, as Lite uses them

`DejaVuSans.ttf`, `DejaVuSans-Bold.ttf` and `LICENSE` from DejaVu 2.37
(https://github.com/dejavu-fonts/dejavu-fonts/releases/tag/version_2_37, the release's
`dejavu-fonts-ttf-2.37.tar.bz2`, SHA-256 `fa9ca4d13871dd122f61258a80d01751d603b4d3ee14095d65453b4e846e17d7`),
unchanged:

| File | SHA-256 |
|---|---|
| `DejaVuSans.ttf` | `7da195a74c55bef988d0d48f9508bd5d849425c1770dba5d7bfc6ce9ed848954` |
| `DejaVuSans-Bold.ttf` | `e6476c1b80502924294eed40894c5b18e06c181444ca953e5334262df9c27724` |
| `LICENSE` | `7a083b136e64d064794c3419751e5c7dd10d2f64c108fe5ba161eae5e5958a93` |

The fonts are Bitstream Vera's, with DejaVu's changes (in the public domain) and glyphs from the Arev fonts; their
licence (`LICENSE`) lets them be copied, sold with other software and changed (changed fonts must not be called
Bitstream or Vera), keeping its notices. They are the fonts Standard's core draws the words over the character with
(its `core/companion/overlays.py` finds DejaVu Sans, bold and regular, on the device). Lite draws with them too,
through stb_truetype (`third_party/stb_truetype/`): built into the firmware, and read from here by the tests and
`lite-host`.

To refresh: copy the three files from a newer release, update the checksums above, record Standard's pictures again
(`tools/record_standard/record_overlays.py`), and run the tests (`tests/test_overlays.cpp`).
