#!/usr/bin/env python3
"""Record Standard's animation director, for Lite's director to be checked against.

    python3 tools/record_standard/record_director.py MAIN [--check]

MAIN is a checkout of the main project (seafire220/repo), normally at the commit in shared/SOURCE. Its stage (Rust)
is copied to build/standard-stage here (MAIN itself is left untouched), lite_trace.rs is added to the copy, and its
test plays the test character (fixtures/fixture.inp) through fixtures/director-script.jsonl, writing every setting
of every frame and every event to fixtures/director.json. With --check, nothing is written: it fails if the
recording is not what MAIN's director gives now. Needs Rust (cargo); the first run builds the stage (minutes).
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
COPY = os.path.join(ROOT, "build", "standard-stage")
TARGET = os.path.join(ROOT, "build", "standard-target")
MOD_LINE = "#[cfg(test)]\nmod lite_trace;\n"


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    stage = os.path.join(os.path.abspath(argv[1]), "stage")
    if not os.path.isfile(os.path.join(stage, "src", "main.rs")):
        sys.exit("%s is not a checkout of the main project (no stage/src/main.rs)" % argv[1])
    if os.path.isdir(COPY):
        shutil.rmtree(COPY)
    shutil.copytree(stage, COPY, ignore=shutil.ignore_patterns("target"))
    shutil.copy(os.path.join(HERE, "lite_trace.rs"), os.path.join(COPY, "src", "lite_trace.rs"))
    main_rs = os.path.join(COPY, "src", "main.rs")
    with open(main_rs, encoding="utf-8") as f:
        text = f.read()
    with open(main_rs, "w", encoding="utf-8") as f:
        f.write(text.rstrip("\n") + "\n\n// Lite's recording of the director (added to this copy only).\n" + MOD_LINE)
    env = dict(os.environ, LITE_FIXTURES=os.path.join(ROOT, "fixtures"), CARGO_TARGET_DIR=TARGET)
    if "--check" not in argv:
        env["LITE_TRACE_WRITE"] = "1"
    run = subprocess.run(["cargo", "test", "--release", "lite_trace", "--", "--test-threads=1"], cwd=COPY, env=env)
    if run.returncode == 0:
        print("fixtures/director.json is what Standard's director gives" if "--check" in argv
              else "wrote fixtures/director.json")
    return run.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv))
