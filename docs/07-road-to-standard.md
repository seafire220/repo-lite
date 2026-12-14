# Lite at Standard's level: the plan

Status: 2026-12-07. What Standard does (its buyer's guide, `docs/28-user-guide.md` in the main project), what Lite
does of it today, and the order for the rest. As with Standard, nearly all of it is built and checked on a
computer first: Lite's stage and core are portable C++ with nothing board-specific, and run in the tests.

## Where Lite stands

- **Characters.** Character Studio Lite makes Lite's characters from a picture (Standard's own steps, unchanged,
  from the pinned copy), from a person's own Inochi2D puppet, or from a Standard character. All eleven test
  characters: built in 3 to 26 seconds each, 0.3 to 1.1 MB, the same arms moving as on Standard
  (`docs/06-real-characters.md`).
- **Animation.** Standard's animation director, rewritten line for line and checked against Standard's recording
  of its own. Every gesture, idle action, mood and state, played on all eleven: no errors, the same stand-ins as
  Standard for gestures a character cannot make, the same list of what each can make, and pictures under one
  colour level (of 255) apart on average (`tools/clip_sheets.py`; results in `docs/06-real-characters.md`). The
  stage announces what a character can do as Standard's does (its `ready` event), for the core to plan with.
- **AI services.** The language models (OpenAI-compatible services and Claude), every voice service Standard has,
  and listening through a service or on the board itself (L-010).
- **Talking.** Standard's conversation, rewritten: what was heard to the model, the reply cut into sentences as it
  streams (its feelings, gestures, timers and alarms), each sentence's sound fetched while the one before plays, the
  mouth's shapes and the gestures on time with the sound, interrupting at once (the button, or the person's voice
  with echo cancellation), failures said with a tone; and taking turns (the listening button, push to talk, the
  time to answer). The speech text, the instructions and the syllable timing match recordings of Standard's own
  exactly. `lite-host converse` plays a whole conversation in real time into a video with its sound, the board's
  own listening model hearing the person and stand-ins for the AI services.
- **Memory, characters, settings.** Standard's memory rewritten (conversations, what it knows, plans to ask about,
  the diary, what each reply is given, the model's work), matching a recording of Standard's own over a fortnight
  step by step; characters opened, checked and installed on the card as Character Studio Lite checks them; the
  settings and keys with Standard's names and checks, matching its store change for change.
- **The settings page.** Standard's API routes with Standard's answers, and the page itself for what Lite has
  (home, characters with the guided persona form, memory, AI services with their tests and lists, the device's
  settings, the password). Standard's own Character Studio sends a character to it unchanged (checked with its
  send code against `lite-host serve`); a browser goes through every section in CI. `lite-host serve` runs the
  page and the whole core on a computer, with the real AI services or a stand-in for them; the page is built into
  the firmware, with the adapter that serves it from the board's web server.
- **The board.** The firmware shows the test character on the screen; it is built for the chip on every push.

## Every Standard feature, and Lite's

Phase 1 is built and checked on a computer now; phase 2 needs the board; phase 3 comes once the device works end to
end. "Not on Lite" says why.

