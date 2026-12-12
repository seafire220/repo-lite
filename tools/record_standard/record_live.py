"""Record how Standard copies a person live ("Copy me"), for Lite's (core/src/lite/core/live_motion.*, phone_apps.*)
to be checked against.

    python3 tools/record_standard/record_live.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. From its
core/companion/live_motion.py and phone_apps.py: the phone's address checked (addresses on the home network and
off it, written as Python writes them; none written as IPv4 inside IPv6, which Python 3.12 and 3.13 write
differently); VTube Studio's and iFacialMocap's packets read (good ones, odd ones, broken ones) and made into the
stage's controls; controls mirrored and flipped; uneven frames made steady; and whole sessions of copying, step by
step with a stand-in clock and stage: a source begun, frames from it (the resting pose taken in the first second,
then each frame measured from it, mirrored, flipped, smoothed and sent to the stage at most 30 times a second),
another source's frames refused, nobody in view, the character speaking (its mouth its own), recentred, recorded
into a gesture (too short, a few seconds, stopped by itself at 20), quiet, ended, and the status after each step.
The movements are made here from formulas, so nothing of anyone's is in them. The result goes to fixtures/live.json.
With --check, nothing is written: it fails if the recording is not what MAIN gives now.
"""
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FIXTURE = os.path.join(HERE, "..", "..", "fixtures", "live.json")

ADDRESSES = ["192.168.1.40", " 10.0.0.7 ", "172.16.5.4", "172.32.0.1", "127.0.0.1", "169.254.10.20", "8.8.8.8",
             "1.1.1.1", "100.64.1.1", "224.0.0.251", "255.255.255.255", "0.0.0.0", "192.168.1.256", "192.168.01.1",
             "192.168.1", "192.168.1.40.5", "", "phone", "fe80::1", "FE80:0:0:0:0:0:0:1", "fe80::1%wlan0", "::1",
             "::", "fd12:3456:789a::1", "fc00::", "2001:4860:4860::8888", "2001:db8::1", "ff02::1", "1::2::3",
             "12345::1", ":1", "1:", "1:2:3:4:5:6:7:8", "1:0:0:2:0:0:0:3", "fe80::192.168.1.4", "192.168.1.40%eth0"]

VTS = [
    {"FaceFound": True, "Rotation": {"x": 5.5, "y": -12.25, "z": 3.0},
     "BlendShapes": [{"k": "EyeBlinkLeft", "v": 0.25}, {"k": "eyeBlinkRight", "v": 0.75}, {"k": "JawOpen", "v": 0.5},
                     {"k": "MouthSmileLeft", "v": 0.6}, {"k": "mouthSmileRight", "v": 0.4}, {"k": "BrowInnerUp", "v": 1.5},
                     {"k": "EyeSquintLeft", "v": -0.2}, {"k": "", "v": 0.3}, {"k": "eyeLookInLeft", "v": "0.5"}]},
    {"FaceFound": False, "Rotation": {"x": 1}},
    {"FaceFound": 1, "Rotation": {"x": 350, "y": -190, "z": 540}},
    {"FaceFound": "yes", "Rotation": None, "BlendShapes": []},
    {"FaceFound": True, "Rotation": {"x": "12.5", "y": True}},
    {"FaceFound": True, "Rotation": [1, 2]},
    {"FaceFound": True, "BlendShapes": [{"k": "jawOpen", "v": None}]},
    {"FaceFound": True, "BlendShapes": [{"k": "jawOpen", "v": "nan"}]},
    {"FaceFound": True, "BlendShapes": [{"k": "jawOpen"}, {"k": 5, "v": 0.5}]},
    {"FaceFound": True, "BlendShapes": "jawOpen"},
    {"FaceFound": True, "BlendShapes": {"k": "jawOpen"}},
    {"FaceFound": True, "BlendShapes": [3]},
    {"FaceFound": True, "Rotation": {"x": "high"}},
    {"FaceFound": True, "Rotation": {"x": 1e400}},
    [1, 2, 3],
    {},
]
VTS_RAW = [b"not json", b"\xff\xfe", "{\"FaceFound\": true, \"Rotation\": {\"y\": 30}}".encode()]

