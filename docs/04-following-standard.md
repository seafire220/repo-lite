# How Lite follows Standard

Lite is a separate product in its own repository, and nothing in the main project (seafire220/repo) changes for
it (decision L-008, the main project's D-089). It follows Standard in three ways, each checked on GitHub:

1. **A pinned copy of what it takes** (`shared/`, refreshed with `python3 tools/sync_shared.py MAIN`): the animation
   library, and Character Studio's steps from a picture to a rigged puppet, which Character Studio Lite runs
   unchanged. `shared/SOURCE` is the main project's commit they came from. The **Shared files** check fails if they
   were edited here, and notes when the main project has changed them since.
2. **Recordings of Standard's behaviour** (`fixtures/`), made by running Standard's own code from a checkout of
   the main project (MAIN), which is left untouched:
   - `tools/record_standard/record_director.py MAIN`: Standard's animation director (its Rust stage, built in a
     copy under `build/`) playing the test character through a scripted conversation: `fixtures/director.json`;
   - `tools/record_standard/record_planner.py MAIN`: Standard's speech planner on a set of sentences:
     `fixtures/planner.json`;
   - `tools/record_standard/record_frames.py STAGE`: Standard's stage drawing the test character in 16 poses:
     `fixtures/frames/`.
   The **Standard's recordings** check makes the first two again from the commit in `shared/SOURCE` and fails if
   they differ: when the copy is refreshed and Standard's director or planner changed, the recording is made again
   and Lite's rewrite is made to match it.
3. **Lite's tests** replay the recordings: the director frame by frame, the planner sentence by sentence, the
   drawings pixel by pixel (`tests/`).
