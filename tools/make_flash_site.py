#!/usr/bin/env python3
"""Make Lite's flashing page as it is published (docs/09-flashing.md): the page (flash/), esptool-js
(third_party/esptool-js/), the firmware from a build with its manifest, the microSD card's files as one zip, and the
licences and notices of all of it.

    python3 tools/make_flash_site.py --build firmware/build --out site \\
        --model build/speech/citrinet256_noisy_int8.mmrt --mocap card/mocap

The manifest says what the page writes where (the build's own flasher_args.json), each file's size and SHA-256, the
version (the firmware's app description) and the chip revisions it runs on (its image header): the page checks the
board's chip against them before writing anything. Without --model and --mocap there is no card zip (the page then
says so).
"""
import argparse
import datetime
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAGE = os.path.join(REPO, "flash")
ESPTOOL = os.path.join(REPO, "third_party", "esptool-js")
CHIPS = {18: "ESP32-P4"}   # an ESP-IDF image header's chip id, as esptool-js names the chip
MODEL_NAME = "citrinet256_noisy_int8.mmrt"
MODEL_SHA256 = "ddc3780ebabd4aae479c0809c23d96100243afe28ef2e85413c35fe952ba1c60"   # tools/fetch_speech_model.sh


class SiteError(Exception):
    pass


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def image_header(path):
    """The chip and chip revisions an ESP-IDF image says it is for."""
    with open(path, "rb") as f:
        head = f.read(24)
    if len(head) < 24 or head[0] != 0xE9:
        raise SiteError("%s is not an ESP-IDF image" % os.path.relpath(path))
    chip_id, = struct.unpack_from("<H", head, 12)
    rev_min, rev_max = struct.unpack_from("<HH", head, 15)
    if chip_id not in CHIPS:
        raise SiteError("%s is for chip %d, not one this page knows" % (os.path.relpath(path), chip_id))
    return CHIPS[chip_id], rev_min, rev_max


def app_description(path):
    """The version and project an ESP-IDF app image says (its app description, 32 bytes in)."""
    with open(path, "rb") as f:
        image = f.read(256)
    if len(image) < 112 or struct.unpack_from("<I", image, 32)[0] != 0xABCD5432:
        raise SiteError("%s has no app description" % os.path.relpath(path))
    text = lambda a, b: image[a:b].split(b"\0")[0].decode("ascii", "replace")
    return text(48, 80), text(80, 112)


def commit():
    if os.environ.get("GITHUB_SHA"):
        return os.environ["GITHUB_SHA"]
    try:
        done = subprocess.run(["git", "-C", REPO, "rev-parse", "HEAD"], capture_output=True, text=True, timeout=10)
        return done.stdout.strip() if done.returncode == 0 else ""
    except (OSError, subprocess.TimeoutExpired):
        return ""


def firmware(build, out):
    """The build's files copied to OUT/firmware, and the manifest describing them."""
    try:
        with open(os.path.join(build, "flasher_args.json"), encoding="utf-8") as f:
            args = json.load(f)
    except (OSError, ValueError) as error:
        raise SiteError("the build has no flasher_args.json (%s): build the firmware first" % error)
    folder = os.path.join(out, "firmware")
    os.makedirs(folder, exist_ok=True)
    parts, app = [], None
    for offset, rel in sorted(args["flash_files"].items(), key=lambda kv: int(kv[0], 16)):
        source = os.path.join(build, rel)
        if not os.path.isfile(source):
            raise SiteError("the build has no %s" % rel)
        name = os.path.basename(rel)
        shutil.copyfile(source, os.path.join(folder, name))
        parts.append({"path": name, "offset": int(offset, 16), "size": os.path.getsize(source), "sha256": sha256_of(source)})
        if rel == args.get("app", {}).get("file"):
            app = source
    for a, b in zip(parts, parts[1:]):
        if a["offset"] + a["size"] > b["offset"]:
            raise SiteError("%s overlaps %s" % (a["path"], b["path"]))
    if app is None:
        raise SiteError("the build's flasher_args.json names no app")
    bootloader = os.path.join(build, args["bootloader"]["file"])
    chip, rev_min, rev_max = image_header(app)
    boot_chip, boot_min, boot_max = image_header(bootloader)
    if boot_chip != chip:
        raise SiteError("the bootloader is for the %s, the firmware for the %s" % (boot_chip, chip))
    version, project = app_description(app)
    if project != "lite":
        raise SiteError("this firmware is %r, not Lite's" % project)
    return {
        "name": "Lite",
        "version": version or "0",
        "built": datetime.date.today().isoformat(),
        "commit": commit(),
        "chip": chip,
        # The stricter of the two images' ranges: the bootloader refuses a chip outside its own, the app outside its.
        "revision": {"min": max(rev_min, boot_min), "max": min(rev_max, boot_max)},
        "flash": args.get("flash_settings", {}),
        "parts": parts,
    }


