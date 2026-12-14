# Decisions (Lite)

Lite's own decisions, numbered L-001 and up. The main project's are in its `docs/decision-log.md` (D-001 and up);
those still hold here unless one of these says otherwise.

## L-001 — Lite has its own repository; what both tiers share stays in the main project

- Date: 2026-12-06
- Decision: the Lite firmware lives here (seafire220/repo-lite). Character Studio (with the exporter for Lite's
  puppet file), the character file format, the animation library and the original animation director, the update
  signing setup and the release desk stay in the main project (seafire220/repo). Lite keeps a copy of the files it
  takes from there in `shared/`, with the commit they came from (`shared/SOURCE`); `tools/sync_shared.py` copies
  them again, and the **Shared files** check fails if they were edited by hand.
- Why: Lite is C++ firmware for a microcontroller, with its own tools, tests, outputs and update channel; it
  rewrites Standard's logic rather than sharing its code, so little code is shared, and what is (data and formats)
  has one home. A copy pinned to a commit, checked on every push, is simpler to keep than a git submodule.

## L-002 — The board: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B

- Date: 2026-12-06
- Decision: the prototype board is the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, the option without a camera: 7-inch
  1024x600 IPS touch screen, ESP32-P4 with 32 MB PSRAM, ESP32-C6 for Wi-Fi 6 and Bluetooth, an ES8311 codec and an
  ES7210 dual-microphone chip with echo cancellation, and a speaker connector. About US$49 to 58 from Waveshare
  (2026-12-06), before shipping.
- Why: the owner's rule is the cheapest board that has a microphone. The Guition JC1060P470C is cheaper (about
  US$34 to 45 from Chinese marketplaces), but no published specification lists a microphone on it (its detailed
  page lists only a microSD slot; only community reports describe a single microphone without echo cancellation),
  so it does not meet the rule until a board in hand shows one. The Waveshare is the cheapest board whose
  microphones are confirmed, and its echo cancellation keeps Standard's "interrupt it by speaking" (L-005).
- Sources: https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-7b.htm,
  https://www.atomic14.com/esp32/boards/guition-jc1060p470/,
  https://www.cnx-software.com/2025/05/06/7-inch-esp32-p4-wireless-touchscreen-display-supports-guition-designer-for-lvgl-arduino-and-esp-idf-programming/
- Still to check before ordering: what comes in the box (a speaker or not), and shipping to Australia.

## L-003 — First milestone: the live 2D puppet, with Standard's animation director

- Date: 2026-12-06
- Decision: the first milestone is the 2D puppet (deforming meshes for face, hair and body; swapped pictures for
  eyes, mouths and brows), moved by Standard's animation director rewritten for the chip. Video bodies with a live
  face (for 3D avatars and very heavy 2D models) wait until wanted.

## L-004 — One character file for both tiers; Standard's puppet unchanged

- Date: 2026-12-06
- Decision: Character Studio makes Lite's puppet (`visual/lite.lpup`, about 2 MB) as an extra, lighter copy in the
  same run, carried in the same `.char` file. The Standard puppet it makes is exactly as before: any
  simplification Lite needs (fewer triangles, smaller pictures) is made to Lite's copy only, so no separate
  Character Studio is needed.

## L-005 — Listening: everything Standard has

