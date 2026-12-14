# How Lite follows Standard

Lite is a separate product in its own repository, and nothing in the main project (seafire220/repo) changes for
it (decision L-008, the main project's D-089). It follows Standard in three ways, each checked on GitHub:

1. **A pinned copy of what it takes** (`shared/`, refreshed with `python3 tools/sync_shared.py MAIN`): the animation
   library, and Character Studio's steps from a picture to a rigged puppet, which Character Studio Lite runs
   unchanged. `shared/SOURCE` is the main project's commit they came from. The **Shared files** check fails if they
   were edited here, and notes when the main project has changed them since.
2. **Recordings of Standard's behaviour** (`fixtures/`), made by running Standard's own code from a checkout of
   the main project (MAIN), which is left untouched:
   - `tools/record_standard/record_director.py MAIN`: Standard's animation director (its Rust stage, built in a
     copy under `build/`) playing the test character through a scripted conversation: `fixtures/director.json`;
   - `tools/record_standard/record_planner.py MAIN`: Standard's speech planner on a set of sentences:
     `fixtures/planner.json`;
   - `tools/record_standard/record_speech.py MAIN`: Standard's conversation on words and sound: replies streamed in
     pieces cut into sentences with their feelings, gestures, timers and alarms, the instructions a reply is given,
     family-safe softening, and where each syllable is heard in the four test recordings: `fixtures/speech_text.json`;
   - `tools/record_standard/record_memory.py MAIN`: Standard's memory over a fortnight with one character (turns,
     goodbyes, quiet gaps, new days, a long conversation summed up as it goes, memories, plans to ask about, the
     diary, what each reply is given, the model's work with canned answers), the files after each step:
     `fixtures/memory.json`;
   - `tools/record_standard/record_cards.py MAIN`: the messages on Standard's screen (the welcome card, the Wi-Fi
     setup card, a message), word for word, drawn at Standard's size and on Lite's screen upright, and their QR
     codes module for module: `fixtures/cards/`;
   - `tools/record_standard/record_wifi.py MAIN`: Standard's Wi-Fi rules (the networks it lists from a scan, what it
     says before joining, its hotspot's name): `fixtures/wifi.json`;
   - `tools/record_standard/record_temperament.py MAIN`: a character's temperament as Standard's makes it (suggested
     from a personality's words, kept from the page, told to the stage): `fixtures/temperament.json`;
   - `tools/record_standard/record_cloning.py MAIN`: Standard cloning a voice on each of its five services, run
     against a stand-in for the services: the requests it sends (where, the key's headers, the form or the JSON, the
     recording by its checksum), what it reads from the replies and its words when something fails; and its rules for
     recordings, languages and MiniMax's voice ids: `fixtures/cloning.json`;
   - `tools/record_standard/record_store.py MAIN`: Standard's settings store on 80 changes, accepted or refused,
     and keys kept, refused, shown and taken out of text: `fixtures/store.json`;
   - and the same for the guided persona form, the owner's day, the weather, the pictures over the character, the
     backgrounds, the wake word's rules, the gestures changed or added on the device and those recorded with a phone
     and Copy me (`record_persona.py`, `record_day.py`, `record_weather.py`, `record_overlays.py`,
     `record_backgrounds.py` with `record_backgrounds_rules.py`, `record_wakeword.py`, `record_motions.py`,
     `record_mocap.py`, `record_live.py`; each file's own notes say what it records).
   The **Standard's recordings** check makes these again from the commit in `shared/SOURCE` and fails if they
   differ: when the copy is refreshed and Standard's code changed, the recording is made again and Lite's rewrite
   is made to match it.
   The stage's drawings are recorded from Standard's built stage (STAGE), and compared picture by picture:
   - `tools/record_standard/record_frames.py STAGE`: Standard's stage drawing the test character in 16 poses:
     `fixtures/frames/`;
   - `tools/record_standard/record_frames.py STAGE fixtures/rig --warm-up 4 --hold 3`: the same for the
     hand-rigged test character (`fixtures/rig/`): masks, blend modes, a composite, two-axis settings and the
     drawing order changing, as Standard's own renderer draws them;
   - `tools/record_standard/record_backdrop.py STAGE`: Standard's stage showing pictures behind the test character
     (`fixtures/backdrop/`): fading in, drifting as the head turns and nods, darkened, fading to a second picture
     it makes smaller first, and back to the plain colour;
   - `tools/record_standard/record_shots.py STAGE`: Standard's stage framing the hand-rigged test character in each
     of its shots (head and shoulders, waist up, the whole figure), the camera easing between them
     (`fixtures/shots/`).
3. **Lite's tests** replay the recordings: the director frame by frame, the planner sentence by sentence, the
   drawings pixel by pixel (`tests/`).
4. **Side by side on any character** (`tools/record_standard/compare_with_standard.py STAGE LITE_HOST CHARACTER
   OUT`): Standard's stage and Lite's play the same script, still poses or a whole conversation (`--lively`), and
   the pictures are compared; `tools/clip_sheets.py LITE_HOST CHARACTER OUT --standard STAGE` does the same for
   every gesture, idle action, mood and state, and compares what each stage says the character can make. Run on
   the owner's test characters and Inochi2D's example models before a change to the renderer or the exporter is
   taken; the results so far are in `docs/06-real-characters.md`. The pictures go in OUT, outside the repository.

## Where Lite follows Standard's quirks, and where it does not

Lite plays a puppet as Standard's renderer does, quirks included, so a character looks the same on both: a
binding Standard cannot read (cubic interpolation, a depth move) is left out; masks on a composite's own parts are
not drawn; parts switched off are drawn; a setting given no number (a pendulum that never starts) counts as its
minimum; mesh groups are refused. Character Studio Lite says which of these a character meets.

There is no exception left. Lite's comparisons once found one fault of Standard's, not followed: after drawing
a composite, Standard's renderer left the screen's clear colour at transparent black, so Standard showed black
behind such a character whatever background was chosen. The main project fixed it (its commit `b95f8e7`: the stage
sets the background colour before every frame); Lite follows Standard from that commit on, so puppets with
composites are recorded and compared on the usual background, like every other.
