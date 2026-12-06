# Lite's core

The conversation, rewritten from the main project's Python core (`core/companion/`) for the chip, in portable
C++20 with nothing board-specific: the same code runs in the tests on a computer and in the firmware.

| File | What | From Standard's |
|---|---|---|
| `src/lite/core/planner.*` | The speech planner: each sentence's syllables and mouth shapes (from the spelling: Lite never uses espeak-ng, which is GPL), its clauses, and the movements that go with its meaning (a nod on "yes", a tilt at a question, a wave on hello), within a budget; the feeling its words suggest | `performance.py` (Planner, guess_feeling) |
| `src/lite/core/pyrandom.hpp` | Python's random numbers (the Mersenne Twister, as CPython seeds and draws it), so the planner chooses as Standard's does | Python's `random` |
| `src/lite/core/llm.*` | The language model's client: requests for OpenAI-compatible services (OpenAI, Groq, OpenRouter, Gemini, a server on the owner's computer) and for Claude (Anthropic's Messages API), and their replies streamed in as server-sent events; reasoning models' thinking left unsaid; errors in the owner's words. No network inside: the board's HTTP client carries the requests | `providers.py`, `anthropic_llm.py` |

The buyer's keys go only into a request's headers; nothing meant for logs ever holds them (tested).

## How it is checked

- The planner against the main project's recording of its own (`shared/studio/fixtures/lite/planner.json`, from
  its `core/tests/test_lite_fixtures.py`): Python's random numbers bit for bit, 27 sentences planned alike
  (syllables, gestures, timing, clauses), 9 feelings guessed alike (`tests/test_planner.cpp`).
- The language models' client against canned replies in each service's format, cut into pieces at awkward places,
  and the think filter case by case against Standard's (`tests/test_llm.cpp`).

## Still to come (step 3 of the plan)

Speech recognition and voices (the buyer's services; Standard's free on-device voice is too heavy for the chip),
where each syllable is heard in the voice's sound (`performance.py`'s syllable marks), the conversation itself
(listening, the reply streamed sentence by sentence to the voice and the stage), memory on the microSD card, the
character file (`.char`) read on the board, and the settings page's API, so Character Studio's "Send to device"
works as it does with Standard.
