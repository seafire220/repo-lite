#!/bin/sh
# Download the on-board speech model Lite uses (BabyTalk's 8-bit Citrinet-256 fine-tuned for real rooms, 9.8 MB;
# NVIDIA's model, CC-BY-4.0) from the commit third_party/babytalk/PINNED.md names, and check it.
#   tools/fetch_speech_model.sh [OUT_FILE]      (default: build/speech/citrinet256_noisy_int8.mmrt)
set -eu
COMMIT=25c9a73b1d54a48b649b781572ac37fdad761d80
SHA256=ddc3780ebabd4aae479c0809c23d96100243afe28ef2e85413c35fe952ba1c60
OUT=${1:-build/speech/citrinet256_noisy_int8.mmrt}
if [ -f "$OUT" ] && echo "$SHA256  $OUT" | sha256sum -c --status 2>/dev/null; then
  echo "$OUT is already here"
  exit 0
fi
mkdir -p "$(dirname "$OUT")"
curl -sSfL --retry 4 -o "$OUT.part" "https://raw.githubusercontent.com/tlack/babytalk/$COMMIT/models/citrinet256_noisy_int8.mmrt"
echo "$SHA256  $OUT.part" | sha256sum -c --status || { echo "the speech model's checksum does not match" >&2; rm -f "$OUT.part"; exit 1; }
mv "$OUT.part" "$OUT"
echo "fetched $OUT"
