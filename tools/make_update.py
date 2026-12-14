#!/usr/bin/env python3
"""Make a signed update for Lite devices from a firmware build (docs/08-updates.md), as Standard's device/release.py
makes one for its devices: companion-lite-<version>.update, a tar holding manifest.json, manifest.sig (the maker's
Ed25519 signature of the manifest) and firmware.bin, with latest.json beside it for the update address.

    LITE_VERSION=2026.12.14 idf.py build              (in firmware/: the version is built into the firmware)
    python3 tools/make_update.py firmware/build/lite.bin --notes "What is new"

The private key is the one Standard's updates are signed with (~/companion-signing/update-key-private.pem; its
public half is shared/device/config/update-key.pem, built into the firmware). It never goes into this repository, a
device or GitHub. Signing needs nothing but Python: the signature is made by Standard's ed25519.py (shared/device/).

Then publish both files as a release of seafire220/update-repo-lite (latest.json and the update together): devices
find it within half a day. An update file can also be given to a device on its settings page (Device, Software).
"""
import argparse
import hashlib
import io
import json
import os
import struct
import subprocess
import sys
import tarfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "shared", "device"))
import ed25519  # noqa: E402  (Standard's, pinned in shared/)

PRODUCT = "companion-lite"
PUBLIC_KEY = os.path.join(REPO, "shared", "device", "config", "update-key.pem")
DEFAULT_KEY = "~/companion-signing/update-key-private.pem"
SLOT = 0x780000                 # a firmware slot on the board (firmware/partitions.csv)
MAX_UPDATE = 8 * 1024 * 1024    # what a device takes in one update file (core/src/lite/core/updates.hpp)


class UpdateError(Exception):
    pass


def firmware_description(image):
    """The version and project name an ESP-IDF firmware image says (its app description, 32 bytes in)."""
    if len(image) < 256 or image[0] != 0xE9 or struct.unpack_from("<I", image, 32)[0] != 0xABCD5432:
        raise UpdateError("this is not a firmware image built by ESP-IDF (firmware/build/lite.bin)")
    text = lambda a, b: image[a:b].split(b"\0")[0].decode("ascii", "replace")
    return text(48, 80), text(80, 112)


def check_version(version):
    # "0" (or any version that counts as 0) is a development build: no device would take it as newer.
    if not version or not all(p.isdigit() for p in version.split(".")) or not any(int(p) for p in version.split(".")):
        raise UpdateError("the firmware's version is %r: build it with LITE_VERSION set to numbers with dots, such as "
                          "2026.12.14 (LITE_VERSION=2026.12.14 idf.py build)" % version)


def read_key(path):
    path = os.path.expanduser(path)
    try:
        with open(path, "rb") as f:
            return ed25519.read_private_key(f.read())
    except FileNotFoundError:
        raise UpdateError("there is no private key at %s (give its place with --key)" % path)
    except OSError as error:
        raise UpdateError("the private key at %s cannot be read (%s)" % (path, error))
    except ValueError as error:
        raise UpdateError("%s: %s" % (path, error))


def read_public(path):
    try:
        with open(path, "rb") as f:
            return ed25519.read_public_key(f.read())
    except (OSError, ValueError) as error:
        raise UpdateError("the public key at %s cannot be read (%s)" % (path, error))


def _commit():
    try:
        done = subprocess.run(["git", "-C", REPO, "rev-parse", "HEAD"], capture_output=True, text=True, timeout=10)
        return done.stdout.strip() if done.returncode == 0 else ""
    except (OSError, subprocess.TimeoutExpired):
        return ""


def _add(tar, name, data):
    info = tarfile.TarInfo(name)
    info.size = len(data)
    info.mode = 0o644
    info.mtime = int(time.time())
    tar.addfile(info, io.BytesIO(data))


def build(firmware, key=DEFAULT_KEY, out="dist", notes="", min_version="", public_key=PUBLIC_KEY, seed=None):
    """Write OUT/companion-lite-<version>.update and OUT/latest.json. Returns the update's path."""
    try:
        with open(firmware, "rb") as f:
            image = f.read()
    except OSError as error:
        raise UpdateError("the firmware at %s cannot be read (%s)" % (firmware, error))
    version, project = firmware_description(image)
    if project != "lite":
        raise UpdateError("this firmware is %r, not Lite's" % project)
    check_version(version)
    if len(image) > SLOT:
        raise UpdateError("the firmware is %d bytes; a slot on the board holds %d" % (len(image), SLOT))
    if min_version:
        check_version(min_version)
    seed = seed if seed is not None else read_key(key)
    if ed25519.public_key(seed) != read_public(public_key):
        raise UpdateError("the private key does not match %s: devices would refuse this update" %
                          os.path.relpath(public_key, REPO))
    manifest = {"format": 1, "product": PRODUCT, "version": version, "min_version": min_version or "",
                "created": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "notes": notes,
                "firmware_sha256": hashlib.sha256(image).hexdigest(), "firmware_size": len(image)}
    commit = _commit()
    if commit:
        manifest["commit"] = commit
    manifest_bytes = json.dumps(manifest, indent=1).encode()
    os.makedirs(out, exist_ok=True)
    path = os.path.join(out, "%s-%s.update" % (PRODUCT, version))
    with tarfile.open(path + ".part", "w:", format=tarfile.USTAR_FORMAT) as tar:
        _add(tar, "manifest.json", manifest_bytes)
        _add(tar, "manifest.sig", ed25519.sign(seed, manifest_bytes))
        _add(tar, "firmware.bin", image)
    os.replace(path + ".part", path)
    if os.path.getsize(path) > MAX_UPDATE:
        os.remove(path)
        raise UpdateError("the update would be %d bytes; devices take at most %d in one" % (os.path.getsize(path), MAX_UPDATE))
    with open(path, "rb") as f:
        digest = hashlib.sha256(f.read()).hexdigest()
    latest = {"version": version, "url": os.path.basename(path), "sha256": digest, "size": os.path.getsize(path),
              "notes": notes}
    with open(os.path.join(out, "latest.json"), "w", encoding="utf-8") as f:
        json.dump(latest, f, indent=1)
    return path


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("firmware", help="the firmware build (firmware/build/lite.bin)")
    parser.add_argument("--key", default=DEFAULT_KEY, help="the private key (default %s)" % DEFAULT_KEY)
    parser.add_argument("--out", default="dist", help="where to write the update and latest.json")
    parser.add_argument("--notes", default="", help="what is new, shown on the settings page")
    parser.add_argument("--min-version", default="", help="the version a device must have before this one")
    args = parser.parse_args(argv)
    try:
        path = build(args.firmware, args.key, args.out, args.notes, args.min_version)
    except UpdateError as error:
        print("make_update: %s" % error, file=sys.stderr)
        return 1
    print("Made %s (%.1f MB) and latest.json in %s. Publish both as a release of seafire220/update-repo-lite." % (
        os.path.basename(path), os.path.getsize(path) / 1e6, args.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
