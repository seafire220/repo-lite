# miniz, as Lite uses it

`miniz.c`, `miniz.h` and `LICENSE` from miniz 3.0.2 (https://github.com/richgel999/miniz/releases/tag/3.0.2, the
release's `miniz-3.0.2.zip`, SHA-256 `ada38db0b703a56d3dd6d57bf84a9c5d664921d870d8fea4db153979fb5332c5`), MIT
(copyright Rich Geldreich, RAD Game Tools and Valve Software). Unchanged:

| File | SHA-256 |
|---|---|
| `miniz.c` | `0fcdc9888cb3a29ca8f176bac087e5fe6c7258a6ab06b1c271c1e109a11d3740` |
| `miniz.h` | `295d1a0041aea09609598c0f1f35c1977ca05ad662acbadcfdaac44c140af37b` |

Lite opens its character files with it (`core/src/lite/core/characters.cpp`): the zip's directory, and each file
inflated into memory. It also deflates the files of the zips Lite makes (`core/src/lite/core/zip_write.cpp`: backups,
and the character files in them), which Lite's own writer puts together a piece at a time. miniz's own zip writer is
left out (`MINIZ_NO_ARCHIVE_WRITING_APIS`), and so are files (`MINIZ_NO_STDIO`), the clock (`MINIZ_NO_TIME`) and zlib's
names (`MINIZ_NO_ZLIB_COMPATIBLE_NAMES`).
Lite's own file here: `CMakeLists.txt` (the computer's build; the board's is `firmware/components/miniz/`), and this
note. Every file is checked before it is believed: its size against the character file's limits, its compression
ratio (against zip bombs), and its CRC-32 (miniz checks it when it inflates).

To refresh: copy the three files from a newer release, update the checksums above, and run the tests
(`tests/test_characters.cpp`).