- Date: 2026-12-06
- Decision: Lite keeps every way of listening Standard has: press to listen (the button, or a tap on the screen),
  with the pause ending the turn or a second press sending it, and the pause setting; the character's name as the
  wake word, for any name, given as text with no training (Standard uses a keyword spotter that takes words as
  text); interrupting it by speaking (the board's echo cancellation, L-002); and the microphone switch.
- For the wake word on the chip, two free candidates are to be tried on the board, for accuracy, speed and licence:
  a port of the model family Standard's spotter uses, and Espressif's speech-command recogniser (MultiNet), which
  also takes phrases as text. Not Espressif's custom wake words (a paid service), and not microWakeWord for names
  (it needs a model trained for each phrase).

## L-006 — The puppet keeps Standard's meshes; the stage draws them in software, checked against Standard's stage

- Date: 2026-12-06
- Decision: Lite's puppet file is Standard's puppet stored small (the main project's D-088 and its
  `docs/40-lite-puppet-format.md`, now `docs/02-puppet-format.md` here): the same meshes, movements, joints and hair physics. The eyes and mouth stay
  meshes too (they already work by fading between open and closed pictures, with small movements), rather than the
  swapped sprites L-003 mentions. The stage is portable C++20 with its own renderer: triangles filled the way a
  graphics card fills them, a strip of rows at a time so a frame goes through a small buffer in the chip's fast
  memory, pictures in 256 colours or 16-bit colour, and the hair's pendulums as Standard's. Each pose of the test
  character is compared with Standard's own stage's picture of it, in the tests on every push.
- Why: the same data worked out by the same rules makes a character look and move the same on both tiers, and
  makes Lite checkable on a computer, frame by frame, before any board arrives. The test characters' 1,900 to 4,100
  triangles cost little next to filling the pixels, so thinning the meshes would lose more than it saves.
- To measure on the board (step 5): frame time at 1024x600 with both cores, and which of the planned speed-ups
  it needs (fixed-point sampling, the chip's vector instructions, skipping unchanged strips).

## L-007 — The firmware uses the board maker's package for the screen, touch and sound

- Date: 2026-12-06
- Decision: the firmware (ESP-IDF 5.5.5 or newer, `firmware/`) takes the board's screen, touch and sound from
  Waveshare's board package for the 7B in Espressif's component registry (`waveshare/esp32_p4_wifi6_touch_lcd_7b`,
  Apache-2.0), with its panel driver (EK79007, Apache-2.0), touch driver (GT911, Apache-2.0) and LVGL (MIT). The
  character is drawn by Lite's own renderer, a strip at a time, straight to the screen; LVGL is there for the
  on-screen controls later.
- Licences: all permissive. The sound driver the package brings in (`espressif/esp_codec_dev`, 1.5.11 and later)
  is under Espressif's modified MIT licence. Checked 2026-12-06 (the owner asked): it allows use, copying, changing,
  distributing and sub-licensing, on two conditions, that the software is used only with Espressif chips (Lite's
  board is an ESP32-P4) and that its copyright notice is kept; it is added to Lite's list of allowed licences on
  those conditions (CLAUDE.md, `docs/05-licences.md`). Unlike the ordinary MIT licence it does not name selling
  copies; shipping it inside a device we sell is distributing it, which it allows. Its earlier versions (1.5.10 and
  before) are Apache-2.0, should the owner's lawyer prefer that.
- Why: the maker's package knows the board's wiring (pins, the panel's start-up sequence, the codecs), which
  cannot be checked without the board; using it keeps the first firmware close to working when the board
  arrives. The GitHub build checks that the stage and core compile for the chip on every push.

## L-008 — Character Studio Lite: Lite's own version of Character Studio, and Lite's own character file

- Date: 2026-12-06
- Decision: replaces L-004. Lite's characters are made by Character Studio Lite (`studio/` here), a separate version
  of Character Studio, from a picture (Character Studio's own steps, run unchanged from the pinned copy in
  `shared/`), from an Inochi2D puppet someone rigged themselves, or from a character Standard's Character Studio
  made. It writes Lite's own character file (`NAME-lite.char`, `docs/03-character-file.md`). Standard's Character
  Studio, its character files and its devices are as they were: nothing in the main project changes for Lite (its
  D-089). Lite's puppet format, its test character and the tools that record Standard's behaviour for Lite's checks
  moved here from the main project.
- Why: the owner's choice: two versions of Character Studio, one per tier, and the main project unaffected by Lite.
  One file for both tiers had changed Standard's Character Studio and devices for Lite.

## L-009 — People's own Inochi2D puppets on Lite, drawn as Standard draws them

- Date: 2026-12-06
- Decision: Lite plays every Inochi2D puppet Standard plays, not only those Character Studio rigs from a picture.
  Lite's puppet file goes to format 2 (`docs/02-puppet-format.md`): settings with two axes, bindings to the nearest
  key, settings that change the drawing order, joints locked to the root, masks and dodge masks, every blend mode
  Standard has, tints and screen tints, and composites. Character Studio Lite reads a puppet with its own reader
  (`studio/inochi.py`), which works it out by Standard's renderer's rules, and refuses (with Standard's reason) or
  leaves out (and lists) exactly what Standard does; Lite's stage maps its controls to Inochi2D's two-axis names
  as Standard's does. Format 1 files are not read; Character Studio Lite makes them again.
- Why: the owner asked for the animation to be tested with real characters, including ones people rigged
  themselves; format 1 refused nearly every hand-made puppet (two-axis settings and masks are everywhere in
  Inochi2D's rigs). Following Standard's rules, quirks included, keeps a character looking the same on both
  tiers. The one fault of Standard's once not followed (the background lost after a composite) has been fixed in
  the main project (`docs/04-following-standard.md`).
- Checked: `docs/06-real-characters.md`: the eleven picture-made test characters and Inochi2D's example model Aka,
  still and through a whole conversation, side by side with Standard's stage; and a made-up hand-rigged character
  (`fixtures/rig/`) in Lite's tests against Standard's own pictures of it.

## L-010 — Voices and listening: Standard's services, and free listening on the board

- Date: 2026-12-06
- Decision, voices: Lite speaks with every voice service Standard has, with the buyer's own key: ElevenLabs,
  Cartesia, Fish Audio, Inworld AI, MiniMax, Deepgram, Google Cloud, and OpenAI's speech API with any service or
  computer that speaks it (a voice server on the buyer's own computer is free). Each is asked for 16-bit sound at
  24 kHz, so the board plays it as it comes with no decoder (`core/src/lite/core/voice.*`). Cloning a voice comes
  with the settings page, as on Standard. A free voice on the board itself is still open: Standard's (Piper, with
  espeak-ng) is too heavy for the chip and GPL; BabyTalk's sanoTTS voices would fit but parts of them are GPL-3.0
  until their author says otherwise; CMU Flite (BSD-style) fits and is free but sounds robotic. To decide with the
  owner once the board is here. (Decided in L-014: SVOX Pico, British English.)
- Decision, listening: two ways, the buyer's choice. On the board, free and private, with no key: BabyTalk's
  speech-to-text (github.com/tlack/babytalk, MIT, pinned in `third_party/babytalk/`; its model is NVIDIA's
  Citrinet-256, CC-BY-4.0, which needs only credit), English only and of basic accuracy. Lite runs it through its
  own wrapper (`core/src/lite/core/onboard.*`), the same code on the board and in the tests. Of BabyTalk's four
  models, the 8-bit one fine-tuned for real rooms (9.8 MB) is Lite's: on the four test sentences
  (`fixtures/speech/`) it gets 23 words in 100 wrong, against 35 for the plain 8-bit model and 47 for the 4-bit one
  (two of the four sentences heard exactly). It is kept on the microSD card and loaded into memory when the board
  starts (too large for the flash beside two firmware slots). Its author measures about 0.3 s for 2 seconds of
  speech on the P4; here, on a computer, 0.1 to 0.35 s a sentence. It also scores any phrase given as text, so it
  is a candidate for the wake word too (L-005).
  Through a service, any OpenAI-compatible transcription service (`core/src/lite/core/listen.*`, as Standard's):
  Groq's Whisper, free with the buyer's own free key (the best free choice: a free Groq account allows about two
  hours of speech an hour, by third-party reports), OpenAI's, or a Whisper server on the buyer's own computer.
- Not chosen: esp32-pie-asr (github.com/BoumedineBillal/esp32-pie-asr, Apache-2.0; Banafo's Kroko model,
  CC-BY-SA 4.0), which is far more accurate (4.3 words wrong in 100) and streams as one speaks, but needs 27 of the
  board's 32 MB of memory and both cores while it listens, leaving too little for the character. To look at again
  if a board with more memory is chosen. Whisper and Moonshine (Standard's on-device recogniser) are too large for
  the chip.
- Why: the owner asked for Standard's voice services on Lite, and for a free way to listen if one could be found,
  else a service with the buyer's own key: both are here.

## L-011 — The owner's day and backups, as Standard's

- Date: 2026-12-12
- Decision, the day: Lite's day is Standard's, ported and checked against recordings of Standard's own code
  (`tools/record_standard/record_day.py`, `record_weather.py`): special days, the time in words, wake-ups, timers
  and alarms said by the character, and the weather from the owner's own key (OpenWeather or WeatherAPI.com), with
  towns from the main project's GeoNames list (CC BY 4.0, credited on the page as Standard credits it). The board has
  no time zone database, so Lite keeps IANA's two tables (`third_party/tzdata/`, public domain) for the guesses
  Standard makes from them (the weather's place until a town is chosen, the units, a 12- or 24-hour clock), and the
  page sets the device's zone from the phone's (Lite's own setting, `timezone`). Accented names are folded with a
  table made from Python's Unicode data (`core/src/lite/core/fold_table.inc`, 2,483 characters; its Unicode
  notice is kept) in place of Unicode's full tables, which the chip does not have. Speaking first and its morning
  hello are Standard's too: someone is noticed from the sound's loudness alone (nothing recorded or sent), and the
  rules are checked against Standard's own `greet`.
- Decision, backups: Standard's backup with what Lite has (no animations of its own or background pictures yet), named
  as Lite's (`"product": "companion-lite"`), so neither kind restores on the other device: their characters differ.
  A backup is made and sent a piece at a time (chunked), so it never has to fit in the board's 32 MB at once, only
  its largest file does; its files are deflated as Python's zipfile does, by miniz's compressor, now built for this
  (miniz's own archive writer stays out; Lite's writer streams, miniz's does not). A restore reads the upload in
  memory; on the board, large uploads (backups, character files) are to be kept on the card first, with the
  board's parts.
- Why: the owner asked for Standard's everyday features on Lite. Following Standard's code and its words, checked
  against its recordings, keeps the two devices alike for the buyer, and the page and Character Studio work with
  both.

## L-012 — The wake word on the board's own speech model

- Date: 2026-12-12
- Decision: of L-005's two candidates, neither: the wake word runs on the speech model the board already has for
  listening (BabyTalk's Citrinet-256, L-010), with BabyTalk's own phrase scorer (`third_party/babytalk/stt/kws.*`,
  MIT), which scores the model's output against the words' spellings. Any name works, given as text, with no
  training, no fee and no second model in the board's memory. While nobody is talking with the character, the
  room's sound is cut into utterances as for speaking first (speech-like sound, ended by 0.6 s of quiet or at 8 s),
  and each is run through the model once and scored (`core/src/lite/core/wakeword.*`); the device's behaviour around
  it is Standard's (`device.py`'s `_woken`, `hear` and its windows: "hey Mika, what time is it?" in one breath is
  answered at once, the words taken off; the words alone, and it listens 8 s for the request; after a reply, 10 s
  for a follow-up), and so are the settings, the page's controls and what the page shows. Standard's rules for the
  words (`clean`, `phrases`, `after_wake`, difflib's similarity) are ported and checked against its own code
  (`tools/record_standard/record_wakeword.py`), clean with a second table from Python's Unicode data
  (`wake_table.inc`, 1,888 characters, the same notice as the folding table's). One difference Standard does not
  need: an utterance is scored once it ends, so whether a request came with the words is told by where the words
  ended in it (at most 0.26 s follows the words alone in Standard's test phrases, at least 0.54 s begins a question
  after them; the cut is at 0.4 s): a request is sent to be recognised only when there is one.
- How readily it hears them: the score it wakes from, low −6, normal −10, high −14 (BabyTalk's score: 0 when the
  words are the model's best reading of the sound). Chosen with `tools/wake_check.py`, which makes Standard's own
  test phrases (its `core/tools/wake_check.py`: Standard's voice, 40 of its speakers, room noise, and 16 minutes of
  everyday sentences with near misses such as "hey Mike" and "hi Mia") and listens to them as the board does:

  | Words | Low | Normal | High | Woken by everyday speech (normal) | Standard (normal) |
  |---|---|---|---|---|---|
  | hey/hi/hello Lucy | 94% | 98% | 99% | never | 96%, never |
  | hey/hi/hello Oliver | 82% | 93% | 98% | never | 81%, never |
  | hey/hi/hello Mika | 27% | 51% | 72% | only by "hello Micah" (at high, "hi Mia" and "Mika is my favourite character" too) | 66%, only by "hello Micah" |

  Names spelt as they sound in English are heard as well as Standard hears them or better; a name the model writes
  another way ("Mika" heard as "maka", "meika") less well, so the page says, as Standard's does, that names with
  clear consonants work best, and the owner can type words as they sound ("hey meeka") or set it to hear more
  readily. Extra spellings made up for each name were tried and helped "Mika" a little (to 59%), not enough to guess
  them for every name. On this computer listening took 5% of one core over the whole sound; on the board BabyTalk's
  author measures about 0.3 s for 2 s of speech, and it runs only on speech-like sound while the character is idle:
  to be measured on the board (phase 2).
- Not chosen: a port of Standard's spotter (sherpa-onnx's zipformer transducer, 3.3 million parameters: a second
  model and its runtime on the chip, for no better accuracy on clear names), and Espressif's MultiNet (its English
  model is trained on commands; names would need its phonetic spelling, and it is Espressif's licence only).
- Why: the owner asked for Standard's features on Lite; this gives the wake word with what the board carries already,
  free and private, and keeps Standard's behaviour.

## L-013 — The live camera's HTTPS: the device's own certificate, made with each platform's TLS library

- Date: 2026-12-12
- Decision: as Standard's `tls.py` (a phone's browser lets the recorder page use its camera live only over a secure
  connection, so the device makes its own self-signed certificate the first time the owner turns the live camera on,
  to the rules phones apply: P-256, SHA-256, at most 825 days, its names and address in subjectAltName, for server
  authentication, made again a month before it runs out, and serves only the phone's pages over it), but without
  Standard's `openssl` command, which neither the board nor a plain computer build has. The core keeps Standard's
  rules (`web.*`: when it starts and stops, what the page shows, the links phones are given, the phone's pages alone
  over it, on again at start-up); the server around it makes the certificate and talks TLS: on the board, ESP-IDF's
  mbedTLS and its HTTPS server on port 443 (`firmware/main/tls.*`, `web_server.*`); on a computer, OpenSSL
  (`host/tls.*`, `lite-host serve --tls-port`, 8443 by default), when it was there to build with. Both are
  Apache-2.0. The key stays in the settings folder on the card; backups never hold it.
- Why: the same behaviour as Standard's on both, with the libraries each already has; nothing new in the firmware
  beyond ESP-IDF's own parts.
- Checked: the core's rules with a stand-in (`tests/test_gestures.cpp`); on a computer, the certificate against the
  rules and a real TLS connection (`tests/test_live_motion.cpp`), the page's switch and the recorder over HTTPS in a
  browser (`tools/check_page/check.js`), and Copy me from Chromium's stand-in camera over a secure WebSocket with
  MediaPipe itself (`tools/check_page/record_check.js --camera ... --https`). On the board, built (the firmware's CI);
  it runs once the board serves the page (phase 2), and needs the clock set from the internet first.

## L-015 — Setting the board up, as Standard's: its Wi-Fi, a setup hotspot, cards on the screen, the clock

- Date: 2026-12-13
- Decision: the board is put on Wi-Fi as Standard's device is (its network.py and device.py's network_watch and
  join_wifi): with no network 40 seconds after starting, it opens its own setup hotspot ("Companion-" and the end of
  its serial, an eight-digit password) at Standard's address, 10.42.0.1, and its screen says how to join it and shows
  a QR code that joins it; the owner picks their home network on the settings page's Device tab (Standard's Wi-Fi
  section and routes, `/api/wifi`); with a network joined before (after a power cut, when the router is slower than
  the device) the hotspot closes every three minutes to try it again, unless someone is using the page through it.
  Then the screen shows how to reach the settings page (its address, and a QR code) until there is a character.
  Checked against Standard's recordings: the networks listed, what is said before joining, the hotspot's name
  (`fixtures/wifi.json`), and the cards on the screen, word for word, drawn alike and with the QR codes module for
  module (`fixtures/cards/`; Lite makes the Python qrcode package's choice of mask, `core/src/lite/core/qr.*`).
- The board's side (`firmware/main/board_wifi.*`): ESP-IDF's Wi-Fi, which the ESP32-P4 does through the board's
  ESP32-C6 (Espressif's esp_wifi_remote and ESP-Hosted, Apache-2.0, over SDIO with the pins of Waveshare's P4 Wi-Fi 6
  boards, to be checked on the 7B); the network joined kept in the chip's flash, never in a backup; the clock set from
  the internet (SNTP) once a network answers, and its time zone given to the C library as a POSIX rule from tzdata
  (`core/src/lite/core/posix_zones.inc`, `tools/make_posix_zones.py`: each of the 418 zones gives the same local times
  over 2027 as tzdata's own tables).
- Where Lite differs, on purpose: when a join fails, Standard opens its hotspot again with a new password, which
  drops the phone the owner is using; Lite keeps the hotspot that is open. Lite's hotspot card has no line about a USB
  connection (it has no USB network yet, phase 3). On Lite's screen held on its side, where Standard's upright card
  does not fit, the card's text stands on the left and its QR code on the right.
- Left for the board: that the C6 answers on those pins, joining real networks, and the hotspot seen from a phone.

## L-016 — The buyer's keys in the chip's encrypted flash; the board's own HTTP client

- Date: 2026-12-13
- Decision: on the board, the buyer's keys (and the Wi-Fi network joined) are kept in the chip's NVS, encrypted with
  ESP-IDF's NVS encryption, HMAC scheme (`firmware/main/board_secrets.*`, `firmware/sdkconfig.defaults`): its keys
  are derived by the chip's HMAC peripheral from a secret the chip makes at its first start and burns into eFuse key
  block 5, where no program can read it, so the keys cannot be read off the flash chip. **Burning it is permanent**
  (it is how the chip protects a secret; blocks 0 to 4 stay free for flash encryption and secure boot later). Kept as
  one small JSON object, never in a backup (backups take what they list, as before) and never logged.
- The AI services are reached with ESP-IDF's HTTP client (`firmware/main/board_net.*`), its HTTPS checked against the
  certificate authorities in ESP-IDF's bundle (Mozilla's list), each reply's bytes handed on as they come and stopped
  between pieces when the conversation stops; TLS's buffers in PSRAM.
- Left for the board: the first start (the secret burnt, the store made), keys kept across restarts, the services
  reached over the home network.

## L-017 — The device on the board: its start, its sound, its touch screen as the button

- Date: 2026-12-13
- Decision: the firmware is now the whole device (`firmware/main/main.cpp`), started as `lite-host serve` starts it on
  a computer, with the board's parts in place of the computer's: the chip's encrypted flash for the keys (L-016); the
  microSD card for everything else (`board_card.*`: FAT32 with long names, the device's own files in `lite/`, the
  listening model read into memory with its SHA-256 checked first; with no card the screen says so); Wi-Fi through
  the C6 (L-015); the stage drawing the active character a strip at a time, loaded again when it changes, with the
  pictures behind it decoded by the chip's own JPEG decoder (`board_picture.*`); the settings page and the live
  camera's HTTPS (L-013). Each firmware slot is now 7.5 MB (the firmware is 6 MB, its fonts, towns and page built in).
- Sound (`board_sound.*`): the ES8311's speaker and microphone share one clock, so both run at the voices' 24 kHz and
  the microphone is brought down to the listener's 16 kHz (`Downsampler`, core: speech tones kept, what would fold
  back from above 8 kHz taken away). Echo cancellation is not there yet: while the character speaks, only the button
  interrupts it (as with Standard's "voice_interrupt" off, its default).
- The board has no button: its touch screen stands in for Standard's (`board_touch.*`), touching anywhere being the
  button going down and letting go being it let go, with Standard's rules for a hold, now in the core
  (`Device::button_down`, `button_up`: a press; from 2 s the microphone off or on; from 7 s nothing; from 12 s a setup
  reset, the Wi-Fi and the page's password forgotten and the device starting again), the hints on the screen saying
  what letting go will do. Where on the character a touch lands (Standard's touch edition) comes later.
- An upload is read into memory (PSRAM) and refused with a message, not a crash, when it would not fit with the work
  done on it.
- Left for the board: all of it run there (item 5: frames, memory, sound, touch, start-up time).

## L-014 — The free voice on the board: SVOX Pico, British English

- Date: 2026-12-12
- Status: decided by the owner ("Pico British", 2026-12-12), after listening to the samples. L-010 had left the free
  voice open, to decide with the owner. The permissive candidates small enough
  for the chip are now measured side by side (`tools/free_voice_check.py`; samples on a listening page for the
  owner): CMU Flite 2.2's voices (BSD-style; kal, slt, rms, awb) and SVOX Pico (Apache-2.0; British and American
  English), next to Standard's Kokoro voice, which cannot come (its English reader is espeak-ng, GPL, and the model
  is far too large).
- Measured, on the four test sentences (36 words) and a morning greeting: every candidate is as clear to the board's
  own listening model as Kokoro (Kokoro 6 words wrong; Flite slt 2, rms 4, kal 6, awb 7; Pico British 4, American 6).
  Processor time per second of speech here, about 25 times more on the board's core: Flite kal 1 ms, Pico 4 to 5 ms,
  Flite slt, rms and awb 11 to 15 ms (so about 0.1 s of one core per second of speech for Pico on the chip, 0.3 s for
  Flite's newer voices). Size with the engine: Pico 1.3 MB (British) or 1.7 MB (American); Flite about 5 MB.
- Proposed: Pico, British English as the board's free voice: the lightest of the newer-style voices (it leaves the
  other core to the character), small, Apache-2.0 (its language files come without the material they were made
  from, which is why Debian files Pico as non-free; the licence allows shipping them). Flite's slt, the clearest to
  the machine, if the owner prefers its sound. A machine's ear measures clarity only: the choice is made by
  listening.
- Done: Pico's engine is in the firmware (`third_party/svox_pico/`, Android's source, unchanged) and its British
  English files on the microSD card (`card/voice/`, 1.0 MB). It is the device's voice until the owner chooses a
  service, as Standard's own is (the settings' voice service "local", Standard's default; "On this device (free)"
  on the page, for the device or one character). It speaks through the same path as the voice services
  (`core/src/lite/core/pico_voice.*`): its 16 kHz sound resampled to 24 kHz as it comes, the mouth and syllables
  timed on it as on any voice, stopped at once when interrupted. Checked (`tests/test_pico_voice.cpp`): 4 of the
  36 words heard wrong by the board's listening model, as measured when it was chosen; the voice's speed setting is
  Pico's own; its stack goes no deeper than 7.6 KB (the voice's thread has 16 KB); 2.5 MB of working memory, in
  the board's PSRAM. Its notice is in `docs/05-licences.md`. Left for the board: how much of a core it takes there
  (estimated above).

## L-018 — Signed updates, as Standard's: the same key and rules, the board's two firmware slots

- Date: 2026-12-14
- Decision: Lite takes Standard's software updates (the main project's `core/companion/updates.py`, `docs/32-updates.md`)
  for its firmware (`core/src/lite/core/updates.*`, `docs/08-updates.md`). An update is Standard's kind of file, a tar
  of `manifest.json`, `manifest.sig` and, on Lite, `firmware.bin`, checked by Standard's rules and in its words:
  signed with the maker's Ed25519 key (the same key as Standard's, `shared/device/config/update-key.pem`, built into
  the firmware), for this product (`companion-lite`; a Standard device's update is refused as "for the Raspberry Pi
  device"), newer than what is installed, holding only what an update holds, the firmware the SHA-256 in the signed
  manifest names. Lite adds one rule: the firmware must say it is the version described (its app description), as
  the board reports that version once it runs.
- The signature is checked with TweetNaCl (public domain, `third_party/tweetnacl/`): mbedTLS has no Ed25519, and
  TweetNaCl is one small file. The tests check it against RFC 8032's examples and against a file made by the release
  tool, whose signature Standard's own `ed25519.py` makes.
- As Standard: looked for twice a day at the update address (the latest release's `latest.json` of
  seafire220/update-repo-lite; GitHub's 404 until the first is published means up to date), the first look 10 to 20
  minutes after starting so devices do not all ask at once; fetched to the card; installed at night (2 to 5 am) when
  nobody has talked for half an hour, or when the owner asks on the page; or a file the owner gives on the page. The
  page's section and routes are Standard's. Unlike Standard, a version that did not start is not installed again by
  itself each night (the owner can still install it by hand).
- The board (`firmware/main/board_updates.*`): the firmware is written into the slot not running and started from;
  ESP-IDF's start-up, with rollback on, goes back to the slot before by itself if the new version stops before it has
  run for 30 seconds; the next start then says so on the page, in Standard's words. "Go back to the previous version"
  starts the other slot when it holds an older version. An update file is written to the card as it arrives (the
  board's server asks the core where: `Web::spool`), not held in memory. The board's HTTP client now follows a GET's
  redirects (GitHub sends a release's files from elsewhere), sending nothing on but Accept and User-Agent.
- The firmware's version is given when a release is built (`LITE_VERSION=2026.12.14 idf.py build`); any other build is
  "0", a development copy. `tools/make_update.py` makes the update and its `latest.json` from that build, signing with
  the owner's private key (`~/companion-signing`, Standard's), which never goes into this repository, a device or
  GitHub.
- Left for the board: an update installed and gone back from on the board itself.

## L-019 — A page that sets up a board from Chrome or Edge, on esptool-js, checking the chip first

- Date: 2026-12-14
- Decision: a new board is set up from a web page (`flash/`, `docs/09-flashing.md`): the microSD card's files as one
  zip, and the firmware written over a USB cable from Chrome or Edge (Web Serial), published to GitHub Pages by the
  **Flashing page** workflow, run by hand with the version to build.
- Lite's own page on **esptool-js** (Espressif's flasher for the browser, Apache-2.0, its own bundle pinned in
  `third_party/esptool-js/`), rather than ESP Web Tools (Apache-2.0, built on esptool-js): ESP-IDF 5.5 builds for
  ESP32-P4 revision v3.1 and later, which v1.x chips cannot start, and Waveshare does not say which revision the 7B
  carries. The page reads the chip's revision and refuses, in plain words and before writing anything, a chip the
  firmware's image headers say it does not run on; ESP Web Tools would write it, and the board would not start.
- Each file is checked against the manifest's SHA-256 before it is sent and against the board's MD5 after it is
  written. The page starts the board itself afterwards, as esptool.py does: esptool-js 0.7.1's hard reset leaves out
  pulling EN low, so the board would stay in the flasher (found by the page's check, whose stand-in board counts the
  starts).
- The page is checked in a browser against a stand-in board that answers esptool-js as the chip's loader and flasher
  do, so the real esptool-js runs the whole install in CI; a real board remains to be tried (item 5).
- Left open: which chip revision the owner's 7B has (the page shows it on connecting). A v1.x board would need a
  build of its own, and updates for it (a second product, or the revision in the manifest).


## L-020 — How much of a character shows is chosen for each character, as Standard's 3D avatars' shot

- Date: 2026-12-14
- Decision: the settings page's character editor has a **Show** choice (Whole body, Head to thighs, Head and
  shoulders), kept for each character on the device (`shot` in its `device.json`; `PUT /api/characters/{id}/shot`,
  refused in Standard's words, "shot is one of: upper, bust, full"). Standard offers the same three shots, with the
  same names and labels, for its 3D avatars only; Lite has no 3D avatars, and its stage frames its 2D characters with
  Standard's shots (Standard's stage frames a 2D character the same way when told, `fixtures/shots/`), so Lite offers
  the choice for them.
- The whole figure until something else is chosen, as Standard shows a 2D character (Standard's 3D avatars start at
  Head to thighs).
- A character is shown at its shot from its first frame (the stage told before it draws, as Standard's stage takes
  `--shot`); a change on the page is sent at once, and the camera eases there, as Standard's.
- Left open: the board's screen held upright (a portrait screen frames the same shots differently), which needs the
  board.

## L-021 — Voice cloning as Standard's, from a recording of up to 8 MB

- Date: 2026-12-14
- Decision: the settings page clones a voice for a character as Standard's does: the same five services
  (ElevenLabs, Cartesia, Fish Audio, Inworld AI, MiniMax), the same route (`POST /api/characters/{id}/voice`), requests,
  checks and words, from a recording sent from the page or the character file's own sample (`voice/sample.wav`); the
  new voice is kept as the character's, in the buyer's own account on the service. Lite's requests are checked against
  Standard's own, sent to a stand-in for the services (`tools/record_standard/record_cloning.py`).
- The device sends a recording of up to **8 MB**, whatever the service takes (12 to 20 MB): the recording is held in the
  board's memory with the request made from it (Inworld's as base64, a third larger again). The services ask for 10
  seconds to a few minutes of clear speech: a minute is under 6 MB as a WAV file, far less as MP3. A larger one is
  refused in plain words before anything is sent.
- Left open: tried against the real services with the owner's keys (cloning costs credit on some of them).
