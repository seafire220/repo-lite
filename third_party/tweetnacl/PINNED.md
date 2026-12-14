# TweetNaCl, as Lite uses it

The owner's signed software updates are checked on the board with TweetNaCl's Ed25519 (`crypto_sign_open`): the
compact version of NaCl by Daniel J. Bernstein, Bernard van Gastel, Wesley Janssen, Tanja Lange, Peter Schwabe and
Sjaak Smetsers, **in the public domain**. Copied from https://tweetnacl.cr.yp.to/ (release 20140427), unchanged:

| File | SHA-256 |
|---|---|
| `tweetnacl.c` | `02e65bc3013ff2168983365e55906bc783c4c7e0a60d8100f17bb303a17175c4` |
| `tweetnacl.h` | `43f29ad721d9927b747b0100ab4160c119e7bb180c7c98a66e4bf79d31244287` |

Lite's own file beside them: `CMakeLists.txt` (the computer's build; the board builds the same files through
`firmware/components/tweetnacl/`). TweetNaCl asks its user for `randombytes()`; Lite gives it in
`core/src/lite/core/updates.cpp` (only key making uses it, which Lite never does on the device). Its signatures are
RFC 8032's Ed25519, the bytes the owner's release tool makes (`shared/device/ed25519.py`, the main project's);
`tests/test_updates.cpp` checks the two agree.

To refresh: copy both files from a newer release, update the checksums above, and run the tests.
