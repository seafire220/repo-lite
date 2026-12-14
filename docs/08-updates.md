# Software updates

Lite updates its firmware as Standard updates its software (the main project's `docs/32-updates.md`): signed by the
maker, looked for twice a day, installed at night or when the owner asks, and gone back from by itself if the new
version does not start. Decision L-018; the code is `core/src/lite/core/updates.*` (the rules, the page's side) and
`firmware/main/board_updates.*` (the board's two firmware slots).

## What an update is

One file, `companion-lite-<version>.update`: a tar holding

| File | What it is |
|---|---|
| `manifest.json` | The description: `format` 1, `product` `companion-lite`, `version`, `min_version` (or ""), `created`, `notes`, `firmware_sha256`, `firmware_size`, `commit` |
| `manifest.sig` | The maker's Ed25519 signature of `manifest.json`, with the key Standard's updates are signed with |
| `firmware.bin` | The new firmware, as ESP-IDF builds it (`firmware/build/lite.bin`) |

The signed manifest names the firmware's SHA-256, so the signature vouches for every byte. A device takes an update
only if it is signed with the maker's key (its public half, `shared/device/config/update-key.pem`, is built into the
firmware), is for `companion-lite` (a Standard device's update is refused, as for "the Raspberry Pi device" or "a TV
box"), is newer than the version installed (and that is at least its `min_version`), holds nothing else, its firmware
is the one the manifest names, and that firmware says it is the version described. Each refusal is said in
Standard's words, on the settings page.

Versions are numbers with dots, compared as numbers (`2026.12.14`, then `2026.12.14.1` for a second the same day).
A firmware built without a version is "0", a development copy: every published update is newer.

## How a device gets one

- **Looked for**: twice a day, at the update address, the latest release's `latest.json` of
  [seafire220/update-repo-lite](https://github.com/seafire220/update-repo-lite) (`{"version", "url", "sha256", "size",
  "notes"}`, the url beside it). The first look is 10 to 20 minutes after the device starts, at a different time on
  each device. Until the repository has a release GitHub answers 404, which means up to date.
- **Fetched**: to the card (`lite/updates/` on it), its SHA-256 checked against `latest.json`, then the update checked
  by the rules above. One update waits at a time.
- **Installed**: at night (2 to 5 am, the device's time zone) when nobody has talked to the character for half an
  hour, if the owner leaves "Install them at night" on; or when the owner presses *Install the update* on the page
  (Device, Software). The update is checked again, the firmware written into the board's other slot (checked again
  by ESP-IDF as it would be at start-up), the screen says "Installing version …", and the board starts again on it.
- **Kept, or gone back from**: once the new version has run for 30 seconds, it is kept. If it stops before that, the
  board's start-up goes back to the slot before by itself (ESP-IDF's rollback), and the page says "Version … did not
  start properly (it stopped before it was running), so the device went back to …". That version is not installed
  again by itself (Standard would try each night); the owner can still install it from the page.
- **Going back by hand**: *Go back to the previous version* on the page, when the other slot holds an older version:
  the board starts again on it.
- **Without internet**: choose an update file on the page (Device, Software). It is written to the card as it
  arrives, checked, and then installed as above.

The page's section and routes are Standard's (`GET /api/update`, `POST /api/update/check`, `/install`,
`/rollback`, `PUT /api/update/file`, `/settings`), with `doing` added to the status ("downloading" or "installing").

## Making and publishing one (the owner)

1. Build the firmware with its version:

   ```bash
   cd firmware && LITE_VERSION=2026.12.14 idf.py build
   ```

2. Make the update from it, signed with the private key in `~/companion-signing` (the same key as Standard's; it
   never goes into this repository, a device or GitHub):

   ```bash
   python3 tools/make_update.py firmware/build/lite.bin --notes "What is new"
   ```

   It refuses a firmware without a version, one that is not Lite's, one too large for a slot (7.5 MB), and a private
   key that is not the one devices check against. It writes `dist/companion-lite-2026.12.14.update` and
   `dist/latest.json`. Signing needs only Python (Standard's `ed25519.py`, pinned in `shared/device/`).

3. Publish both files as a release of seafire220/update-repo-lite (the repository is to be made, public, as
   Standard's update-repo is). Devices find it within half a day; an update file can also be given to a device on
   its page.

## Checks

`tests/test_updates.cpp`: the signature check against RFC 8032's examples; the maker's key read from its PEM; a file
made by `tools/make_update.py` (`fixtures/updates/`, made by `tests/make_update_fixture.py` with a key made for it and
thrown away) taken with its key and refused with the maker's; every refusal in Standard's words; looking, fetching,
installing, keeping, going back and what the page says after each, with a stand-in network and board; the page's
routes; the nightly step. On the board itself, an update installed and gone back from is still to be tried (item 5).