IFM = [
    "mouthSmile_R-35|eyeBlink_L-100|jawOpen-20|browInnerUp-150|=head#-10.5,20.25,5,0.1,0.2,0.3|rightEye#1,2,3|",
    "mouthSmile_R&35|eyeBlink_L&100|jawOpen&20|=head#350,-20,190.5",
    "jawOpen-20|cheekPuff-x|=head#1,2,3",
    "jawOpen-20|=head#1,2",
    "jawOpen-20|=head#1,two,3",
    "jawOpen-20",
    "=head#0,0,0",
    "  eye1Blink_L-50 | 9-1 |-5|=head# 1 , 2 , 3 |",
    "jawOpen-nan|mouthClose-inf|=head#4,5,6",
    "a&b&30|c-d-40|=head#1,2,3|=head#7,8,9",
    "jawOpen-1_0|=head#1_0,2,3",
    "jawOpen-0x10|=head#1,2,3",
]
IFM_RAW = [b"jawOpen-20|=head#1,2,3\xc3\xa9"]


def motion(t, extra=0.0):
    """A person moving: the head turning and nodding, the mouth and smile, an arm, all from formulas."""
    return {"head_yaw": round(0.25 + 0.4 * math.sin(1.3 * t) + extra, 6),
            "head_pitch": round(-0.1 + 0.2 * math.sin(0.7 * t + 1), 6),
            "head_roll": round(0.05 * math.cos(2.1 * t), 6),
            "gaze_x": round(0.3 * math.sin(0.5 * t), 6),
            "mouth_open": round(max(0.0, 0.5 * math.sin(3 * t)), 6),
            "smile": round(0.2 + 0.3 * math.sin(0.4 * t), 6),
            "blink": round(1.0 if int(t * 10) % 37 == 0 else 0.0, 6),
            "arm_left": round(0.2 + 0.3 * max(0.0, math.sin(t)), 6),
            "arm_left_b": round(0.1 * math.sin(2 * t), 6)}


def session(L, P):
    """A whole session of copying, step by step, with a stand-in clock and stage."""
    clock = {"t": 100.0}
    sent = []
    changed = [0]
    speaking = [False]

    class Stage:
        def send(self, message):
            sent.append(message)

    live = L.LiveMotion(Stage(), clock=lambda: clock["t"], speaking=lambda: speaking[0],
                        changed=lambda: changed.__setitem__(0, changed[0] + 1))
    steps = []

    def step(op, **args):
        if "t" in args:
            clock["t"] = args["t"]
        before = len(sent)
        changed[0] = 0
        result = None
        try:
            if op == "begin":
                live.begin(args["kind"], args.get("label", ""), mirror=args.get("mirror"), flip=args.get("flip", False))
            elif op == "end":
                live.end(args.get("kind"))
            elif op == "frame":
                result = live.frame(dict(args["controls"]), args["kind"])
            elif op == "recentre":
                live.recentre()
            elif op == "mirror":
                live.set_mirror(args["on"])
            elif op == "flip":
                live.set_flip(args["on"])
            elif op == "speaking":
                speaking[0] = args["on"]
            elif op == "start_recording":
                live.start_recording()
                result = True
            elif op == "stop_recording":
                result = {k: [[a, b] for a, b in v] for k, v in live.stop_recording().items()}
            elif op == "status":
                pass
        except ValueError as error:
            result = {"error": str(error)}
        steps.append({"op": op, "args": args, "result": result, "sent": sent[before:], "changed": changed[0],
                      "status": live.status()})

    step("status")
    step("frame", kind="app", controls=motion(0), t=100.0)              # no source yet: refused
    step("start_recording")                                              # nothing to record
    step("begin", kind="app", label="VTube Studio or MeowFace", mirror=True, flip=False)
    t = 100.0
    for i in range(45):                                                  # the first second: the resting pose
        t = round(100.0 + i / 30 + (0.004 if i % 3 == 1 else 0.0), 6)
        step("frame", kind="app", controls=motion(i / 30), t=t)
    step("start_recording", t=t + 0.01)
    step("frame", kind="browser", controls=motion(1.5), t=round(t + 0.02, 6))   # another source: refused
    step("frame", kind="app", controls={}, t=round(t + 0.05, 6))                # nobody in view
    for i in range(45, 70):
        t = round(100.0 + i / 30, 6)
        step("frame", kind="app", controls=motion(i / 30), t=t)
    step("stop_recording", t=round(t + 0.01, 6))                         # too short
    step("mirror", on=False)
    step("flip", on=True)
    step("speaking", on=True)
    for i in range(70, 80):
        t = round(100.0 + i / 30, 6)
        step("frame", kind="app", controls=motion(i / 30), t=t)
    step("speaking", on=False)
    step("start_recording", t=round(t + 0.01, 6))
    for i in range(80, 170):                                              # three seconds, unevenly
        t = round(100.0 + i / 30 + (0.011 if i % 4 == 2 else 0.0), 6)
        step("frame", kind="app", controls=motion(i / 30, 0.2 * math.sin(i / 9)), t=t)
    step("status", t=round(t + 0.5, 6))
    step("stop_recording", t=round(t + 0.6, 6))
    step("stop_recording", t=round(t + 0.7, 6))                           # nothing being recorded
    step("status", t=round(t + 2.5, 6))                                  # quiet: no frames for over two seconds
    step("recentre")
    step("start_recording", t=round(t + 2.6, 6))                         # hold still first
    t0 = t + 3.0
    for i in range(40):
        t = round(t0 + i / 30, 6)
        step("frame", kind="app", controls=motion(6 + i / 30), t=t)
    step("start_recording", t=round(t + 0.01, 6))
    for i in range(40, 40 + 20 * 15 + 10):                              # 20 seconds at 15 a second: stops by itself
        t = round(t0 + 40 / 30 + (i - 40) / 15, 6)
        step("frame", kind="app", controls=motion(6 + i / 30, 0.3 * math.sin(i / 17)), t=t)
    step("stop_recording", t=round(t + 0.1, 6))                          # what stopped by itself, once
    step("stop_recording", t=round(t + 0.2, 6))
    step("begin", kind="browser", label="the phone's live camera")       # another source takes over
    step("end", kind="app")                                              # not the one copied now: nothing
    step("frame", kind="browser", controls=motion(0.5), t=round(t + 0.3, 6))
    step("end", kind="browser")
    step("end")
    return steps