def card_zip(out, model, mocap):
    """The microSD card's files in one zip, laid out as they go on the card."""
    if sha256_of(model) != MODEL_SHA256:
        raise SiteError("%s is not the listening model Lite expects" % model)
    for name in ("face_landmarker.task", "pose_landmarker_lite.task", "vision_bundle.mjs", "vision_wasm_internal.js",
                 "vision_wasm_internal.wasm", "LICENSE"):
        if not os.path.isfile(os.path.join(mocap, name)):
            raise SiteError("%s has no %s (tools/fetch_mocap_assets.py puts them there)" % (mocap, name))
    folder = os.path.join(out, "card")
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, "lite-card.zip")
    card = os.path.join(REPO, "card")
    with zipfile.ZipFile(path + ".part", "w") as z:
        def add(source, arcname):
            # Pictures, models and the wasm are already packed tightly: kept as they are; the rest compressed.
            compress = zipfile.ZIP_STORED if arcname.endswith((".jpg", ".task", ".wasm", ".mmrt", ".bin")) else zipfile.ZIP_DEFLATED
            z.write(source, arcname, compress_type=compress)
        for sub in ("backgrounds", "voice"):
            for name in sorted(os.listdir(os.path.join(card, sub))):
                if not name.startswith("."):
                    add(os.path.join(card, sub, name), sub + "/" + name)
        for name in sorted(os.listdir(mocap)):
            if not name.startswith("."):
                add(os.path.join(mocap, name), "mocap/" + name)
        add(model, MODEL_NAME)
        add(os.path.join(REPO, "docs", "05-licences.md"), "LICENCES.md")
    os.replace(path + ".part", path)
    return {"path": "card/lite-card.zip", "size": os.path.getsize(path), "sha256": sha256_of(path)}


LICENCES_PAGE = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Licences and notices</title><link rel="stylesheet" href="../style.css"></head>
<body><header><h1>Licences and notices</h1></header><main><section>
<p>This page writes Lite's software with <strong>esptool-js</strong> (Espressif Systems, Apache License 2.0:
<a href="esptool-js-LICENSE.txt">its licence</a>), which carries <strong>pako</strong> (MIT:
<a href="pako-LICENSE.txt">its licence</a>; its zlib port: <a href="pako-zlib-notice.txt">zlib's notice</a>),
<strong>atob-lite</strong> (MIT: <a href="atob-lite-LICENSE.txt">its licence</a>) and Espressif's flasher stubs, which
run in the chip's memory while it writes (Apache License 2.0 or MIT).</p>
<p>Lite's software and the card's files, and every part of them with its licence and notices:
<a href="lite-licences.txt">Lite's licences</a> (the same list the device's settings page shows).</p>
<p><a href="../">Back</a></p>
</section></main></body></html>
"""


def page(out):
    for name in ("index.html", "flash.js", "rules.js", "md5.js", "style.css"):
        shutil.copyfile(os.path.join(PAGE, name), os.path.join(out, name))
    shutil.copyfile(os.path.join(ESPTOOL, "esptool.js"), os.path.join(out, "esptool.js"))
    licences = os.path.join(out, "licences")
    os.makedirs(licences, exist_ok=True)
    for source, name in (("LICENSE", "esptool-js-LICENSE.txt"), ("pako-LICENSE", "pako-LICENSE.txt"),
                         ("pako-zlib-notice.txt", "pako-zlib-notice.txt"), ("atob-lite-LICENSE.md", "atob-lite-LICENSE.txt")):
        shutil.copyfile(os.path.join(ESPTOOL, source), os.path.join(licences, name))
    shutil.copyfile(os.path.join(REPO, "docs", "05-licences.md"), os.path.join(licences, "lite-licences.txt"))
    with open(os.path.join(licences, "index.html"), "w", encoding="utf-8") as f:
        f.write(LICENCES_PAGE)
    open(os.path.join(out, ".nojekyll"), "w").close()   # GitHub Pages: the files as they are


def build_site(build, out, model=None, mocap=None):
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)
    page(out)
    manifest = firmware(build, out)
    if model or mocap:
        if not (model and mocap):
            raise SiteError("the card zip needs both --model and --mocap")
        manifest["card"] = card_zip(out, model, mocap)
    with open(os.path.join(out, "firmware", "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=1)
    return manifest


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--build", default=os.path.join(REPO, "firmware", "build"), help="the firmware build folder")
    parser.add_argument("--out", required=True, help="where to make the site (emptied first)")
    parser.add_argument("--model", help="the listening model (tools/fetch_speech_model.sh fetches it)")
    parser.add_argument("--mocap", help="the phone recorder's files (tools/fetch_mocap_assets.py fetches them)")
    args = parser.parse_args(argv)
    try:
        manifest = build_site(args.build, args.out, args.model, args.mocap)
    except SiteError as error:
        print("make_flash_site: %s" % error, file=sys.stderr)
        return 1
    print("Made the flashing page in %s: Lite %s for the %s (revisions %d to %d)%s" % (
        args.out, manifest["version"], manifest["chip"], manifest["revision"]["min"], manifest["revision"]["max"],
        ", with the card's files" if "card" in manifest else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
