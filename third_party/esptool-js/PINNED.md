# esptool-js, as Lite's flashing page uses it

The flashing page (`flash/`, `docs/09-flashing.md`) puts Lite's firmware on a board from Chrome or Edge with
**esptool-js**, Espressif's flasher for the browser (Web Serial), Apache-2.0. `esptool.js` here is the package's
own browser bundle (`bundle.js`), copied unchanged from npm:

| | |
|---|---|
| Package | `esptool-js` 0.7.1 (https://www.npmjs.com/package/esptool-js, https://github.com/espressif/esptool-js) |
| Tarball's integrity (as npm records it) | `sha512-vw1isT5ROHgpRmMG3y6B81dceeZ7O1WhF1x05qFbAlH8N0N/pOQqODzJLA+36lCbOXCw06iA4CWctyrQQ7VeSA==` |
| `esptool.js` (the package's `bundle.js`) | SHA-256 `d6a4b0b7c9b747a7370cfa976164a962f56332d5faa7c3b45cdb95a2a8b1d456` |
| `LICENSE` (the package's) | SHA-256 `1c25f29242785d63e9adb0be7fdc137551dfbbc0756b622fcd26d9cd7de3a4f3` |

The bundle holds, besides esptool-js's own code (Apache-2.0, Espressif Systems):

- **pako** 2.1.0, its deflate and inflate (MIT, Vitaly Puzrin and Andrei Tuputcyn: `pako-LICENSE`, from the pako
  package; its zlib port also under zlib's licence, whose notice its source files carry and the bundle leaves out:
  `pako-zlib-notice.txt`, from its `lib/zlib/deflate.js`);
- **atob-lite** 2.0.0 (MIT, Hugh Kennedy: `atob-lite-LICENSE.md`, from that package);
- Espressif's **flasher stubs**, the small programs it runs in the chip's memory while flashing (from
  esp-flasher-stub, Apache-2.0 or MIT, at the user's choice; they never stay on the chip).

One thing the page does itself: starting the board after writing. esptool-js 0.7.1's hard reset only lets go of
RTS, without pulling it first, which on a board with the usual auto-reset circuit (RTS to EN, DTR to IO0, as the 7B's
USB-to-UART port) leaves the chip in the flasher; the page pulls EN low through RTS and lets go, as esptool.py does
(`flash/flash.js`, `startBoard`). The flashing page's check would show it (its stand-in board counts the starts).

Lite's own files beside them: this one, and `pako-zlib-notice.txt` (the notice, copied out of pako's source).

To refresh: take a newer `esptool-js` from npm (check its tarball against the integrity npm records), copy its
`bundle.js` here as `esptool.js` with its `LICENSE`, update the versions and checksums above and its libraries'
licences if they changed, and run the flashing page's check (`tools/check_page/flash_check.js`).
