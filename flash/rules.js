// What the flashing page decides for itself, apart from the board and the browser (docs/09-flashing.md): whether a
// chip can run the firmware described, and how what happens is said. Tested with node (tests/flash_page.test.mjs).

// A chip revision as Espressif writes it: 301 is "v3.1".
export function revisionText(revision) {
  return "v" + Math.floor(revision / 100) + "." + (revision % 100);
}

// Megabytes, as a person reads them.
export function sizeText(bytes) {
  return bytes >= 1e6 ? (bytes / 1e6).toFixed(1) + " MB" : Math.max(1, Math.round(bytes / 1e3)) + " KB";
}

// What the manifest says this page installs, in a sentence.
export function versionText(manifest) {
  if (!manifest.version || manifest.version === "0") return "a development build of Lite (" + (manifest.built || "date unknown") + ")";
  return "Lite version " + manifest.version + (manifest.built ? " (" + manifest.built + ")" : "");
}

// Why this board's chip cannot take this firmware, or null when it can. Nothing has been written when this is said.
export function chipProblem(manifest, chipName, revision) {
  if (chipName !== manifest.chip) {
    return "This board's chip is an " + chipName + ". Lite's software is for the " + manifest.chip +
      " of the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B. Nothing was written.";
  }
  const { min, max } = manifest.revision;
  if (revision < min) {
    return "This board's " + chipName + " is revision " + revisionText(revision) + ", an earlier design than this build of " +
      "Lite is made for (revision " + revisionText(min) + " and later). It needs a build of its own: tell Lite's maker " +
      "which revision your board has. Nothing was written.";
  }
  if (revision > max) {
    return "This board's " + chipName + " is revision " + revisionText(revision) + ", newer than this build of Lite " +
      "knows (up to " + revisionText(max) + "). Nothing was written.";
  }
  return null;
}

// What a manifest lacks, if anything (the page refuses to install from one that is not whole).
export function manifestProblems(m) {
  const problems = [];
  if (!m || typeof m !== "object") return ["the description of the firmware could not be read"];
  if (typeof m.chip !== "string") problems.push("it names no chip");
  if (!m.revision || !Number.isInteger(m.revision.min) || !Number.isInteger(m.revision.max)) problems.push("it names no chip revisions");
  if (!Array.isArray(m.parts) || m.parts.length === 0) problems.push("it lists nothing to write");
  else {
    const parts = [...m.parts].sort((a, b) => a.offset - b.offset);
    for (let i = 0; i < parts.length; i++) {
      const p = parts[i];
      if (typeof p.path !== "string" || !Number.isInteger(p.offset) || !Number.isInteger(p.size) || typeof p.sha256 !== "string")
        problems.push("a part is not described whole");
      else if (i > 0 && parts[i - 1].offset + parts[i - 1].size > p.offset) problems.push(p.path + " overlaps the part before it");
    }
  }
  return problems;
}

// How far writing has got, all parts together, from esptool-js's report for one part (its compressed bytes sent of
// that part's total): a fraction from 0 to 1, each part counted by its own size.
export function progress(parts, index, written, total) {
  const all = parts.reduce((sum, p) => sum + p.size, 0);
  const before = parts.slice(0, index).reduce((sum, p) => sum + p.size, 0);
  const share = total > 0 ? Math.min(1, written / total) : 1;
  return all > 0 ? (before + share * parts[index].size) / all : 1;
}

// What went wrong, in words the owner can act on; "" when the owner chose not to go on (closed the list of ports).
export function errorText(error) {
  const name = error && error.name ? error.name : "";
  const message = error && error.message ? String(error.message) : String(error || "");
  if (name === "NotFoundError" && /no port selected|no device selected/i.test(message)) return "";
  if (name === "NotFoundError") return "";
  if (/Failed to open serial port|port is already open|Access denied/i.test(message) || name === "InvalidStateError" ||
      (name === "NetworkError" && /open/i.test(message))) {
    return "The computer could not open the board's port. Another program may be using it (a serial monitor, Arduino " +
      "or ESP-IDF): close it, then press Connect again.";
  }
  if (/Failed to connect with the device|Wrong boot mode|getting no sync reply/i.test(message)) {
    return "The board did not answer. Hold its BOOT button, press and let go of RESET, let go of BOOT, then press " +
      "Connect again. If it still does not answer, try another USB cable: some only charge.";
  }
  if (/MD5 of file does not match/i.test(message)) {
    return "What was written did not read back the same. Press Install again; if it happens again, try another USB " +
      "cable or port.";
  }
  if (/device has been lost|disconnected|NetworkError|The device was disconnected|Timeout|timed out/i.test(message + " " + name)) {
    return "The connection to the board was lost. Plug it in again and start over: until Lite is written whole, the " +
      "board starts as it did before.";
  }
  return "Something went wrong: " + message;
}
