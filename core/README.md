# Lite's core

The conversation, rewritten from the main project's Python core (`core/companion/`) for the chip, in portable
C++20 with nothing board-specific: the same code runs in the tests on a computer and in the firmware.

| File | What | From Standard's |
|---|---|---|
| `src/lite/core/planner.*` | The speech planner: each sentence's syllables and mouth shapes (from the spelling: Lite never uses espeak-ng, which is GPL), its clauses, and the movements that go with its meaning (a nod on "yes", a tilt at a question, a wave on hello), within a budget; the feeling its words suggest | `performance.py` (Planner, guess_feeling) |
| `src/lite/core/pyrandom.hpp` | Python's random numbers (the Mersenne Twister, as CPython seeds and draws it), so the planner chooses as Standard's does | Python's `random` |
| `src/lite/core/llm.*` | The language model's client: requests for OpenAI-compatible services (OpenAI, Groq, OpenRouter, Gemini, a server on the owner's computer) and for Claude (Anthropic's Messages API), and their replies streamed in as server-sent events; reasoning models' thinking left unsaid; errors in the owner's words. No network inside: the board's HTTP client carries the requests | `providers.py`, `anthropic_llm.py` |
| `src/lite/core/voice.*` | The character's voice: every voice service Standard has (ElevenLabs, Cartesia, Fish Audio, Inworld AI, MiniMax, Deepgram, Google Cloud, and OpenAI's speech API with any service or computer that speaks it), each asked for 16-bit sound at 24 kHz and streamed as it comes (raw, base64 lines, hex events or a WAV, as each sends it), and each service's list of voices to choose from | `providers.py` (the `*TTS` classes) |
| `src/lite/core/listen.*` | Listening through a service: a recording sent as a WAV file to any OpenAI-compatible transcription service (Groq's, free with the buyer's own free key; OpenAI's; a Whisper server on the buyer's computer), its words read back | `providers.py` (`OpenAICompatibleSTT`) |
| `src/lite/core/onboard.*` | Listening on the board itself, free and private: BabyTalk's speech-to-text (`third_party/babytalk/`), its model mapped wherever it lies (on the board, loaded from the microSD card), the same steps on the board and in the tests | Standard's on-device recogniser (Moonshine) is too large for the chip; L-010 |
| `src/lite/core/speech_text.*` | A reply streamed in pieces, cut into sentences with their feelings ([happy]), gestures, timers, alarms and searches; what is said aloud (no markdown or emoji); the speaking rules the model is given; family-safe softening; a persona's greeting | `speech_text.py`, `family.py`, `characters.py` |
| `src/lite/core/syllables.*` | Where each syllable is heard in a sentence's sound, over all of it or as it streams in, so each mouth shape comes on time | `performance.py` (syllable marks) |
| `src/lite/core/prompt.*` | The model's instructions: the persona, the rules, the time, today, what it remembers | `conversation.system_prompt` |
| `src/lite/core/conversation.*` | The conversation: what was heard to the model, its reply cut into sentences as it streams, each sentence's sound fetched while the one before plays, its feelings, gestures and syllables sent to the stage as they are heard, timers and alarms to the device, a web search for models without their own, interrupting at once, failures said with a tone, fixed lines and the greeting, the feeling calming after a reply. Standard's asyncio tasks are threads here (the model's writer, the voice's fetcher with a pump for each sentence, the player), joined by queues (`channel.hpp`) | `conversation.py` |
| `src/lite/core/listening.*` | Taking turns: the microphone's frames to the speech detector while listening is on, what was said recognised and replied to, push to talk, the button interrupting, the person's voice interrupting (with echo cancellation), the time to answer after speaking first | `device.py` (button, listen loop, `hear`) |
| `src/lite/core/audio.*` | The speaker: sound played in real time, its loudness moving the mouth at the moment it is heard, markers run as the sound before them is heard; the notice tone; the speech detector | `audio.py` |
| `src/lite/core/stage_link.*` | The commands to the stage, Standard's own JSON lines, and what the stage says the character can do; on the board, a queue the drawing task empties each frame | `stage_link.py` |
| `src/lite/core/memory.*` | What a character remembers, on the microSD card: the recent turns and every turn ever said, the conversations that ended (a goodbye, 20 quiet minutes, a new day) with titles and summaries, what it knows (a short sentence each, with a category, how much it matters, its date), plans to ask about once their day has come, a diary, the owner's notes; what each reply is given, within the model's room; the model's work in the background (summing up, changing the memories, the diary). Recall by the words (Standard's recall by meaning needs a 32 MB model, too large for the chip) | `memory.py` |
| `src/lite/core/characters.*` | The characters on the card: Lite's character files opened (a zip, through miniz) and checked as Character Studio Lite checks them, installed, replaced (what was chosen on this device kept), removed; what is chosen for each on the device | `characters.py`, Character Studio Lite's `lite_package.py` |
| `src/lite/core/settings.*` | The settings (Standard's names and limits, every change checked) and the buyer's keys (kept apart, never given back, taken out of anything logged) | `store.py` |
| `src/lite/core/files.*` | Files written so a power cut leaves the old version or the new, on the card's FAT (which cannot rename onto a file) as on a computer | `store.write_atomic` |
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
  word by word (`tests/test_onboard.cpp`; the model comes from `tools/fetch_speech_model.sh`). `lite-host listen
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

## Still to come

The board's side (its microphones and echo cancellation, its speaker, Wi-Fi and its HTTP client, the microSD card,
the keys in encrypted flash, the listening model loaded from the card with its SHA-256 checked first, as
`third_party/babytalk/PINNED.md` says), voice cloning from the settings page, the settings page's API (so
Character Studio's "Send to device" works as it does with Standard), and the everyday features (timers, alarms,
weather, special days, the clock). The plan is `docs/07-road-to-standard.md`.
