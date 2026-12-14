#!/usr/bin/env python3
"""Lite's copy of the files it shares with the main project (seafire220/repo), kept in shared/.

    python3 tools/sync_shared.py MAIN                copy the shared files from MAIN (a checkout of the main
                                                     project) and record the commit they came from
    python3 tools/sync_shared.py MAIN --check        shared/ is exactly the files of the commit in shared/SOURCE
                                                     (MAIN checked out at that commit); fails otherwise
    python3 tools/sync_shared.py MAIN --behind       which shared files the main project has changed since (MAIN
                                                     at its newest commit); a note, never a failure

Never edit shared/ by hand: change the file in the main project, then copy it here again with the first form.
"""
import argparse
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHARED = os.path.join(HERE, "shared")
SOURCE = os.path.join(SHARED, "SOURCE")
# The main project's files Lite uses, by their path there (kept at the same path under shared/). A path ending
# in "/" is a folder: every file in it, at any depth.
FILES = [
    "stage/motions/library.json",       # the gestures and idle actions the animation director plays
    # Character Studio's steps from a picture to a rigged puppet, which Character Studio Lite runs unchanged
    "studio/refine.py",
    "studio/live2d_export.py",          # (its Puppet: how Standard's renderer works a puppet out)
    "studio/partsplit.py",
    "studio/flatsplit.py",
    "studio/prepare.py",
    "studio/parts_model.py",
    "studio/make_character.py",         # the whole chain, picture to Standard's character, run unchanged
    "core/companion/__init__.py",       # (what make_character uses to write and check a character file)
    "core/companion/package.py",
    "core/companion/vrm.py",
    "studio/requirements.txt",
    "studio/requirements-model.txt",
    # The towns the weather's place is chosen from (GeoNames, CC BY 4.0): Lite searches the same list on the device
    "core/companion/data/places.tsv.gz",
    # The page a phone opens to record a gesture, served unchanged by Lite's device (its routes are Standard's)
    "core/companion/console/record.html",
    "core/companion/console/record.js",
    "core/companion/console/style.css",
    # Software updates: the owner's public key (Lite's updates are signed with the same key as Standard's, their
    # product kept apart in the manifest), and the plain-Python Ed25519 signing Lite's release tool signs with
    "device/config/update-key.pem",
    "device/ed25519.py",
]


def listed(root):
    """Every shared file's path, the folders in FILES opened up, as found under root."""
    out = []
    for entry in FILES:
        if not entry.endswith("/"):
            out.append(entry)
            continue
        folder = os.path.join(root, entry)
        for here, dirs, names in os.walk(folder):
            dirs[:] = [d for d in dirs if d != "__pycache__"]
            for name in names:
                out.append(os.path.relpath(os.path.join(here, name), root).replace(os.sep, "/"))
    return sorted(set(out))


def commit_of(main):
    done = subprocess.run(["git", "-C", main, "rev-parse", "HEAD"], capture_output=True, text=True)
    if done.returncode != 0:
        sys.exit("%s is not a checkout of the main project" % main)
    return done.stdout.strip()


def source():
    try:
        with open(SOURCE) as f:
            return f.read().strip()
    except OSError:
        return ""


def differences(main):
    """The shared files that differ between shared/ and MAIN, each with why."""
    found = []
    wanted = listed(main)
    for path in sorted(set(wanted) | set(listed(SHARED))):
        here, there = os.path.join(SHARED, path), os.path.join(main, path)
        if not os.path.isfile(here):
            found.append("%s: not copied here" % path)
        elif not os.path.isfile(there):
            found.append("%s: gone from the main project" % path)
        else:
            with open(here, "rb") as a, open(there, "rb") as b:
                if a.read() != b.read():
                    found.append("%s: differs" % path)
    for root, dirs, names in os.walk(SHARED):
        dirs[:] = [d for d in dirs if d != "__pycache__"]   # Python's own cache, never committed
        for name in names:
            path = os.path.relpath(os.path.join(root, name), SHARED).replace(os.sep, "/")
            if path != "SOURCE" and path not in wanted and not any(
                    f.endswith("/") and path.startswith(f) for f in FILES):
                found.append("%s: in shared/ but not a shared file (add it to FILES, or take it away)" % path)
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("main", help="a checkout of the main project, seafire220/repo")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="shared/ is exactly the files of the commit in SOURCE")
    mode.add_argument("--behind", action="store_true", help="which shared files the main project changed since")
    args = parser.parse_args()
    if args.check:
        if commit_of(args.main) != source():
            sys.exit("check out the main project at %s (shared/SOURCE) first" % (source() or "?"))
        found = differences(args.main)
        if found:
            print("shared/ is not the main project's files at %s: %s. Copy them again with: python3 "
                  "tools/sync_shared.py MAIN (never edit shared/ by hand)" % (source(), "; ".join(found)))
            return 1
        print("shared/ is the main project's files at %s" % source())
        return 0
    if args.behind:
        found = [d for d in differences(args.main) if not d.endswith("not a shared file (add it to FILES, or take "
                                                                      "it away)")]
        for line in found:
            print("::warning::The main project has changed a shared file since %s: %s. Copy it again with: "
                  "python3 tools/sync_shared.py MAIN" % (source()[:12], line))
        if not found:
            print("shared/ is up to date with the main project's %s" % commit_of(args.main)[:12])
        return 0
    wanted = listed(args.main)
    for entry in FILES:                 # a folder's files the main project no longer has go too
        if entry.endswith("/") and os.path.isdir(os.path.join(SHARED, entry)):
            shutil.rmtree(os.path.join(SHARED, entry))
    for path in wanted:
        os.makedirs(os.path.dirname(os.path.join(SHARED, path)), exist_ok=True)
        shutil.copyfile(os.path.join(args.main, path), os.path.join(SHARED, path))
    with open(SOURCE, "w") as f:
        f.write(commit_of(args.main) + "\n")
    print("Copied %d shared files from the main project at %s" % (len(wanted), commit_of(args.main)[:12]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
