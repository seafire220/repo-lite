# QR Code generator, as Lite uses it

Copied from https://github.com/nayuki/QR-Code-generator at tag `v1.8.0`, MIT (the licence is at the head of each
file), unchanged: its C version (`c/qrcodegen.c`, `c/qrcodegen.h`), which needs no exceptions and no memory but the
buffers given to it (the chip's build has no exceptions).

| File | SHA-256 |
|---|---|
| `qrcodegen.c` | `300eff07ee25baaa7578f20284411638154716379437391e7e689c0e6ce81403` |
| `qrcodegen.h` | `e82df4bff37d18b5863b9e7486fe6bda1b6cda8c3b9ecebfec473907265cb589` |

Lite's own file beside them: `CMakeLists.txt` (the computer's build; the board builds the same file through
`firmware/components/qrcodegen/`). Lite uses it for the QR code the settings page shows for a phone to record a
gesture with (Standard draws its own with the Python `qrcode` package): `core/src/lite/core/qr.*` draws the code as
an SVG picture.

To refresh: copy the same two files from a newer tag, update the tag and checksums above, and run the tests
(`tests/test_mocap.cpp`).
