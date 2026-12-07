#!/usr/bin/env python3
"""Character Studio Lite: make a character for Lite, the budget device.

    make_lite_character.py INPUT --name NAME [--out FILE] [--author TEXT] [--persona FILE.md] [--background PICTURE]
                           [--labels MASKS.npz | --see-through DIR --weights FILE] [--device auto|cpu|mps|cuda]
                           [--keep DIR] [--still-arms left,right] [--exact] [--send ADDRESS]

INPUT is one of:

  a picture (.png, .jpg, .jpeg, .webp)   made into a rigged puppet by Character Studio's own steps, unchanged (the
                                         main project's make_character.py, from Lite's pinned copy in shared/):
                                         parts found, layers cut, rigged, head and mouth refined; then made Lite's;
  an Inochi2D puppet (.inp, .inx)        one someone rigged themselves, in Inochi Creator for instance: settings
                                         with one axis or two, masks, blend modes, tints, composites and settings
                                         that change the drawing order, as Standard plays them (what Standard
                                         cannot play is refused with its reason, what it leaves out is listed);
  a Standard character (.char)           one Character Studio made for the Raspberry Pi or TV box device: its puppet,
                                         personality and choices are kept, with its movement settings and the
                                         picture behind it.

Writes NAME-lite.char, Lite's character file (lite_package.py, docs/03-character-file.md), with the puppet as Lite
stores it (lite_export.py, docs/02-puppet-format.md). With --send, it is then sent to the device at ADDRESS, as
Character Studio's "Send to device" does (send_to_device.py; the device's password is asked for). Standard's
Character Studio and its characters are not changed: this is a separate version of it, for Lite.
"""
import argparse
import datetime
import io
import json
import os
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "shared", "studio"))

import lite_export  # noqa: E402
import lite_package  # noqa: E402

PICTURES = (".png", ".jpg", ".jpeg", ".webp")
PUPPETS = (".inp", ".inx")
PERSONA = """# {name}

You are {name}, a character who lives on a small screen on the user's desk
and talks with them by voice.

Describe {name} here: personality, background, likes and dislikes, and how
they treat the user. Keep it in the second person ("You are...").

## How you speak

Your replies are spoken aloud, so keep them short and natural: one to three
sentences unless asked for more. No lists, headings or emoji.

## Greeting

Hi, I'm {name}. What shall we talk about?
"""
BEHAVIOUR = {"emotions": ["neutral", "happy", "sad", "angry", "surprised", "embarrassed"], "idle": {"liveliness": 1.0}}


def slug(name):
    out = "".join(c if c.isalnum() else "-" for c in name.lower()).strip("-")
    while "--" in out:
        out = out.replace("--", "-")
    return (out or "character")[:48]


def from_standard(data, name=None, author="", exact=False):
    """A Standard character file's bytes -> (Lite's files, manifest, report)."""
    try:
        archive = zipfile.ZipFile(io.BytesIO(data))
    except zipfile.BadZipFile:
        raise ValueError("this is not a character file (not a zip file)")
    with archive:
        names = set(archive.namelist())
        puppet_name = next((n for n in ("visual/puppet.inp", "visual/puppet.inx") if n in names), None)
        if not puppet_name:
            raise ValueError("this character has no Inochi2D puppet (Lite plays Inochi2D puppets; a 3D avatar or "
                             "a .model3.json model cannot be made Lite's)")
        manifest = json.loads(archive.read("manifest.json"))
        files = {k: archive.read(k) for k in ("persona.md", "voice.json", "behaviour.json", "preview.png",
                                              "visual/puppet.map.json") if k in names}
        puppet = archive.read(puppet_name)
        picture = next((n for n in ("ui/background.webp", "ui/background.png", "ui/background.jpg") if n in names), None)
        background = archive.read(picture) if picture else None
    lpup, report = lite_export.export(puppet, name=name or manifest.get("name"), exact=exact)
    files["visual/lite.lpup"] = lpup
    if background:
        files["ui/background.jpg"] = background_for_board(background)
    lite_manifest = {"id": manifest.get("id") or slug(name or "character"), "name": name or manifest.get("name", ""),
                     "kind": "puppet", "author": author or manifest.get("author", ""),
                     "licence": manifest.get("licence", ""), "created": datetime.date.today().isoformat(),
                     "capabilities": manifest.get("capabilities", {}), "made_from": "a Standard character"}
    return files, lite_manifest, report


def background_for_board(data):
    """A picture behind the character, as the board reads it best: a JPEG, at most 1280 pixels on its longer side
    (the board decodes it whole into memory; Standard's stage makes larger pictures smaller anyway)."""
    from PIL import Image
    try:
        picture = Image.open(io.BytesIO(data))
        picture.load()
    except Exception:
        raise ValueError("the picture behind the character cannot be read")
    picture = picture.convert("RGB")      # its transparency is not used, as on Standard
    picture.thumbnail((lite_package.LARGEST_BACKGROUND, lite_package.LARGEST_BACKGROUND), Image.LANCZOS)
    out = io.BytesIO()
    picture.save(out, "JPEG", quality=90, optimize=True)
    return out.getvalue()


