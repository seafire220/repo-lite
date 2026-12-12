"""Record how Standard makes gestures from a phone's landmarks, for Lite's (core/src/lite/core/mocap.*,
phone_record.*) to be checked against.

    python3 tools/record_standard/record_mocap.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. From its
core/companion/mocap.py and phone_record.py: what the phone is told to send (the layout); single frames' controls
from face points, expression scores and body points (the head's turn, nod and tilt, the gaze, brows, smile and mouth,
the shoulders and the body's tilt, each arm at the shoulder and elbow, joints the body model is unsure of); whole
recordings made into clips (a nod, a head shake, a wave, a shrug, a smile, a lean, people half out of the picture, a
still person, recordings too short, too long, too quick or too slow, and ones that break the rules, each refused in
Standard's words), with what the clip does in words, the library entry, mirrored; long busy tracks thinned to the
library's limit; and gesture names from what the owner typed. The recordings are made here from formulas (a seeded
random wobble on top), so nothing of anyone's is in them. The result goes to fixtures/mocap.json. With --check,
nothing is written: it fails if the recording is not what MAIN gives now.
"""
import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "mocap.json")


def face_points(yaw=0.0, pitch=0.0, roll=0.0, cx=0.5, cy=0.4, size=0.2):
    """MediaPipe's six face points (eye corners, nose, cheeks, chin) for a head turned, nodded and tilted (as
    fractions of the picture)."""
    c, s = math.cos(roll), math.sin(roll)

    def at(x, y):
        return [round(cx + (x * c - y * s) * size, 6), round(cy + (x * s + y * c) * size, 6)]
    return [at(-0.35, -0.1), at(0.35, -0.1), at(0.6 * yaw, 0.15 + 0.25 * pitch), at(-0.6, 0.05), at(0.6, 0.05),
            at(0.0, 0.6)]


def blend(names, **scores):
    return [round(float(scores.get(n, 0.0)), 6) for n in names]


def pose_points(joints, shrug=0.0, lean=0.0, wave=0.0, unsure=(), cx=0.5):
    """MediaPipe's body points ([x, y, z, visibility]) for a person shrugging, leaning and waving."""
    c, s = math.cos(lean), math.sin(lean)
    base = {"nose": (0.0, -0.25), "shoulder_l": (-0.18, 0.0 - shrug), "shoulder_r": (0.18, 0.0 - shrug),
            "elbow_l": (-0.25, 0.22), "wrist_l": (-0.27, 0.42),
            "elbow_r": (0.25 + 0.15 * wave, 0.22 - 0.25 * wave), "wrist_r": (0.27 + 0.2 * wave, 0.42 - 0.6 * wave),
            "hip_l": (-0.12, 0.5), "hip_r": (0.12, 0.5)}
    out = []
    for name in joints:
        x, y = base[name]
        out.append([round(cx + x * c - y * s, 6), round(0.55 + x * s + y * c, 6), round(-0.1 * (name == "nose"), 6),
                    0.3 if name in unsure else 0.95])
    return out


def recording(M, P, seconds=3.0, fps=15, motion=None, rng=None, face=True, body=True, faces_missing=(),
              width=720, height=1280):
    """A recording as a phone sends it: `motion(t)` gives the movement at each moment."""
    rng = rng or random.Random(1)
    joints = list(M.POSE)
    frames = []
    count = int(round(seconds * fps)) + 1
    for i in range(count):
        t = i / fps
        m = motion(t) if motion else {}
        wobble = lambda: rng.uniform(-0.004, 0.004)  # noqa: E731
        f = {"face": None, "blend": None, "pose": None}
        r5 = lambda x: round(x, 5)  # noqa: E731
        if face and i not in faces_missing:
            f["face"] = [[r5(x + wobble()), r5(y + wobble())] for x, y in face_points(m.get("yaw", 0), m.get("pitch", 0),
                                                                                      m.get("roll", 0))]
            f["blend"] = [r5(v) for v in blend(M.BLENDSHAPES, **m.get("blend", {}))]
        if body:
            f["pose"] = [[r5(x + wobble()), r5(y + wobble()), z, v] for x, y, z, v in
                         pose_points(joints, m.get("shrug", 0), m.get("lean", 0), m.get("wave", 0), m.get("unsure", ()))]
        frames.append(f)
    return {"fps": fps, "width": width, "height": height, "frames": frames}


def bump(t, start, end, height=1.0):
    """0 outside [start, end], rising to `height` in its middle."""
    if t <= start or t >= end:
        return 0.0
    return height * math.sin(math.pi * (t - start) / (end - start))