| Area | Standard | Lite now | Lite's plan |
|---|---|---|---|
| **Setting up** | Wi-Fi from a hotspot and a QR card on the screen; the settings page at companion.local | As Standard's (L-015, checked against its recordings): the setup hotspot opened while there is no network, its name, password and a QR code that joins it on the screen, the page's Wi-Fi section to join the home network, a saved network tried again after a power cut, then the address and its QR code on the screen until there is a character; the board's Wi-Fi through its C6 and the clock from the internet, built for the chip | 2: tried on the board (the C6's pins, real networks, a phone on the hotspot); companion.local; Wi-Fi typed on the touch screen |
| **Settings page** | Characters, voices, AI services, memory, your day, updates, backups, licences | Standard's routes and answers for what Lite has, and the page (home, characters, the persona form, memory, your day, AI services with tests, the device with backups, the password, the licences' notices), built into the firmware; `lite-host serve` on a computer | 1: each further section as its feature comes (backgrounds, movement); 2: served over the board's Wi-Fi |
| **Talking** | Listen button, tap, its name (wake word) | The conversation and taking turns, as Standard's, checked with stand-in services; listening through a service or on the board; its name as wake word (L-012), by BabyTalk's phrase scorer on the board's own speech model (any name, no training, no fee), with Standard's words, windows, settings and page, measured on Standard's test phrases | 2: the microphones, echo cancellation, the button and taps; the wake word's speed and hearing on the board |
| **Captions, microphone off shown** | Text and icons over the character | Standard's pictures over the character, drawn alike (checked against 51 of Standard's own): captions turning their pages as the voice goes, what it heard, hints, the microphone-off sign; laid over the character by the stage as Standard's stage lays them | 2: the microphone switch |
| **Asking for things** | Timers, alarms, weather, the time, what it remembers | Timers and alarms asked for in conversation (the model's own actions, as Standard's), ringing through the character; the time, today's special days, the weather and the day's plans in what the model is told | Done |
| **Touch** | Reactions where it is touched, effects (touch edition) | The director's touch reactions; on the board, the touch screen as Standard's button (a press, a hold for the microphone, a long hold for a setup reset; L-017), built for the chip | 1: where a touch lands on the puppet, the reactions and effects, as Standard's touch edition; 2: the touch chip |
| **Characters from a picture, own Inochi2D puppets** | Yes | Yes | Done |
| **Live2D-format models, 3D avatars (VRM)** | Yes | – | Not on Lite: both need a graphics chip (Standard draws them with OpenGL), and the board has none |
| **Who the character is** | Persona, character cards | In the character file | 1: used by the conversation; cards imported by Character Studio Lite |
| **Its voice** | Eight services, voice cloning | The eight services, and cloning a voice from the settings page on ElevenLabs, Cartesia, Fish Audio, Inworld AI or MiniMax, as Standard's (its requests and words, checked against its recording), from a recording of up to 8 MB or the character file's own sample (L-021) | Done |
| **Backgrounds** | A colour, built-in day and night skies, the owner's own picture, drifting a little as the character turns | All of it, as Standard's: the built-in pictures (recorded from Standard's own drawing code, on the microSD card), the owner's own (made upright and small in the page's browser, kept without the camera's details), "auto" by the time of day, festive pictures on special days, a character's own choice; drawn as Standard draws them (the same cover, drift, darkening and fades, checked against Standard's frames) | 2: read from the microSD card by the chip's JPEG decoder |
| **Framing** | The whole figure, waist up, or head and shoulders, the camera easing between them | Standard's three shots, the camera easing between them as Standard's, checked against Standard's frames; chosen for each character on the settings page (L-020), shown from its first frame | 2: the screen held upright as well |
| **Movement settings** | Per character, on the settings page | As Standard's: the character file carries its own (`visual/puppet.map.json`, from a Standard character too), and the settings page sets which of the character's settings each movement uses (reversed, or not used), tries it on the screen and keeps it for that character on the device, laid over the file's own (settings that no longer fit are left out, as Standard's); the temperament and the gestures it makes by itself beside them | Done |
| **Gestures** | The library, recorded with a phone, from video in Character Studio | The library; the stage plays gestures sent to it; gestures recorded with a phone, as Standard's: a QR code and link on the Animation tab, Standard's own recorder page on the phone (MediaPipe runs in the phone's browser, its files given from the microSD card), the movement made into a gesture as Standard makes it (checked against its recording), played on the screen and kept under the name the phone gives | 3: video gestures carried by Character Studio Lite; recording tried on real phones, as on Standard |
| **Copy me, live camera** | From a phone app or the phone's camera | Copy me, as Standard's (checked against its recording): from VTube Studio or MeowFace, or iFacialMocap, on the owner's phone (over the home network's UDP), and from the phone's live camera in Standard's recorder page (over a WebSocket, on the board's web server and `lite-host serve`); copied as a reflection or not, flipped, recentred, recorded into a gesture; the Animation tab's Copy me section; the live camera's HTTPS with a certificate the device makes itself (L-013: mbedTLS on the board, OpenSSL on a computer) | 2: the board's HTTPS runs once the board serves the page, after its clock is set; 3: tried with real phones and apps |
| **Animation tab** | Watch the controls, edit gestures | What the character is doing (the stage's heartbeat: state, feeling, drives, the parts its gestures hold, the budget, its speed; its latest gestures and why), and the gesture editor (change a built-in gesture or add one, try it on the screen, put it back), as Standard's, with its routes and checks; the gestures kept here are given to the stage whenever it starts, told to the language model, and kept in backups; gestures recorded with a phone and Copy me (above) | – |
| **Memory** | Conversations kept, memories, recall by keyword and by meaning; speaking first | Standard's memory, on the card, recall by keyword (matches Standard's recording); speaking first, as Standard's (someone noticed in the room from the sound's loudness alone; its rules checked against Standard's own greet) | Standard's meaning model is 32 MB, too large: the buyer's AI service could give meaning instead |
| **Your day** | About you, weather (own key), good morning, alarms and wake-ups, timers, special days | All of it, as Standard's and checked against its recordings: about you, the weather from the owner's key (OpenWeather or WeatherAPI.com, the town from GeoNames' list), good morning (the first time it hears someone each morning), wake-ups, timers and alarms said by the character, special days, the time zone from the phone; the page's Your day tab | 2: the time from the internet (SNTP), kept by the chip's clock |
| **Clock, photo frame** | While nobody is talking | Both, as Standard's: the clock over the character while nobody is talking (or always), with the date and the weather; the owner's pictures in turn behind the character, a new one every few minutes while nobody is talking | 2: the pictures read from the microSD card |
| **Screen at night, family-safe mode** | Yes | Both, as Standard's: the screen dimmed or dark in its hours once nothing has happened for a while (the stage's veil; the character still while dark), lit again by the button, an alarm or someone talking; family-safe mode, every reply suitable for children whatever the persona says, turned off only with the settings page's password | 2: the backlight |
| **Privacy and keys** | Keys only on the device, never shown again | The clients keep keys out of logs (tested); on the board, the keys in the chip's encrypted NVS (L-016), built for the chip | 2: tried on the board |
| **Software updates** | Signed, with rollback | Standard's rules for an update file (signed manifest, product, newer, contents' SHA-256) read by Lite's own reader, with the same key; looked for twice a day, installed at night or when asked, or a file given on the page; the board's two firmware slots, going back by itself to the one before if the new version does not start; `tools/make_update.py` makes them (`docs/08-updates.md`, L-018) | 2: an update tried on the board |
| **Backup** | Download and restore | Download and restore on the Device tab, as Standard's (its checks, its words); Lite's own kind of backup, made a piece at a time | Done |
| **Licences** | A tab listing everything shipped | `docs/05-licences.md`, served by the page at `/licences` from the firmware | Done |
| **USB to a laptop** | A network over USB | – | 3 |
| **Free voice on the device** | Piper, the default | SVOX Pico, British English (L-014, the owner's choice by ear; Apache-2.0; 1.0 MB on the card, the engine in the firmware), the default as Standard's is: "On this device (free)" on the page, for the device or one character, at the settings' speed; heard as clearly by the board's listening model as Standard's Kokoro | 2: how much of a core it takes on the chip (estimated at about 0.1 s of one core per second of speech) |

## The order

**Phase 1, on a computer (now).**

1. *The stage:* what a character can do (`ready`, done); pictures behind the character (done); the camera's shots
   (whole figure, waist up, head and shoulders: done); captions and status icons; touch reactions and effects; the
   clock and photo-frame scenes; the screen dimmed at night. Each checked against Standard's stage picture by
   picture where Standard draws it.
2. *The core:* the conversation loop (hear, think, speak with the stage, as Standard's `device.py` and
   `conversation.py` do), speech text (tags, emoji, what is said and what is shown), the persona, temperament and
   meaning-based gestures, reading Lite's character file on the device, the settings store, memory on the microSD
   card, your day (the weather, wake-ups, timers and alarms, special days), family-safe mode, backups (all done).
   Checked against stand-in services and Standard's recordings, as Standard's core is.
3. *The settings page:* the API (Standard's routes, so Character Studio's "Send to device" works), then the page
   (both done for what Lite has; each further section comes with its feature).

**Phase 2, on the board.** The screen (portrait as well as landscape, turned by the chip's picture processor),
touch, sound in and out with echo cancellation, Wi-Fi and its setup, the microSD card, encrypted settings, signed
updates, the free listening model loaded from the card (its SHA-256 checked first). Then measured: frames per
second, memory, how well it hears over its own voice, start-up time and power.

**Phase 3, once it works end to end.** USB. (Done ahead of the board: its name as wake word, L-012; the Animation
tab; gestures changed on the device or recorded with a phone; Copy me, with the live camera's HTTPS, L-013.)

## Faults in the picture steps, carried from Standard

Lite plays the rigs Standard's Character Studio makes, so it shows the same known faults (the main project's
`docs/27-character-tests.md`): two arms that move though they should not (t4, f1), a soft smear where a moving arm
was, the blush a soft rectangle on some faces, a faint mouth on a half-turned face (f4), and stray wisps of hair at
a full head turn. They are fixed in the main project's Character Studio; Lite takes the fixes with its next copy of
those files (`tools/sync_shared.py`).