def from_puppet(data, name, author="", exact=False):
    """An Inochi2D puppet's bytes -> (Lite's files, manifest, report)."""
    lpup, report = lite_export.export(data, name=name, exact=exact)
    files = {"persona.md": PERSONA.format(name=name), "behaviour.json": json.dumps(BEHAVIOUR, indent=1),
             "voice.json": json.dumps({"note": "Choose the voice on the device. No keys are stored here."}, indent=1),
             "visual/lite.lpup": lpup}
    # No preview: the device draws its menu picture from the puppet itself.
    manifest = {"id": slug(name), "name": name, "kind": "puppet", "author": author,
                "licence": "Rigged by its maker; the person who added it is responsible for having the right to use it.",
                "created": datetime.date.today().isoformat(), "capabilities": {}, "made_from": "an Inochi2D puppet"}
    return files, manifest, report


def from_picture(path, name, args, work):
    """A picture -> (Lite's files, manifest, report): Character Studio's own chain, then Lite's."""
    import make_character   # the main project's, from the pinned copy
    standard_args = argparse.Namespace(labels=args.labels, see_through=args.see_through, weights=args.weights,
                                       device=args.device, persona=args.persona, author=args.author or "",
                                       live2d=False, still_arms=args.still_arms)
    data, made = make_character.make(path, name, standard_args, work)
    # The character as Standard's Character Studio made it, beside the other working files (kept with --keep).
    with open(os.path.join(work, "standard.char"), "wb") as f:
        f.write(data)
    files, manifest, report = from_standard(data, name, args.author or "", args.exact)
    manifest["made_from"] = "a picture"
    report = dict(report, steps=made.get("steps", []), warnings=made.get("warnings", []))
    return files, manifest, report


def make(path, name, args, work):
    """Lite's character file's bytes, and a report."""
    lower = path.lower()
    if lower.endswith(PICTURES):
        files, manifest, report = from_picture(path, name, args, work)
    elif lower.endswith(PUPPETS):
        with open(path, "rb") as f:
            files, manifest, report = from_puppet(f.read(), name, args.author or "", args.exact)
    elif lower.endswith(".char"):
        with open(path, "rb") as f:
            files, manifest, report = from_standard(f.read(), name, args.author or "", args.exact)
    else:
        raise ValueError("give a picture (.png, .jpg, .webp), an Inochi2D puppet (.inp, .inx) or a character (.char)")
    if args.persona:
        with open(args.persona, encoding="utf-8") as f:
            files["persona.md"] = f.read()
    if getattr(args, "background", None):
        with open(args.background, "rb") as f:
            files["ui/background.jpg"] = background_for_board(f.read())
    files["studio/report.json"] = json.dumps(report, indent=1, default=str)
    return lite_package.build(files, manifest), report


def main(argv):
    parser = argparse.ArgumentParser(description="Character Studio Lite: make a character for Lite.")
    parser.add_argument("input")
    parser.add_argument("--name", required=True)
    parser.add_argument("--out")
    parser.add_argument("--author")
    parser.add_argument("--persona")
    parser.add_argument("--background", help="a picture to show behind the character (made a JPEG of at most 1280 "
                                              "pixels a side)")
    parser.add_argument("--labels")
    parser.add_argument("--see-through")
    parser.add_argument("--weights")
    parser.add_argument("--device", default="auto")
    parser.add_argument("--keep", help="keep the working files in this folder")
    parser.add_argument("--still-arms", default="")
    parser.add_argument("--exact", action="store_true", help="keep every picture in 32 bits per pixel")
    parser.add_argument("--send", metavar="ADDRESS", help="then send it to the device at this address (its password "
                                                          "is asked for, or read from LITE_DEVICE_PASSWORD)")
    args = parser.parse_args(argv[1:])
    sides = {"left": "l", "right": "r"}
    try:
        args.still_arms = {sides[w.strip()] for w in args.still_arms.split(",") if w.strip()}
    except KeyError:
        parser.error("--still-arms takes left, right or left,right")
    out = args.out or slug(args.name) + "-lite.char"
    try:
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            data, report = make(args.input, args.name, args, os.path.abspath(args.keep))
        else:
            with tempfile.TemporaryDirectory() as work:
                data, report = make(args.input, args.name, args, work)
    except (ValueError, RuntimeError, lite_package.PackageError) as error:
        print("cannot make this character for Lite: %s" % error, file=sys.stderr)
        return 1
    with open(out, "wb") as f:
        f.write(data)
    check = report.get("check", {})
    print("wrote %s (%.1f MB): %d parts, %d triangles, within %.3f pixels of the puppet"
          % (out, len(data) / 1e6, report.get("parts", 0), report.get("triangles", 0), check.get("max_px", 0.0)))
    for warning in report.get("warnings", []):
        print("  note: " + warning)
    for left in report.get("left_out", []):
        print("  note: " + left)
    if args.send:
        import send_to_device
        try:
            cid = send_to_device.send(data, args.send, send_to_device.password_from_owner())
        except send_to_device.SendError as error:
            print("made, but not sent: %s" % error, file=sys.stderr)
            return 1
        print("sent: %s is on the device" % cid)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
