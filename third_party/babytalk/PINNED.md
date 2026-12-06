# BabyTalk's speech-to-text engine, as Lite uses it

Copied from https://github.com/tlack/babytalk at commit `25c9a73b1d54a48b649b781572ac37fdad761d80`
(2026-11-03), MIT (`LICENSE`, copyright Thomas Lackner). Unchanged:

| Here | There |
|---|---|
| `mmrt/` (the int8 and 4-bit inference runtime: the executor, the portable kernels, the ESP32-P4's vector kernel) | `mmrt/` (its ESP32-S3 kernels left out) |
| `stt/stt_core.*`, `stt/kws.*`, `stt/citrinet_tables.h` (the log-mel front end, CTC decoding, wake-phrase scoring, the model's tables) | `stt/main/` |
| `MODELS.md` (the models' description, licence and checksums) | `models/README.md` |

Lite's own files beside them: `CMakeLists.txt` (the computer's build), `lite_vocab.*` (the word pieces for Lite's
wrapper), this note. Lite's wrapper is `core/src/lite/core/onboard.*`; the board builds these files through
`firmware/components/babytalk/`. Not taken: BabyTalk's text-to-speech (parts of sanoTTS are GPL-3.0), its ESP-IDF
`stt_engine` (Lite maps the model and runs the steps itself, so the board and the tests share one path), its
MicroPython and AtomVM bindings, its microphone drivers.

The model is not kept here: `tools/fetch_speech_model.sh` downloads `models/citrinet256_noisy_int8.mmrt` (the 8-bit
model fine-tuned for real rooms, 9.8 MB) from the same commit and checks its SHA-256 (`ddc3780e...`, as `MODELS.md`
gives it). On the board it is kept on the microSD card and loaded into memory when the board starts, its SHA-256
checked first: the runtime takes a model's tables on trust (`mmrt_open` checks only its size and first bytes), so a
damaged file must be refused, not read. It is derived from NVIDIA's `stt_en_citrinet_256_ls`, licensed CC-BY-4.0:
redistributing it needs that attribution (`docs/05-licences.md`).

The tests run these files as a 32-bit program too, as on the chip, and with the address and undefined-behaviour
checkers, but for one check: the reference kernels (`mmrt_ref.c`) shift negative numbers left, which C leaves
undefined and GCC, the chip's compiler, defines as the plain two's-complement shift (the words heard are the same
with GCC and Clang, 32-bit and 64-bit).

To refresh: copy the same files from a newer commit, update the commit above and the model's checksum, and run the
tests (`tests/test_onboard.cpp`).
