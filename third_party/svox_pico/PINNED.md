# SVOX Pico, as Lite uses it

The board's free voice (L-014): SVOX Pico, the text-to-speech engine Android shipped before 2015, by SVOX AG, under
the Apache License 2.0 (`lib/NOTICE`). Copied from Android's open-source tree,
https://android.googlesource.com/platform/external/svox, at commit `c5a33e4fdc55b63d4aa33aecefcc91b63da921e7`
(2018-02-14): every file of `pico/lib/` (the engine, 64 files, C), unchanged.

Its British English voice, the two language files from the same commit's `pico/lang/`, unchanged, are on the microSD
card's `voice/` folder (`card/voice/`), as Debian's and Ubuntu's `libttspico-data` packages ship them:

| File | SHA-256 |
|---|---|
| `card/voice/en-GB_ta.bin` (text analysis: words, pronunciation) | `57998f6423236dea25cd572a73b13f371e64155840e31b571eba7fca0b521b7e` |
| `card/voice/en-GB_kh0_sg.bin` (signal generation: the voice) | `8f9f5d13a920a9f3371517178d42ce89b835f1e587760c2db280beb593c388fa` |
| `lib/picoapi.c` | `7afb7dab073d9df670db6f61ceb835cc206b74f531346c1151ec54efdda3b629` |
| `lib/picoapi.h` | `4dcdeeac939ff95d84fdb7c6b58f324a5d6d16934bf2d2951f0c9f2c6ba8f0d3` |
| `lib/picopal.c` | `da721a9b8f2570d6578fa74465aca5413eb740822b54dfb75f889747d910d519` |
| `lib/picopltf.h` | `e3b96a583553a8abe8eb4b64661908aafe568c10d2ff5864334c3a312e841e3e` |
| `lib/NOTICE` | `f3859796889e9c9eff7c156d72f3ea2871b37f49caffedad6d3cc8dfee4d6e91` |
| all of `lib/` (`sha256sum *.c *.h NOTICE \| sha256sum` in it) | `1bcba160b71276c13d8d535cba7d88df28b1b01b4887fac549105594b1e7bc09` |

The language files come without the material they were made from (why Debian files Pico as non-free); they are
licensed Apache-2.0 like the engine, which allows shipping them.

Lite's own file beside them: `CMakeLists.txt` (the computer's build; the board builds the same files through
`firmware/components/svox_pico/`). Both set `PICO_PLATFORM` to 7, Pico's plain POSIX choice (files through `fopen`,
little-endian): `picopltf.h` knows only Windows, macOS and Linux, and takes macOS to be big-endian, which no Mac Lite
is built on is. Lite speaks through it in `core/src/lite/core/pico_voice.*`.

Two things found in checking it with the undefined-behaviour checker (Pico's own, as Android and Debian ship it):

- On a 64-bit computer the text preprocessor's memory pool (`pr_DynMem` in `lib/picopr.c`) starts 4 bytes off the
  8-byte boundary Pico's allocator counts on. x86 reads such addresses as any other; on the board's 32-bit RISC-V
  (laid out by clang for `rv32imafc`, `ilp32f`) the pool starts on a 4-byte boundary and nothing kept in it needs
  more, so the board never reads a misaligned address there.
- Counting the words before a phrase boundary (`acphCalcNrWordsSyllsPre` in `lib/picoacph.c`) can read the entry
  just before its `headx` array: the last bytes of `tmpbuf`, the field before it in the same structure. It cannot
  fault, and it is what Pico has always done.

- Its fixed-point signal code (`lib/picosig2.c`, among others) lets sums and products overflow and wrap around,
  as they do on every chip it has run on. Lite builds its files with `-fwrapv`, which makes that defined behaviour
  (and `-fno-strict-aliasing`, as old C that reads one type through another's pointer wants), on the computer and
  on the board alike.

`CMakeLists.txt` leaves the first two checks (alignment, bounds) off for Pico's files; every other check stays on.

To refresh: copy `pico/lib/` and the two `pico/lang/en-GB_*` files from a newer commit, update the commit and the
checksums above, and run the tests (`tests/test_pico_voice.cpp`).
