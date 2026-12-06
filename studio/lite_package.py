"""Lite's character file: what Character Studio Lite makes and the Lite device reads (docs/03-character-file.md).

A zip like Standard's `.char`, but for Lite only (its manifest says `"for": "lite"`), named NAME-lite.char:

    manifest.json        format 1, "for": "lite", id, name, kind "puppet", author, licence, created, capabilities
    persona.md           who the character is (as Standard's)
    voice.json           the voice is chosen on the device; never a key
    behaviour.json       its emotions and how lively it is
    preview.png          a picture for menus
    visual/lite.lpup     the puppet (docs/02-puppet-format.md)
    studio/report.json   how it was made (optional)

Nothing else. Everything is checked when the file is written and when it is read: names, sizes, that nothing
looks like a key, and the puppet's header. A Standard device refuses it (it reads only Standard's files), and the
Lite device refuses Standard's characters, which Character Studio Lite converts instead.
"""
import io
import json
import os
import re
import sys
import zipfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "shared", "core"))
from companion import package as standard  # noqa: E402  (Standard's checks for keys, used unchanged)

FORMAT = 1
MAX_TEXT = 256 * 1024
ALLOWED = {
    "manifest.json": MAX_TEXT,
    "persona.md": MAX_TEXT,
    "voice.json": MAX_TEXT,
    "behaviour.json": MAX_TEXT,
    "preview.png": 4 * 1024 * 1024,
    "visual/lite.lpup": 32 * 1024 * 1024,
    "studio/report.json": MAX_TEXT,
}
REQUIRED = ("manifest.json", "persona.md", "visual/lite.lpup")
MAX_RATIO = 250            # uncompressed / compressed, per file: guards against zip bombs
ID_PATTERN = re.compile(r"[a-z0-9][a-z0-9\-]{0,47}")


class PackageError(ValueError):
    """The character file is unusable; the message says why in plain words."""


def _check_lpup(data):
    if len(data) < 16 or data[:4] != b"LPUP":
        raise PackageError("visual/lite.lpup is not a Lite puppet")
    version, index_bytes, data_bytes = (int.from_bytes(data[i:i + 4], "little") for i in (4, 8, 12))
    if version != 2:
        raise PackageError("the Lite puppet is format %d; this reads format 2 (make it again with Character Studio "
                           "Lite)" % version)
    if 16 + index_bytes + data_bytes != len(data):
        raise PackageError("the Lite puppet is damaged: its sizes do not add up")
    try:
        text = data[16:16 + index_bytes].decode("utf-8")
        json.loads(text)
    except ValueError:
        raise PackageError("the Lite puppet's index is not readable")
    if standard.contains_secret(text):
        raise PackageError("the Lite puppet appears to contain an API key; it was refused")


def _check_manifest(manifest):
    if not isinstance(manifest, dict) or manifest.get("format") != FORMAT:
        raise PackageError("this is not a Lite character file of format %d" % FORMAT)
    if manifest.get("for") != "lite":
        raise PackageError("this character was made for the Raspberry Pi or TV box device; convert it with "
                           "Character Studio Lite")
    if not isinstance(manifest.get("id"), str) or not ID_PATTERN.fullmatch(manifest["id"]):
        raise PackageError("the character id must be 1-48 lowercase letters, digits or dashes")
    name = manifest.get("name")
    if not isinstance(name, str) or not 1 <= len(name.strip()) <= 60:
        raise PackageError("the character needs a name of 1 to 60 characters")


def check(files):
    """Check a character's files (name -> bytes). Raises PackageError."""
    for name, data in files.items():
        limit = ALLOWED.get(name)
        if limit is None:
            raise PackageError("a Lite character holds no file called %s" % name)
        if len(data) > limit:
            raise PackageError("%s is too large" % name)
        if name.endswith((".json", ".md")):
            try:
                text = data.decode("utf-8")
            except UnicodeDecodeError:
                raise PackageError("%s is not UTF-8 text" % name)
            if standard.contains_secret(text):
                raise PackageError("%s appears to contain an API key or password; it was refused" % name)
            if name.endswith(".json"):
                try:
                    json.loads(text)
                except ValueError as error:
                    raise PackageError("%s is not valid JSON (%s)" % (name, error))
    for name in REQUIRED:
        if name not in files:
            raise PackageError("a Lite character needs %s" % name)
    _check_manifest(json.loads(files["manifest.json"]))
    _check_lpup(files["visual/lite.lpup"])


def build(files, manifest):
    """The character file's bytes from name -> bytes (or text) and a manifest. Checked before it is returned."""
    manifest = dict(manifest, format=FORMAT)
    manifest["for"] = "lite"
    files = {k: (v.encode("utf-8") if isinstance(v, str) else v) for k, v in files.items() if k != "manifest.json"}
    files["manifest.json"] = json.dumps(manifest, indent=1, ensure_ascii=False).encode("utf-8")
    check(files)
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for name in ["manifest.json"] + sorted(n for n in files if n != "manifest.json"):
            stored = name.endswith(".png")
            archive.writestr(name, files[name], zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED)
    return out.getvalue()


def open_package(data):
    """A Lite character file's files (name -> bytes), checked. Raises PackageError."""
    try:
        archive = zipfile.ZipFile(io.BytesIO(data))
    except zipfile.BadZipFile:
        raise PackageError("this is not a character file (not a zip file)")
    files = {}
    with archive:
        for info in archive.infolist():
            if info.is_dir():
                continue
            limit = ALLOWED.get(info.filename)
            if limit is None:
                raise PackageError("a Lite character holds no file called %s" % info.filename)
            if info.file_size > limit:
                raise PackageError("%s is too large" % info.filename)
            if info.compress_size and info.file_size / max(info.compress_size, 1) > MAX_RATIO:
                raise PackageError("%s is suspiciously compressed; it was refused" % info.filename)
            with archive.open(info) as f:
                files[info.filename] = f.read(limit + 1)
    check(files)
    return files