def record(main):
    sys.path.insert(0, os.path.join(main, "core"))
    from companion import live_motion as L, phone_apps as A, phone_record as P  # noqa: E402  (the main project's)
    addresses = []
    for text in ADDRESSES:
        try:
            addresses.append({"text": text, "address": A.phone_address(text)})
        except ValueError as error:
            addresses.append({"text": text, "why": str(error)})
    packets = []
    for data in [json.dumps(p).encode() for p in VTS] + VTS_RAW:
        frame = A.parse_vts(data)
        packets.append({"app": "vts", "data": data.decode("latin-1"), "frame": frame, "controls": A.app_controls(frame)})
    for data in [p.encode() for p in IFM] + IFM_RAW:
        frame = A.parse_ifm(data)
        packets.append({"app": "ifm", "data": data.decode("latin-1"), "frame": frame, "controls": A.app_controls(frame)})
    sample = {"head_yaw": 0.5, "head_roll": -0.25, "head_pitch": 0.125, "gaze_x": 0.3, "gaze_y": -0.2, "arm_left": 0.4,
              "arm_left_b": 0.1, "arm_right": 0.7, "body_yaw": 0.2, "body_roll": -0.1, "smile": 0.6, "mouth_open": 0.3}
    uneven = [(100.0, {"a": 1}), (100.05, {"a": 2}), (100.13, {"a": 3}), (100.2, {"a": 4}), (100.21, {"a": 5}),
              (100.4, {"a": 6}), (100.62, {"a": 7}), (101.03, {"a": 8})]
    return {"note": "Made by tools/record_standard/record_live.py from the main project; do not edit.",
            "rate": L.RATE, "calibrate": L.CALIBRATE, "record_fps": L.RECORD_FPS, "lost": L.LOST,
            "apps": A.APPS, "vts_port": A.VTS_PORT, "ifm_port": A.IFM_PORT, "ifm_hello": A.IFM_HELLO.decode(),
            "addresses": addresses, "packets": packets,
            "mirrored": L.mirrored(sample), "flipped": L.flipped(sample),
            "resampled": {"frames": [[t, c] for t, c in uneven], "fps": 15, "steady": L.resample(uneven, 15)},
            "session": session(L, P)}


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    now = json.loads(json.dumps(record(os.path.abspath(argv[1]))))
    if "--check" in argv:
        with open(FIXTURE, encoding="utf-8") as f:
            kept = json.load(f)
        if now != kept:
            print("Standard's Copy me no longer does what fixtures/live.json holds: record it again "
                  "(python3 tools/record_standard/record_live.py MAIN) and make Lite's follow")
            return 1
        print("fixtures/live.json is what Standard's Copy me does")
        return 0
    with open(FIXTURE, "w", encoding="utf-8") as f:
        json.dump(now, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("wrote fixtures/live.json")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
