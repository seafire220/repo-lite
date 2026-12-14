#!/usr/bin/env python3
"""Make the update the tests read (fixtures/updates/): a small stand-in firmware image saying it is version
2026.12.14, packed and signed by tools/make_update.py (with Standard's ed25519.py) with a key made for the purpose and
thrown away, its public half kept as test-key.pem. The tests check that Lite's reader takes what the tool makes, and
refuses it with the maker's real key."""
import os
import struct
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
import make_update  # noqa: E402

OUT = os.path.join(REPO, "fixtures", "updates")
VERSION = "2026.12.14"


def stand_in_firmware(version):
    header = bytes([0xE9, 1, 2, 0x20]) + bytes(20)        # an ESP-IDF image's header, one segment
    segment = struct.pack("<II", 0x40000020, 256)           # its first segment's (load address, length)
    desc = struct.pack("<II8x", 0xABCD5432, 0) + version.encode().ljust(32, b"\0") + b"lite".ljust(32, b"\0")
    image = header + segment + desc.ljust(256, b"\0")
    return image + bytes((i * 7) & 0xFF for i in range(4096 - len(image)))


def main():
    os.makedirs(OUT, exist_ok=True)
    ed25519 = make_update.ed25519
    seed = ed25519.read_private_key(ed25519.new_private_key())
    key = os.path.join(OUT, "test-key.pem")
    pem = ed25519.public_pem(ed25519.public_key(seed))
    with open(key, "wb") as f:
        f.write(pem.encode() if isinstance(pem, str) else pem)
    firmware = os.path.join(OUT, "firmware.bin")
    with open(firmware, "wb") as f:
        f.write(stand_in_firmware(VERSION))
    path = make_update.build(firmware, out=OUT, notes="A test update.", public_key=key, seed=seed)
    os.remove(firmware)
    print("made", os.path.relpath(path, REPO))


if __name__ == "__main__":
    main()
