# Lite's core

The conversation, rewritten from the main project's Python core (`core/companion/`) for the chip, in portable
C++20 with nothing board-specific: the same code runs in the tests on a computer and in the firmware.

| File | What | From Standard's |
|---|---|---|
| `src/lite/core/planner.*` | The speech planner: each sentence's syllables and mouth shapes (from the spelling: Lite never uses espeak-ng, which is GPL), its clauses, and the movements that go with its meaning (a nod on "yes", a tilt at a question, a wave on hello), within a budget; the feeling its words suggest | `performance.py` (Planner, guess_feeling) |
| `src/lite/core/pyrandom.hpp` | Python's random numbers (the Mersenne Twister, as CPython seeds and draws it), so the planner chooses as Standard's does | Python's `random` |
| `src/lite/core/llm.*` | The language model's client: requests for OpenAI-compatible services (OpenAI, Groq, OpenRouter, Gemini, a server on the owner's computer) and for Claude (Anthropic's Messages API), and their replies streamed in as server-sent events; reasoning models' thinking left unsaid; errors in the owner's words. No network inside: the board's HTTP client carries the requests | `providers.py`, `anthropic_llm.py` |
| `src/lite/core/voice.*` | The character's voice: every voice service Standard has (ElevenLabs, Cartesia, Fish Audio, Inworld AI, MiniMax, Deepgram, Google Cloud, and OpenAI's speech API with any service or computer that speaks it), each asked for 16-bit sound at 24 kHz and streamed as it comes (raw, base64 lines, hex events or a WAV, as each sends it), and each service's list of voices to choose from | `providers.py` (the `*TTS` classes) |
| `src/lite/core/pico_voice.*` | The board's own voice, free and with no network: SVOX Pico's British English (`third_party/svox_pico/`, its files on the card's `voice/`), the device's voice until the owner chooses a service, as Standard's own is; a sentence at a time at the settings' speed, Pico's commands kept out of what it is given, its 16 kHz sound resampled to 24 kHz as it comes (three samples for two, through a windowed-sinc filter), stopped at once when interrupted | `providers.py` (`LocalTTS`: Standard's is Piper, too large for the chip and GPL through espeak-ng; L-014) |
| `src/lite/core/listen.*` | Listening through a service: a recording sent as a WAV file to any OpenAI-compatible transcription service (Groq's, free with the buyer's own free key; OpenAI's; a Whisper server on the buyer's computer), its words read back | `providers.py` (`OpenAICompatibleSTT`) |
| `src/lite/core/onboard.*` | Listening on the board itself, free and private: BabyTalk's speech-to-text (`third_party/babytalk/`), its model mapped wherever it lies (on the board, loaded from the microSD card), the same steps on the board and in the tests | Standard's on-device recogniser (Moonshine) is too large for the chip; L-010 |
| `src/lite/core/speech_text.*` | A reply streamed in pieces, cut into sentences with their feelings ([happy]), gestures, timers, alarms and searches; what is said aloud (no markdown or emoji); the speaking rules the model is given; family-safe softening; a persona's greeting | `speech_text.py`, `family.py`, `characters.py` |
| `src/lite/core/syllables.*` | Where each syllable is heard in a sentence's sound, over all of it or as it streams in, so each mouth shape comes on time | `performance.py` (syllable marks) |
| `src/lite/core/prompt.*` | The model's instructions: the persona, the rules, the time, today, what it remembers | `conversation.system_prompt` |
| `src/lite/core/conversation.*` | The conversation: what was heard to the model, its reply cut into sentences as it streams, each sentence's sound fetched while the one before plays, its feelings, gestures and syllables sent to the stage as they are heard, timers and alarms to the device, a web search for models without their own, interrupting at once, failures said with a tone, fixed lines and the greeting, the feeling calming after a reply. Standard's asyncio tasks are threads here (the model's writer, the voice's fetcher with a pump for each sentence, the player), joined by queues (`channel.hpp`) | `conversation.py` |
| `src/lite/core/listening.*` | Taking turns: the microphone's frames to the speech detector while listening is on, what was said recognised and replied to, push to talk, the button interrupting, the person's voice interrupting (with echo cancellation), the time to answer after speaking first; someone noticed in the room while nobody is talking with it (speech-like sound from its loudness alone, for speaking first); its name heard (the wake word), with Standard's windows | `device.py` (button, listen loop, `hear`) |
| `src/lite/core/audio.*` | The speaker: sound played in real time, its loudness moving the mouth at the moment it is heard, markers run as the sound before them is heard; the notice tone; the speech detector | `audio.py` |
| `src/lite/core/stage_link.*` | The commands to the stage, Standard's own JSON lines, and what the stage says the character can do; on the board, a queue the drawing task empties each frame | `stage_link.py` |
| `src/lite/core/memory.*` | What a character remembers, on the microSD card: the recent turns and every turn ever said, the conversations that ended (a goodbye, 20 quiet minutes, a new day) with titles and summaries, what it knows (a short sentence each, with a category, how much it matters, its date), plans to ask about once their day has come, a diary, the owner's notes; what each reply is given, within the model's room; the model's work in the background (summing up, changing the memories, the diary). Recall by the words (Standard's recall by meaning needs a 32 MB model, too large for the chip) | `memory.py` |
| `src/lite/core/characters.*` | The characters on the card: Lite's character files opened (a zip, through miniz) and checked as Character Studio Lite checks them, installed, replaced (what was chosen on this device kept), removed; what is chosen for each on the device | `characters.py`, Character Studio Lite's `lite_package.py` |
| `src/lite/core/settings.*` | The settings (Standard's names and limits, every change checked) and the buyer's keys (kept apart, never given back, taken out of anything logged) | `store.py` |
| `src/lite/core/files.*` | Files written so a power cut leaves the old version or the new, on the card's FAT (which cannot rename onto a file) as on a computer | `store.write_atomic` |
| `src/lite/core/device.*` | What joins the parts: the settings, keys, characters and memories on the card; the AI services the settings choose, built with the buyer's keys; the conversation and listening for the character on the screen, made together when first needed and let go of together when the settings change; the memory's work on its own thread after each reply and every minute; timers, alarms and wake-ups that ring (said by the character, louder each time, until answered or stopped), on their own threads; speaking first when someone is noticed, on the same thread when nothing rings; captions and the heard words if the owner wants them, the clock while nobody is talking, the screen asleep at night and woken by anyone there; the picture behind the character, changed as the time of day or the photo frame moves on while nobody is talking; the weather kept fresh in the background; the time zone; the settings page's service tests and lists of models and voices | `device.py` |
| `src/lite/core/web.*` | The settings page's server side: Standard's routes with Standard's answers (so the page and Character Studio's "Send to device" work with both), its rules (the home network only, the X-Companion header on changes, a password and a session cookie, five wrong passwords then a wait, keys never read back, safety headers), and what happened kept for the page to ask for. The HTTP server is the board's (ESP-IDF's, `firmware/main/web_server.*`) or the computer's (`lite-host serve`) | `web.py` |
| `src/lite/core/day.*` | The owner's day, as Standard's: special days (Easter and the moving ones, birthdays, the owner's own), the time in words and the clock's short time, wake-ups due (each rung once a day, never more than five minutes late) and the next one, the lines a ring is said with and how often it rings; speaking first's rules (good morning the first time someone is heard each morning, a greeting after hours apart, never in quiet hours) and what the model is told | `special_days.py`, `device.py` (wake-ups, ringing, `greet`) |
| `src/lite/core/motions.*` | Gestures and idle actions changed or added on the device (the Animation tab's editor), checked as Standard checks them, kept on the card (`settings/custom-motions.json`), given to the stage whenever it starts, their words told to the language model, kept in backups | `motions.py` |
| `src/lite/core/mocap.*` | Gestures recorded with a phone, as Standard's: what MediaPipe reads in the phone's browser (face points, expression scores, body points, a frame at a time) made into the stage's controls, smoothed, thinned into a clip and said in words ("it nods, smiles"), mirrored if asked; what the phone sends checked and refused in Standard's words; the one-time code its link carries (half an hour; after 30 wrong codes in a minute, none is tried) | `mocap.py`, `phone_record.py` |
| `src/lite/core/live_motion.*` | Copy me: the character copies a person live, as Standard's: frames from one source at a time (the phone's live camera, or a face-tracking app), each measured from the person's resting pose (their first second, or again when they recentre), turned like a reflection if wanted, flipped up and down for an app that nods the other way, smoothed (the 1-euro filter) and sent to the stage at most 30 times a second; the mouth left to the character while it speaks; what is shown recorded into a gesture (up to 20 seconds, made into a clip as a filmed one is); the status the settings page shows | `live_motion.py` |
| `src/lite/core/phone_apps.*` | Face tracking from an app on the owner's phone, as Standard's: VTube Studio's protocol (which MeowFace speaks too) and iFacialMocap's, over UDP on the home network: the phone asked for its tracking again and again, its packets read (whether a face is seen, its expression scores, the head's angles) and made into the stage's controls, only from the phone the owner named; that phone's address checked as Python's `ipaddress` checks it (3.13's rules) | `phone_apps.py` |
| `src/lite/core/cards.*` | The messages on the screen in place of the character: the welcome card (starting, then how to reach the settings page), the Wi-Fi setup card (the hotspot's name and password, and a QR code that joins it), a message; drawn as Standard draws them, upright, and with the QR code beside the text on a screen held on its side | `screen.py` |
| `src/lite/core/wifi.*` | Wi-Fi as Standard keeps it: the networks in reach listed (each once, strongest first), what is said before joining, the setup hotspot's name and password; the board's Wi-Fi behind an interface (`firmware/main/board_wifi.*` on the board, a stand-in in the tests). The device keeps it on a network, opens the hotspot while there is none and tries a saved network again (Standard's `network_watch`), and the page joins it (`/api/wifi`) | `network.py`, `device.py` (`network_watch`, `join_wifi`) |
| `src/lite/core/qr.*` | The QR code the settings page shows for a phone's link, drawn as an SVG picture (Nayuki's QR Code generator, `third_party/qrcodegen/`, MIT) | (Standard draws its own with the `qrcode` package) |
| `src/lite/core/wakeword.*` | Its name as wake word (L-012): Standard's rules for the words (cleaned with `wake_table.inc`, "hey", "hi" and "hello" before the first name or the owner's own, what was said after them), and the spotter: each utterance of the room's sound run once through the board's speech model and scored against the words' spellings by BabyTalk's phrase scorer, at the sensitivity's threshold; `listening.*` does Standard's rest (the request in one breath or after, the follow-up) | `wakeword.py`, `device.py` (`_woken`, `hear`) |
| `src/lite/core/updates.*` | Software updates as Standard's: an update file read by Standard's rules (the maker's Ed25519 signature, checked with TweetNaCl; this product; newer; the firmware the signed manifest names), in its words; looked for twice a day, fetched to the card, installed at night or when asked, and what became of it after the board starts again; the board's two firmware slots behind an interface (`firmware/main/board_updates.*`). `docs/08-updates.md` | `updates.py`, `device.py` (`install_update`, `update_step`) |
| `src/lite/core/weather.*` | The weather from the owner's own key (OpenWeather or WeatherAPI.com): fetched, kept on the card (`weather.json`) and refreshed with Standard's timing, retries and keeping rules; said as Standard says it (the hour's word for the sky, the day's high and low, rain later); towns searched as Standard searches them (GeoNames' list from the main project, names folded with `fold_table.inc`); the place, units and 12- or 24-hour clock guessed from the time zone (IANA's tables, `third_party/tzdata/`) | `weather.py` |
| `src/lite/core/overlays.*` | The pictures shown over the character, as Standard draws them (the same fonts, sizes, boxes and colours, through the stage's `paint.*`): caption pages with the share of the sentence each holds, what it heard, hints, the microphone-off sign, the weather's pictures, and the clock with the date and the weather; for the screen's size. And what shows when: each picture left on the stage's shelf and named in a command, a caption's pages turned as the voice goes and kept three seconds after, hints and the heard words gone after a while; drawn on its own thread so a caption never holds up the voice | `overlays.py` |
| `src/lite/core/backgrounds.*` | The picture behind the character, as Standard chooses it: the built-in pictures (on the card, recorded from Standard's drawing code) and the owner's own (a JPEG kept without the camera's details: the page makes it upright and small first), "auto" by the time of day, "photos" in turn every few minutes, a special day's festive picture, a character's own choice, and what the stage is told | `backgrounds.py` |
| `src/lite/core/backup.*`, `zip_write.*` | Backups, as Standard's: every character (its file again, as it is now), its choices and its memory, and the settings, in one zip made and sent a piece at a time (never whole in the board's memory), each file compressed as Python's zipfile does; restored through the same checks as adding things by hand, so a tampered backup can do no more than the settings page. Never in one: keys, the password, Wi-Fi. A Lite backup says so ("companion-lite"): Standard's and Lite's do not cross | `backup.py` |
| `src/lite/core/crypto.*` | SHA-256, HMAC and PBKDF2 for the page's password (Standard's scrypt needs 16 MB a try: too much for the chip), and random bytes from the board's generator | `store.py` (the password) |
| `src/lite/core/persona.*` | The guided persona form: a few plain answers written as a persona | `persona.py` |
| `page/` | The settings page itself (HTML, script, styles): Standard's, for the sections Lite has (home, characters with the persona form, memory, your day, AI services with their tests, the device with backups); built into the firmware | `console/` |
| `src/lite/core/net.*`, `search.*`, `threads.*` | The network as the core uses it (a request read as it arrives, stoppable at any moment: the board's HTTP client carries it); Tavily web search; threads with the board's stack sizes | `providers.py`, `search.py` |

The buyer's keys go only into a request's headers; nothing meant for logs ever holds them (tested).

## How it is checked

- The planner against a recording of Standard's own planner (`fixtures/planner.json`, made by
  `tools/record_standard/record_planner.py` from a checkout of the main project): Python's random numbers bit for
  bit, 27 sentences planned alike (syllables, gestures, timing, clauses), 9 feelings guessed alike
  (`tests/test_planner.cpp`).
- The language models' client against canned replies in each service's format, cut into pieces at awkward places,
  and the think filter case by case against Standard's (`tests/test_llm.cpp`).
- The voices and listening against canned replies in each service's own format, cut into pieces at awkward places
  (a sample split between pieces, base64 and hex split mid-character, MiniMax's repeated last event, refusals
  inside a 200 reply), each service's request as Standard sends it, and the key kept out of anything meant for
  logs (`tests/test_voice.cpp`).
- Listening on the board, on four test recordings (`fixtures/speech/`), with the model it uses: what it hears,
  word by word (`tests/test_onboard.cpp`; the model comes from `tools/fetch_speech_model.sh`).
- The board's own voice: the four test sentences said by it and heard by the board's listening model (no more words
  wrong than Standard's voice), its sound at 24 kHz through the conversation's path with no request made, the
  resampling (tones kept, the same in any pieces), stopping and speaking again, its speed, Pico's commands kept
  out, the device's default and a missing voice's message, and a whole reply spoken with the mouth moving
  (`tests/test_pico_voice.cpp`).
- The screen's cards against Standard's own (what each says, the pictures, the QR codes module for module), and
  on Lite's screen on its side all of each card showing (`tests/test_cards.cpp`).
- Wi-Fi against Standard's rules (`fixtures/wifi.json`), and setting the device up with a stand-in for the board's
  Wi-Fi: the hotspot opening and its card, joining from the page (a password too short, a wrong one, the right one),
  a saved network tried again unless someone is on the page, and a computer with none (`tests/test_wifi.cpp`).
- Software updates: the signature check against RFC 8032's examples, a file made by `tools/make_update.py` taken (and
  refused with the maker's real key), every refusal in Standard's words, and looking, fetching, installing at night
  or when asked, keeping, going back and what the page says after each, with a stand-in network and board
  (`tests/test_updates.cpp`).
- Each time zone's POSIX rule for the board's clock, giving the same local times over a year as tzdata's own tables
  (`tests/test_day.cpp`).
- The button held, as Standard's: a press, the microphone off and on, nothing, a setup reset (`tests/test_wifi.cpp`);
  the board's microphone brought from 24 kHz to 16 kHz with its tones kept (`tests/test_pico_voice.cpp`). `lite-host listen
  MODEL RECORDING.wav` hears any recording.
- The conversation against stand-in services (`tests/fakes.hpp`): a network answering from canned replies in the
  services' own formats, a stage keeping the lines it is sent, a memory keeping its turns, and a speaker playing at
  once or in real time. A streamed reply spoken with its feelings, gestures, syllable marks and timer; a feeling
  guessed when none is tagged; family-safe softening; a voice or model that fails, refuses or stays silent (the
  owner's words and the tone); a search answered; interrupting (everything stops within half a second, the
  network's requests too, and what was said is remembered); syllables heard on time over a held-back sentence; fixed
  lines and the greeting (`tests/test_conversation.cpp`). The speaker, the speech detector, the notice tone and the
  loudness against numbers Standard's own `audio.py` gives for the same sound.
- Taking turns: listening on and off, push to talk, the microphone off, the button and the person's voice
  interrupting (only with echo cancellation), recognition failing, the time to answer running out, and a test
  recording heard by the board's own model and replied to from end to end (`tests/test_listening.cpp`).
- Memory against a recording of Standard's own (`fixtures/memory.json`): the small rules (words and stems, times
  and dates in words, goodbyes, eleven of a model's answers read however it dresses them, categories guessed, the
  fitting into the room) and 79 steps over a fortnight with one character, the results, the instructions the model
  was given and the files after every step all the same (`tests/test_memory.cpp`); files that survive a power cut
  part-way.
- Characters: Lite's reader gives Character Studio Lite's own verdict on a good character file and nineteen broken
  ones (not a zip, a file it may not hold, too large, a zip bomb, a key in the persona, a Standard character, a
  damaged puppet, a picture too large ...), and Standard's on 27 texts that may hold a key; installing, replacing
  and removing (`tests/test_characters.cpp`, `fixtures/characters/`).
- Settings against a recording of Standard's store (`fixtures/store.json`): 68 changes accepted or refused in the
  same words, keys kept, refused, shown only as set, taken out of text (`tests/test_settings.cpp`).
- The settings page's server side (`tests/test_web.cpp`): the cryptography against published test vectors; the
  rules (home network only, the header, the login, the lockout, keys never read back, family-safe mode off only with
  the password, a new password ending every other session); Character Studio's "Send to device" as it sends (log
  in, then the file), a broken file refused in Character Studio Lite's words; the persona form; a conversation typed
  on the page, remembered and summed up by the model; the services' tests and lists, a refused key in Standard's
  words; backups (one device's characters, choices, memory and settings onto another, its keys and password never
  in the file; a damaged, tampered, over-compressed or Standard backup refused in Standard's words, a setting only
  through its own check). The persona form against a recording of Standard's own (`fixtures/persona.json`, 25
  forms).
- The owner's day against a recording of Standard's (`fixtures/day.json`, `tools/record_standard/record_day.py`):
  the special days of 15,400 days, the time in words for every minute of the day, the ring's lines and hints, the
  wake-ups due and the next one, and speaking first (Standard's own `greet`, at 1,728 moments: each hour of a day,
  twelve times apart, six choices; good morning or a greeting, with the same words) (`tests/test_day.cpp`); timers,
  alarms and wake-ups ringing through the character, louder each time, stopped by the button or by an answer, kept
  over a restart; speaking first from the microphone's sound to the greeting, and not in quiet hours or with the
  microphone off; the clock each minute (its picture Standard's), captions and the heard words while it talks, the
  clock back after, the screen dimmed and dark at night after 90 seconds of nothing and lit by the button, the
  microphone's sign, a stage that starts again (`tests/test_alarms.cpp`); someone noticed, not a cough, not during a
  conversation (`tests/test_listening.cpp`).
- The pictures over the character against Standard's own (`fixtures/overlays/`, 51 PNGs made by
  `tools/record_standard/record_overlays.py` from Standard's `overlays.py` with the same fonts, on Lite's screen
  held either way): every one the same size, captions paged and timed alike, and the pixels alike but for the
  glyphs' edges, which FreeType hints and stb_truetype does not (at most 4.4 levels of 255 apart on average); on the
  stage, a picture faded in at its anchor's place and blended exactly as Standard's stage blends it, the same drawn
  in strips, faded out, the veil dimming and darkening (Standard's own cases from its `overlay.rs` among them); and
  the timing of what shows (a caption's pages, its three seconds after, hints) (`tests/test_overlays.cpp`).
- The picture behind the character against a recording of how Standard chooses it (`fixtures/backgrounds.json`,
  `tools/record_standard/record_backgrounds_rules.py`): 1,980 choices alike (every choice the page offers, which are
  known, the picture by the hour, the photo frame's turns over a day, characters' own choices, festive days, what the
  stage is told); the owner's pictures kept without what the camera stored, refused in the owner's words when they
  cannot be shown (`tests/test_backgrounds.cpp`); Standard's routes (`tests/test_web.cpp`); and the device telling
  the stage, the photo frame turning only while nobody is talking (`tests/test_alarms.cpp`).
- The gesture editor against a recording of Standard's store (`fixtures/motions.json`,
  `tools/record_standard/record_motions.py`): 85 entries kept or refused alike, in its words, and 7 steps of the store
  (kept, replaced, taken away, the words for the language model); on the device with a stage running on its own
  thread, Standard's routes: the library described, a gesture kept, tried, given to a stage that starts again, in a
  backup, put back; the Animation tab's status from the stage's heartbeat, and its gestures with their causes
  (`tests/test_gestures.cpp`). `lite-host serve` runs a stage that draws nothing for the active character, so the
  Animation tab works on a computer.
- Gestures recorded with a phone against a recording of Standard's (`fixtures/mocap.json`,
  `tools/record_standard/record_mocap.py`): 19 frames made into controls, 15 clips (each key within a thousandth, at
  least 99% of them exact) and 26 refusals alike, in its words; busy tracks thinned and names made alike
  (`tests/test_mocap.cpp`); the QR code's picture (`tests/test_mocap.cpp`; one from the page check scans as the
  link). On the device, Standard's routes: a link and its QR code, Standard's recorder page with its own policy,
  MediaPipe's files from the card or why not, what the phone sends made into a gesture, played on the screen, kept
  under its name and asked before replacing one, the settings page hearing of each step, codes not found by trying
  them all (`tests/test_gestures.cpp`); in a browser, the Animation tab and Standard's recorder on an emulated phone
  (`tools/check_page/check.js`), and once with MediaPipe itself, from the card, reading a video in the phone's browser
  (`tools/check_page/record_check.js`, on a computer: a short video made from MediaPipe's own sample portrait, kept
  out of the repository, came out as "it leans, looks up or down, tilts its head and smiles with its eyes"). Where the
  floating point keeps extra precision (32-bit x86), the last bits of some angles differ from Standard's and a
  20-second recording's head roll is thinned to 157 keys instead of 149: the same movement within 0.04 (the test
  allows twice the thinning's 0.025, and the rounding). The board's maths library may differ in the same way.
- The live camera's HTTPS (L-013): Standard's rules with a stand-in for the server's part (turned on and off, the
  certificate's fingerprint as phones show it, https links, the phone's pages alone over it, on again at start-up,
  failures in Standard's words: `tests/test_gestures.cpp`); on a computer, the certificate OpenSSL makes checked
  against the rules phones apply, kept and reused, and a real TLS connection to `lite-host serve`'s HTTPS
  (`tests/test_live_motion.cpp`); in a browser, the page's switch and Standard's recorder over it on an emulated
  phone (`tools/check_page/check.js`), and Copy me from Chromium's stand-in camera over a secure WebSocket
  (`record_check.js --camera ... --https`).
- Copy me against a recording of Standard's (`fixtures/live.json`, `tools/record_standard/record_live.py`): 36 phone
  addresses checked and written alike, 32 packets from the two apps read alike (good, odd and broken ones) and made
  into controls, mirrored and flipped controls, uneven frames made steady, and 547 steps of whole sessions of copying
  replayed alike (what the stage is sent, whether the page is told, each answer, the status after it), with a
  stand-in clock and stage (`tests/test_live_motion.cpp`). On the device, Standard's routes and words, with a stand-in
  phone speaking VTube Studio's protocol over the computer's own network: connected, copied, flipped, recorded into a
  gesture, recentred, disconnected; the live camera's WebSocket opened with the link's code from the recorder's own
  page only, its frames copied, closed when the owner stops the link (`tests/test_gestures.cpp`); in a browser, the
  page's Copy me section with a stand-in phone (`tools/check_page/check.js`), and once with the phone's live camera
  for real: Chromium's stand-in camera showing the video made from MediaPipe's portrait, MediaPipe reading it in
  Standard's recorder page and the movement sent over `lite-host serve`'s WebSocket (`record_check.js --camera`; 3
  frames a second here, on this computer's processor without graphics).
- The wake word against a recording of Standard's rules (`fixtures/wakeword.json`,
  `tools/record_standard/record_wakeword.py`): 77 typed names and 34,251 town names cleaned alike, 198 sets of words,
  504 transcripts and 427 similarities alike; its reasons for not listening in Standard's words; with the board's
  model, a name heard in the test recordings with and without a request after it, and not without a greeting nor in
  other speech (`tests/test_wakeword.cpp`); the listener woken, the request heard in one breath or after, the
  follow-up and the times running out, with a stand-in for the model and end to end with it
  (`tests/test_listening.cpp`); and the page's status (`tests/test_web.cpp`). How often it hears names, on
  Standard's own test phrases: `tools/wake_check.py MAIN --voice VOICE` (L-012); `lite-host wake MODEL WORDS
  RECORDING...` scores any recording.
- The weather against a recording of Standard's (`fixtures/weather.json`, `tools/record_standard/record_weather.py`):
  34,251 town names folded alike, the services' answers read alike, the sentences, the refusals, the time zones'
  places, units and clocks, 17 searches and 15 steps of fetching, keeping and retrying; and on the page with Your day
  (`tests/test_weather.cpp`).
- The page in a browser (`tools/check_page/check.js`, the Settings page check): every section as an owner uses it,
  against `lite-host serve --stand-in`, and at a phone's width.
- `lite-host converse` plays a whole conversation in real time into a video with its sound: the person's
  recordings through the "microphone", the board's own listening model, stand-ins for the AI and voice services
  (`tools/converse/`), and everything else Lite's own.
- The threaded parts again with the thread checker (no data races), and everything with the address and
  undefined-behaviour checkers (the Stage check).
- Everything again as a 32-bit program, as the chip is: a size near 4 GB wraps round there, and a large block of
  memory goes back to the system the moment it is freed. That run shows two faults a 64-bit computer hides (a
  garbled size in a voice service's WAV that sent its reader round in circles for ever, and a test that freed the
  speech model before the listener had closed it), now fixed and tested. Again with the address and
  undefined-behaviour checkers, on the C code as well (the Stage check).

## Trying the settings page on a computer

`lite-host serve` runs the device's core and its settings page on a computer, with the real AI services (reached
with libcurl, the keys typed on the page kept in its data folder) or, with `--stand-in`, a stand-in for them (a
model that repeats what it heard, a voice of beeps). Nothing is drawn and nothing is heard there: the character's
words appear on the page.

    cmake --build build --target lite-host
    build/host/lite-host serve --data lite-data            # then open http://127.0.0.1:8080
    build/host/lite-host serve --data lite-data --home     # a phone on the same network can open it too

Character Studio (Standard's, or a script doing as it does) sends a character to it as to a device: log in, then
the file to `/api/characters?replace=1`.

## Still to come

The board's side (its microphones and echo cancellation, its speaker, Wi-Fi and its HTTP client, starting the
settings page's server once Wi-Fi is up, the microSD card, the keys in encrypted flash, the listening model loaded
from the card with its SHA-256 checked first, as `third_party/babytalk/PINNED.md` says), voice cloning from the
settings page, the page's sections that come with each feature, and the everyday features (timers, alarms, weather,
special days, the clock). The plan is `docs/07-road-to-standard.md`.
