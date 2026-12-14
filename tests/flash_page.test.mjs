// The flashing page's own rules and its MD5 (flash/rules.js, flash/md5.js), with node's test runner:
//   node --test tests/flash_page.test.mjs
import { test } from "node:test";
import assert from "node:assert/strict";
import { createHash, randomBytes } from "node:crypto";
import { chipProblem, errorText, manifestProblems, progress, revisionText, sizeText, versionText } from "../flash/rules.js";
import { md5 } from "../flash/md5.js";

const manifest = {
  version: "2026.12.14", built: "2026-12-14", chip: "ESP32-P4", revision: { min: 301, max: 399 },
  parts: [
    { path: "bootloader.bin", offset: 0x2000, size: 23904, sha256: "a" },
    { path: "partition-table.bin", offset: 0x8000, size: 3072, sha256: "b" },
    { path: "ota_data_initial.bin", offset: 0xf000, size: 8192, sha256: "c" },
    { path: "lite.bin", offset: 0x20000, size: 6092224, sha256: "d" },
  ],
};

test("chip revisions are written as Espressif writes them", () => {
  assert.equal(revisionText(301), "v3.1");
  assert.equal(revisionText(103), "v1.3");
  assert.equal(revisionText(300), "v3.0");
});

test("a chip the firmware runs on passes; others are refused, saying nothing was written", () => {
  assert.equal(chipProblem(manifest, "ESP32-P4", 301), null);
  assert.equal(chipProblem(manifest, "ESP32-P4", 399), null);
  const early = chipProblem(manifest, "ESP32-P4", 103);
  assert.match(early, /revision v1\.3, an earlier design/);
  assert.match(early, /v3\.1 and later/);
  assert.match(early, /Nothing was written\.$/);
  assert.match(chipProblem(manifest, "ESP32-P4", 400), /newer than this build of Lite knows/);
  assert.match(chipProblem(manifest, "ESP32-S3", 0), /This board's chip is an ESP32-S3/);
});

test("the version and sizes are said plainly", () => {
  assert.equal(versionText(manifest), "Lite version 2026.12.14 (2026-12-14)");
  assert.equal(versionText({ ...manifest, version: "0" }), "a development build of Lite (2026-12-14)");
  assert.equal(sizeText(6127392), "6.1 MB");
  assert.equal(sizeText(3072), "3 KB");
});

test("a manifest that is not whole is refused", () => {
  assert.deepEqual(manifestProblems(manifest), []);
  assert.deepEqual(manifestProblems(null), ["the description of the firmware could not be read"]);
  assert.ok(manifestProblems({ ...manifest, parts: [] }).includes("it lists nothing to write"));
  const overlapping = { ...manifest, parts: [manifest.parts[0], { ...manifest.parts[1], offset: 0x2010 }] };
  assert.ok(manifestProblems(overlapping).some((p) => p.includes("overlaps")));
  assert.ok(manifestProblems({ ...manifest, revision: {} }).includes("it names no chip revisions"));
});

test("progress counts each part by its size", () => {
  const parts = manifest.parts;
  assert.equal(progress(parts, 0, 0, 100), 0);
  assert.equal(progress(parts, 3, 100, 100), 1);
  const all = parts.reduce((s, p) => s + p.size, 0);
  const firstThree = parts[0].size + parts[1].size + parts[2].size;
  assert.ok(Math.abs(progress(parts, 3, 50, 100) - (firstThree + parts[3].size / 2) / all) < 1e-12);
  assert.ok(progress(parts, 1, 1, 1) < 0.01);   // the small parts are little of the whole
});

test("what went wrong is said so the owner can act on it", () => {
  const named = (name, message) => Object.assign(new Error(message), { name });
  assert.equal(errorText(named("NotFoundError", "Failed to execute 'requestPort' on 'Serial': No port selected by the user.")), "");
  assert.match(errorText(named("NetworkError", "Failed to open serial port.")), /Another program may be using it/);
  assert.match(errorText(named("InvalidStateError", "The port is already open.")), /Another program may be using it/);
  assert.match(errorText(new Error("Failed to connect with the device")), /Hold its BOOT button/);
  assert.match(errorText(new Error("MD5 of file does not match data in flash!")), /did not read back the same/);
  assert.match(errorText(named("NetworkError", "The device has been lost.")), /connection to the board was lost/);
  assert.match(errorText(new Error("something odd")), /^Something went wrong: something odd$/);
});

test("MD5 as RFC 1321 gives it, and as node's own for every length around a block", () => {
  const enc = new TextEncoder();
  assert.equal(md5(enc.encode("")), "d41d8cd98f00b204e9800998ecf8427e");
  assert.equal(md5(enc.encode("abc")), "900150983cd24fb0d6963f7d28e17f72");
  assert.equal(md5(enc.encode("message digest")), "f96b697d7cb7938d525a2f31aaf161d0");
  assert.equal(md5(enc.encode("12345678901234567890123456789012345678901234567890123456789012345678901234567890")),
               "57edf4a22be3c955ac49da2e2107b67a");
  for (const n of [1, 55, 56, 57, 63, 64, 65, 119, 120, 121, 4096, 300 * 1024 + 17]) {
    const b = randomBytes(n);
    assert.equal(md5(new Uint8Array(b)), createHash("md5").update(b).digest("hex"), "length " + n);
  }
});
