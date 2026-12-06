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
- Everything again as a 32-bit program, as the chip is: a size near 4 GB wraps round there, and a large block of
  memory goes back to the system the moment it is freed. That run shows two faults a 64-bit computer hides (a
  garbled size in a voice service's WAV that sent its reader round in circles for ever, and a test that freed the
  speech model before the listener had closed it), now fixed and tested. Again with the address and
  undefined-behaviour checkers, on the C code as well (the Stage check).

## Still to come (step 3 of the plan)

The board's side of listening (its microphones, echo cancellation, and the model loaded from the microSD card, its
SHA-256 checked first, as `third_party/babytalk/PINNED.md` says),
voice cloning from the settings page, where each syllable is heard in the voice's sound (`performance.py`'s
syllable marks), the conversation itself
(listening, the reply streamed sentence by sentence to the voice and the stage), memory on the microSD card, the
character file (`.char`) read on the board, and the settings page's API, so Character Studio's "Send to device"
works as it does with Standard.
