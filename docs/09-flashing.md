# Putting Lite on a board

A web page sets up a new board: it puts Lite's firmware on it from Chrome or Edge on a computer, over a USB cable,
and offers the microSD card's files as one zip. Nothing is installed on the computer. Decision L-019; the page is
`flash/`, published to GitHub Pages by the **Flashing page** workflow. After that, Lite updates itself
(`docs/08-updates.md`); the page is only needed to set up a board, or to start one afresh.

## What the page does

1. **The microSD card.** It offers `lite-card.zip`: the card's own files (`card/backgrounds`, `card/voice`), the phone
   recorder's (`mocap/`, fetched by `tools/fetch_mocap_assets.py`), the listening model
   (`citrinet256_noisy_int8.mmrt`, fetched by `tools/fetch_speech_model.sh`) and the licences (`LICENCES.md`, this
   repository's `docs/05-licences.md`). Unzipped onto a FAT32 card, at its top.
2. **Connect.** The owner picks the board's port (the 7B's Type-C port marked UART, a WCH USB-to-UART bridge; the
   chip's own USB port works too). The page reads the chip and its revision through the chip's loader, with
   esptool-js (`third_party/esptool-js/`, Apache-2.0).
3. **The check before writing.** The firmware's image headers say which chip and chip revisions it runs on (this
   build: ESP32-P4, revisions v3.1 to v3.99, ESP-IDF 5.5's default). A board outside them is refused, in plain words,
   with nothing written: a v1.x ESP32-P4 needs a build of its own (`CONFIG_ESP32P4_SELECTS_REV_LESS_V3`).
4. **Install.** Each file is fetched and checked against the manifest's SHA-256, then written where the build says
   (bootloader at 0x2000, partition table at 0x8000, the OTA data at 0xf000, the firmware at 0x20000), at 460800 baud
   (as `idf.py flash`), erasing the board first if the owner leaves that ticked (for a new board, or to start afresh:
   the Wi-Fi, the AI services' keys and the page's password go; the card is kept). After each file, the board reports
   the MD5 of what is now in its flash and esptool-js compares it with the file's (`flash/md5.js`).
5. **Start.** The page starts the board on what was written (RTS pulls EN low and lets go, as esptool.py does:
   esptool-js 0.7.1's own reset leaves out the first half, `third_party/esptool-js/PINNED.md`), and says what the
   screen will show: hello, then how to join the board's setup network and open its page.

When something goes wrong it says what to do: another browser (Web Serial is Chrome's and Edge's, on a computer),
another program holding the port, a board that does not answer (BOOT and RESET, another cable), the connection lost
part-way (start over: until it is written whole the board starts as before).

## Publishing it (the owner)

Once, in the repository's settings: **Settings, Pages, Build and deployment, Source: GitHub Actions**.

Then, for each release: **Actions, Flashing page, Run workflow**, with the version (the same one as the update made
for it, `docs/08-updates.md`; empty for a development build). The workflow builds the firmware with that version,
fetches the card's files and checks their SHA-256, makes the site (`tools/make_flash_site.py`) and publishes it at
https://seafire220.github.io/repo-lite/. The page then installs that version.

To look at it locally, from a firmware build:

```bash
python3 tools/make_flash_site.py --out /tmp/site --model build/speech/citrinet256_noisy_int8.mmrt --mocap card/mocap
```

```bash
cd /tmp/site && python3 -m http.server 8090
```

and open http://localhost:8090/ in Chrome or Edge (Web Serial works on `localhost` too).

## Checks

- `tests/flash_page.test.mjs` (node): the page's rules (which chips pass, what is said, progress) and its MD5 against
  RFC 1321's examples and node's own.
- `tools/check_page/flash_check.js` (Playwright, in the **Flashing page** workflow): the page against a stand-in board
  (`tools/check_page/fake_board.js`: a USB-to-UART bridge to an ESP32-P4 answering as its ROM loader and then the
  flasher stub, the parts of the protocol esptool-js uses), with a stand-in build. It is found as an ESP32-P4 v3.1,
  erased, written and each part's MD5 checked, then started; without erasing, what lies between the parts is kept; a
  v1.3 chip is refused with nothing written; a browser without Web Serial, a busy port, a closed list of ports and a
  board that does not answer are each said; the page fits a phone's width.
- Not yet tried: a real board (item 5). The stand-in board follows esptool-js's side of the protocol, not a chip's
  timing; the first real install is the test of that.
