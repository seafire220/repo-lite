#!/usr/bin/env python3
"""A stand-in firmware build for the flashing page's check (flash_check.js), laid out as ESP-IDF leaves one: a
bootloader and an app whose image headers say they are for the ESP32-P4 (revisions v3.1 up), the app's description
saying Lite version 2026.12.14, a partition table, the OTA data, and flasher_args.json naming where each goes. Small
(the check writes it to a stand-in board), and different each time.

    python3 tools/check_page/make_stand_in_build.py OUT
"""
import json
import os
import struct
import sys


def image(size, app_version=None):
    head = bytes([0xE9, 1, 2, 0x4F]) + struct.pack("<I", 0x4FF00000) + bytes([0xEE, 0, 0, 0])
    head += struct.pack("<HBHH", 18, 0, 301, 399) + bytes(4) + bytes([1])   # chip 18 (ESP32-P4), revisions 3.01-3.99
    body = struct.pack("<II", 0x4FF00000, size - 32)
    if app_version is not None:
        body += struct.pack("<II8x", 0xABCD5432, 0) + app_version.encode().ljust(32, b"\0") + b"lite".ljust(32, b"\0")
    data = head + body
    return data + os.urandom(size - len(data))


def main(out):
    os.makedirs(os.path.join(out, "bootloader"), exist_ok=True)
    os.makedirs(os.path.join(out, "partition_table"), exist_ok=True)
    files = {
        "bootloader/bootloader.bin": image(24 * 1024),
        "partition_table/partition-table.bin": os.urandom(3072),
        "ota_data_initial.bin": b"\xff" * 8192,
        "lite.bin": image(300 * 1024 + 17, "2026.12.14"),   # not a whole number of blocks, as a real one is not
    }
    for name, data in files.items():
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)
    args = {
        "write_flash_args": ["--flash_mode", "dio", "--flash_size", "16MB", "--flash_freq", "80m"],
        "flash_settings": {"flash_mode": "dio", "flash_size": "16MB", "flash_freq": "80m"},
        "flash_files": {"0x2000": "bootloader/bootloader.bin", "0x20000": "lite.bin",
                        "0x8000": "partition_table/partition-table.bin", "0xf000": "ota_data_initial.bin"},
        "bootloader": {"offset": "0x2000", "file": "bootloader/bootloader.bin", "encrypted": "false"},
        "app": {"offset": "0x20000", "file": "lite.bin", "encrypted": "false"},
        "extra_esptool_args": {"after": "hard_reset", "before": "default_reset", "stub": True, "chip": "esp32p4"},
    }
    with open(os.path.join(out, "flasher_args.json"), "w", encoding="utf-8") as f:
        json.dump(args, f, indent=1)


if __name__ == "__main__":
    main(sys.argv[1])
