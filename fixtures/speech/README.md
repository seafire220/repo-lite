# Test recordings for listening

Four sentences, spoken by the Kokoro voice (kokoro-int8-multi-lang-v1.1, Apache-2.0, voice 6) through sherpa-onnx
and resampled to 16-bit mono at 16 kHz: no one's own voice. `speech.json` lists what each says. Lite's tests hear
them with the board's own listening (`tests/test_onboard.cpp`, `core/src/lite/core/onboard.*`).