def record(main):
    sys.path.insert(0, os.path.join(main, "core"))
    from companion import mocap as M  # noqa: E402  (the main project's)
    from companion import phone_record as P  # noqa: E402
    out = {"layout": P.LAYOUT, "max_seconds": P.MAX_SECONDS, "fps_range": list(P.FPS_RANGE),
           "found_at_least": P.FOUND_AT_LEAST, "moves": P.MOVES}
    # ----- single frames
    joints = list(M.POSE)
    frames = []
    for yaw, pitch, roll in [(0, 0, 0), (0.4, 0, 0), (-0.5, 0.3, 0), (0, -0.4, 0.2), (0.2, 0.2, -0.3)]:
        face = {i: (x * 720, y * 1280) for i, (x, y) in zip(M.FACE_POINTS, face_points(yaw, pitch, roll))}
        frames.append({"face": face_points(yaw, pitch, roll), "controls": M.frame_controls(face=face)})
    for scores in [{}, {"eyeLookInRight": 0.6, "eyeLookOutLeft": 0.5}, {"eyeLookUpLeft": 0.7, "eyeLookUpRight": 0.6},
                   {"browInnerUp": 0.5, "browOuterUpLeft": 0.4, "browDownRight": 0.2},
                   {"mouthSmileLeft": 0.8, "mouthSmileRight": 0.7, "mouthFrownLeft": 0.1, "eyeSquintLeft": 0.4},
                   {"jawOpen": 0.9, "eyeBlinkLeft": 1.0, "eyeBlinkRight": 0.6}]:
        b = dict(zip(M.BLENDSHAPES, blend(M.BLENDSHAPES, **scores)))
        frames.append({"blend": blend(M.BLENDSHAPES, **scores), "controls": M.frame_controls(blend=b)})
    for shrug, lean, wave, unsure in [(0, 0, 0, ()), (0.06, 0, 0, ()), (0, 0.2, 0, ()), (0, 0, 1.0, ()),
                                      (0.03, -0.15, 0.6, ()), (0, 0, 1.0, ("wrist_r",)), (0, 0, 0, ("shoulder_l",)),
                                      (0, 0, 0, ("nose", "elbow_l"))]:
        pts = pose_points(joints, shrug, lean, wave, unsure)
        pose = {n: (x * 720, y * 1280, z * 720, v) for n, (x, y, z, v) in zip(joints, pts)}
        frames.append({"pose": pts, "controls": M.frame_controls(pose=pose)})
    out["frames"] = frames
    # ----- whole recordings
    cases = {
        "nod": dict(motion=lambda t: {"pitch": bump(t, 0.6, 1.4, 0.9) - bump(t, 1.4, 2.2, 0.5)}),
        "shake": dict(motion=lambda t: {"yaw": 0.5 * math.sin(2 * math.pi * 1.5 * t) * bump(t, 0.4, 2.6)}),
        "wave": dict(motion=lambda t: {"wave": bump(t, 0.5, 2.5) * (0.8 + 0.2 * math.sin(2 * math.pi * 2 * t))}),
        "shrug": dict(motion=lambda t: {"shrug": bump(t, 0.6, 2.0, 0.07), "blend": {"browInnerUp": bump(t, 0.6, 2.0, 0.6)}}),
        "smile": dict(motion=lambda t: {"blend": {"mouthSmileLeft": bump(t, 0.5, 2.5, 0.9), "mouthSmileRight": bump(t, 0.5, 2.5, 0.8),
                                                  "eyeSquintLeft": bump(t, 0.5, 2.5, 0.5), "eyeSquintRight": bump(t, 0.5, 2.5, 0.5)}}),
        "lean_and_tilt": dict(motion=lambda t: {"lean": bump(t, 0.5, 2.5, 0.25), "roll": bump(t, 0.5, 2.5, 0.3)}),
        "face_only": dict(body=False, motion=lambda t: {"yaw": bump(t, 0.5, 2.0, 0.5), "blend": {"jawOpen": bump(t, 1.0, 2.0, 0.8)}}),
        "body_only": dict(face=False, motion=lambda t: {"wave": bump(t, 0.5, 2.5)}),
        "arm_unsure": dict(motion=lambda t: {"wave": bump(t, 0.5, 2.5), "unsure": ("wrist_r",) if 1.0 < t < 1.6 else ()}),
        "face_lost_a_while": dict(body=False, faces_missing=set(range(10, 16)), motion=lambda t: {"pitch": bump(t, 0.5, 2.5, 0.8)}),
        "slow_phone": dict(fps=2, seconds=6.0, motion=lambda t: {"yaw": bump(t, 1.0, 5.0, 0.6)}),
        "quick_phone": dict(fps=30, seconds=2.0, motion=lambda t: {"pitch": bump(t, 0.4, 1.6, 0.8)}),
        "longest": dict(fps=30, seconds=20.0, body=False, motion=lambda t: {"yaw": 0.4 * math.sin(t)}),
        "still": dict(motion=lambda t: {}),
        "too_short": dict(seconds=0.4),
        "too_long": dict(fps=10, seconds=21.0, face=False, body=False),
        "too_many_frames": dict(fps=30, seconds=20.04, face=False, body=False),
        "nobody": dict(face=False, body=False),
        "mostly_nobody": dict(body=False, faces_missing=set(range(0, 30)), motion=lambda t: {"pitch": bump(t, 0.5, 2.5, 0.8)}),
        "wide_picture": dict(width=1920, height=1080, motion=lambda t: {"yaw": bump(t, 0.5, 2.5, 0.6)}),
    }
    clips = []
    for name, opts in sorted(cases.items()):
        rng = random.Random(len(name))
        body = recording(M, P, rng=rng, **opts)
        case = {"name": name, "payload": body}
        try:
            tracks, moves = P.make_clip(body)
            case.update(tracks=tracks, moves=moves, entry=P.entry(tracks), mirrored=P.entry(tracks, mirror=True),
                        idle=P.entry(tracks, kind="idle", words="a little stretch"))
        except ValueError as error:
            case["refused"] = str(error)
        clips.append(case)
    out["clips"] = clips
    # ----- payloads that break the rules
    good = recording(M, P, seconds=1.2, motion=lambda t: {"pitch": bump(t, 0.3, 0.9, 0.8)})
    bad = []
    variants = [
        ("not an object", [1, 2]), ("no fps", {k: v for k, v in good.items() if k != "fps"}),
        ("fps true", dict(good, fps=True)), ("fps low", dict(good, fps=1.5)), ("fps high", dict(good, fps=31)),
        ("fps text", dict(good, fps="15")), ("width small", dict(good, width=10)), ("height huge", dict(good, height=9000)),
        ("frames missing", {k: v for k, v in good.items() if k != "frames"}), ("one frame", dict(good, frames=good["frames"][:1])),
        ("frames object", dict(good, frames={"a": 1})),
        ("a frame not an object", dict(good, frames=good["frames"][:3] + [5] + good["frames"][4:])),
        ("face short", dict(good, frames=[dict(good["frames"][0], face=good["frames"][0]["face"][:5])] + good["frames"][1:])),
        ("face point long", dict(good, frames=[dict(good["frames"][0], face=[[0.1, 0.2, 0.3]] * 6)] + good["frames"][1:])),
        ("face x far", dict(good, frames=[dict(good["frames"][0], face=[[3.5, 0.2]] * 6)] + good["frames"][1:])),
        ("blend short", dict(good, frames=[dict(good["frames"][0], blend=[0.1] * 5)] + good["frames"][1:])),
        ("blend above one", dict(good, frames=[dict(good["frames"][0], blend=[1.2] * len(M.BLENDSHAPES))] + good["frames"][1:])),
        ("pose short", dict(good, frames=[dict(good["frames"][0], pose=good["frames"][0]["pose"][:3])] + good["frames"][1:])),
        ("pose point short", dict(good, frames=[dict(good["frames"][0], pose=[[0.1, 0.2, 0.0]] * len(M.POSE))] + good["frames"][1:])),
        ("pose z far", dict(good, frames=[dict(good["frames"][0], pose=[[0.1, 0.2, 6.0, 0.9]] * len(M.POSE))] + good["frames"][1:])),
        ("visibility above one", dict(good, frames=[dict(good["frames"][0], pose=[[0.1, 0.2, 0.0, 1.5]] * len(M.POSE))] + good["frames"][1:])),
        ("a nan", dict(good, frames=[dict(good["frames"][0], face=[[float("nan"), 0.2]] * 6)] + good["frames"][1:])),
    ]
    for label, body in variants:
        try:
            P.make_clip(json.loads(json.dumps(body)) if label != "a nan" else body)
            bad.append({"label": label, "payload": body, "kept": True})
        except ValueError as error:
            bad.append({"label": label, "payload": body if label != "a nan" else None, "refused": str(error)})
    out["refused"] = bad
    # ----- busy tracks thinned to the library's limit
    busy = {"head_yaw": [[round(i / 30, 3), round(0.5 * math.sin(i * 0.9) if 0 < i < 599 else 0.0, 3)] for i in range(600)]}
    thinned = P.fit_keys(busy)
    out["fit"] = {"tracks": busy, "kept": thinned}
    out["names"] = {label: P.gesture_name(label) for label in
                    ["Little dance!", "  wave  ", "", None, "Ünïcode Dance", "a" * 60, "___", "2 hands", "Hi-five"]
                    if label is not None}
    out["names_none"] = P.gesture_name(None)
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    now = json.loads(json.dumps(record(os.path.abspath(argv[1]))))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's gestures from a phone no longer come out as fixtures/mocap.json holds: record it again "
                  "(python3 tools/record_standard/record_mocap.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/mocap.json is what Standard makes of a phone's landmarks")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/mocap.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
