# Test recordings for listening

Four sentences, spoken by the Kokoro voice (kokoro-int8-multi-lang-v1.1, Apache-2.0, voice 6) through sherpa-onnx
and resampled to 16-bit mono at 16 kHz: no one's own voice. `speech.json` lists what each says. Lite's tests hear
them with the board's own listening (`tests/test_onboard.cpp`, `core/src/lite/core/onboard.*`).

And four for the wake word (`wake` in `speech.json`): "Hey Lucy.", "Hi Lucy!", "Hey Lucy, what time is it?" and
"I told Lucy about the trip yesterday.", spoken by Kokoro's voice 3 (of the dozen tried, one the model hears clearly:
these check that the wake word works from end to end; how often it hears names is measured on Standard's own test
phrases, `tools/wake_check.py`), with 0.4 s of quiet before, 0.6 s after and a little room noise (-55 dB), as
Standard's measurement makes its phrases. `tests/test_wakeword.cpp` and `tests/test_listening.cpp` listen to them.
