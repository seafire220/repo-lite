#!/usr/bin/env python3
"""Recordings of the character's sentences, for `lite-host converse --voice DIR` (host/converse.cpp).

The stand-in voice service in `lite-host converse` speaks each sentence with a recording made beforehand. This
makes them with the Kokoro voice (kokoro-int8-multi-lang-v1_1, Apache-2.0) through sherpa-onnx, on this
computer: no one's own voice, and no service or key. The model (147 MB) is downloaded by hand and kept outside the
repository, as are the recordings:

    curl -LO https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/kokoro-int8-multi-lang-v1_1.tar.bz2
    tar xjf kokoro-int8-multi-lang-v1_1.tar.bz2
    pip install sherpa-onnx
    build/host/lite-host converse PUPPET LIBRARY tools/converse/talk.json OUT --sentences > sentences.json
    python3 tools/converse/make_voice.py kokoro-int8-multi-lang-v1_1 sentences.json VOICE_DIR [--speaker 1]

VOICE_DIR then holds one 16-bit mono WAV at 24 kHz per sentence and voice.json, which says which is which.
(Kokoro reads English through espeak-ng's data, which is GPL: fine for making recordings on a computer, and none of
it goes into Lite's firmware.)
"""
import argparse
import json
import os
import wave

import sherpa_onnx


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("model_dir")
    p.add_argument("sentences", help="the JSON list `lite-host converse ... --sentences` prints")
    p.add_argument("out_dir")
    p.add_argument("--speaker", type=int, default=1, help="Kokoro's voice number (1: af_sol, an English voice)")
    p.add_argument("--speed", type=float, default=1.0)
    a = p.parse_args()
    d = a.model_dir
    config = sherpa_onnx.OfflineTtsConfig(
        model=sherpa_onnx.OfflineTtsModelConfig(
            kokoro=sherpa_onnx.OfflineTtsKokoroModelConfig(
                model=os.path.join(d, "model.int8.onnx"), voices=os.path.join(d, "voices.bin"),
                tokens=os.path.join(d, "tokens.txt"), data_dir=os.path.join(d, "espeak-ng-data"),
                dict_dir=os.path.join(d, "dict"),
                lexicon=",".join(os.path.join(d, f) for f in ("lexicon-us-en.txt", "lexicon-zh.txt"))),
            num_threads=4),
        max_num_sentences=1)
    tts = sherpa_onnx.OfflineTts(config)
    with open(a.sentences, encoding="utf-8") as f:
        sentences = json.load(f)
    os.makedirs(a.out_dir, exist_ok=True)
    made = {}
    for i, text in enumerate(sentences):
        audio = tts.generate(text, sid=a.speaker, speed=a.speed)
        if audio.sample_rate != 24000:
            raise SystemExit("Kokoro spoke at %d Hz, not 24000" % audio.sample_rate)
        name = "%02d.wav" % i
        with wave.open(os.path.join(a.out_dir, name), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(24000)
            w.writeframes(b"".join(int(max(-1.0, min(1.0, s)) * 32767).to_bytes(2, "little", signed=True)
                                   for s in audio.samples))
        made[text] = name
        print("%s  %.2f s  %s" % (name, len(audio.samples) / 24000, text))
    with open(os.path.join(a.out_dir, "voice.json"), "w", encoding="utf-8") as f:
        json.dump(made, f, indent=1, ensure_ascii=False)


if __name__ == "__main__":
    main()
