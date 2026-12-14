// Lite's flashing page (docs/09-flashing.md): puts Lite's firmware on the board from Chrome or Edge, over a USB cable,
// with esptool-js (Espressif's, third_party/esptool-js). It reads the chip and its revision first and writes nothing
// to a board the firmware would not run on; each part's SHA-256 is checked against the manifest before it is sent,
// and each part's MD5 read back from the board after it is written.
import { ESPLoader, Transport } from "./esptool.js";
import { md5 } from "./md5.js";
import { chipProblem, errorText, manifestProblems, progress, sizeText, versionText } from "./rules.js";

const ROM_BAUD = 115200;
const BAUD = 460800;   // as ESP-IDF's own flash command for this board (idf.py flash)

const $ = (id) => document.getElementById(id);
let manifest = null;
let port = null, transport = null, loader = null;
let busy = false;

function say(text, kind) {
  const el = $("status");
  el.textContent = text;
  el.className = kind || "";
  el.hidden = !text;
}

function log(line) {
  const out = $("log");
  out.textContent += line;
  out.scrollTop = out.scrollHeight;
}

const terminal = {
  clean() {},
  writeLine(line) { log(line + "\n"); },
  write(text) { log(text); },
};

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// Start the board on what was written, as esptool.py's hard reset does: IO0 let go (the program, not the loader),
// EN pulled low a moment by RTS, then let go. (esptool-js 0.7.1's own leaves out pulling EN low, which on this board's
// auto-reset circuit would leave the chip in the flasher: third_party/esptool-js/PINNED.md.)
async function startBoard() {
  await transport.setDTR(false);
  await transport.setRTS(true);
  await sleep(200);
  await transport.setRTS(false);
  await sleep(200);
}

function setStep(name) {
  for (const el of document.querySelectorAll("[data-step]")) el.hidden = el.dataset.step !== name;
}

async function loadManifest() {
  try {
    const r = await fetch("firmware/manifest.json", { cache: "no-store" });
    if (!r.ok) throw new Error("the page has no firmware to install yet (" + r.status + ")");
    manifest = await r.json();
  } catch (error) {
    $("version").textContent = "nothing yet";
    $("size-line").hidden = true;
    say("This page has no firmware to install yet: " + error.message, "bad");
    return false;
  }
  const problems = manifestProblems(manifest);
  if (problems.length) {
    say("The description of the firmware is not whole (" + problems.join("; ") + "): nothing can be installed from it.", "bad");
    return false;
  }
  $("version").textContent = versionText(manifest);
  const total = manifest.parts.reduce((sum, p) => sum + p.size, 0);
  $("size").textContent = sizeText(total);
  if (manifest.card) {
    $("card-link").href = manifest.card.path;
    $("card-size").textContent = "a zip of " + sizeText(manifest.card.size);
  } else {
    $("card-link").replaceWith(document.createTextNode("The card's files are not offered on this page yet: ask Lite's maker for the zip of them."));
    $("card-size").parentElement.remove();
  }
  return true;
}

async function closePort() {
  try {
    if (transport) await transport.disconnect();
  } catch (error) {
    /* already closed, or the board went away */
  }
  transport = null;
  loader = null;
  port = null;
}

async function connect() {
  if (busy) return;
  busy = true;
  $("connect").disabled = true;
  $("install").hidden = true;
  $("found").textContent = "";
  try {
    port = await navigator.serial.requestPort();
  } catch (error) {
    say(errorText(error), "bad");
    $("connect").disabled = false;
    busy = false;
    return;
  }
  say("Connecting to the board…");
  try {
    transport = new Transport(port, false);
    loader = new ESPLoader({ transport, baudrate: BAUD, romBaudrate: ROM_BAUD, terminal, debugLogging: false });
    const description = await loader.main();
    const chipName = loader.chip.CHIP_NAME;
    const revision = loader.chip.getChipRevision ? await loader.chip.getChipRevision(loader) : 0;
    $("found").textContent = "Found: " + description + ".";
    const problem = chipProblem(manifest, chipName, revision);
    if (problem) {
      say(problem, "bad");
      await closePort();
    } else {
      say("Ready. Keep the cable in until it is done (about two minutes).", "good");
      $("install").hidden = false;
    }
  } catch (error) {
    say(errorText(error), "bad");
    await closePort();
  }
  $("connect").disabled = false;
  busy = false;
}

// Each part fetched and checked against the manifest's SHA-256 before anything is sent.
async function fetchParts() {
  const out = [];
  for (const part of manifest.parts) {
    const r = await fetch("firmware/" + part.path, { cache: "no-store" });
    if (!r.ok) throw new Error("could not fetch " + part.path + " (" + r.status + ")");
    const data = new Uint8Array(await r.arrayBuffer());
    const digest = Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", data)),
                              (b) => b.toString(16).padStart(2, "0")).join("");
    if (data.length !== part.size || digest !== part.sha256) throw new Error(part.path + " is not the file the page describes");
    out.push({ data, address: part.offset });
  }
  return out;
}

async function install() {
  if (busy || !loader) return;
  busy = true;
  $("connect").disabled = true;
  $("install").disabled = true;
  const bar = $("progress");
  bar.value = 0;
  bar.hidden = false;
  try {
    say("Fetching Lite…");
    const files = await fetchParts();
    const erase = $("erase").checked;
    say(erase ? "Erasing the board, then writing Lite… (erasing takes up to a minute)" : "Writing Lite…");
    const parts = [...manifest.parts];
    await loader.writeFlash({
      fileArray: files,
      flashMode: "keep",
      flashFreq: "keep",
      flashSize: "keep",
      eraseAll: erase,
      compress: true,
      reportProgress: (index, written, total) => {
        bar.value = progress(parts, index, written, total);
        say("Writing Lite… " + Math.round(bar.value * 100) + "%");
      },
      calculateMD5Hash: (image) => md5(image),
    });
    bar.value = 1;
    say("Written and checked. Starting the board…", "good");
    await startBoard();
    await closePort();
    say("");
    setStep("done");
  } catch (error) {
    say(errorText(error), "bad");
    await closePort();
    $("install").hidden = true;
  }
  $("connect").disabled = false;
  $("install").disabled = false;
  busy = false;
}

async function start() {
  const ready = await loadManifest();
  if (!("serial" in navigator)) {
    setStep("unsupported");   // (the card can still be made ready on this computer)
    return;
  }
  setStep("flash");
  if (!ready) {
    $("connect").disabled = true;
    return;
  }
  $("connect").addEventListener("click", connect);
  $("install").addEventListener("click", install);
  $("again").addEventListener("click", () => { setStep("flash"); say(""); $("progress").hidden = true; $("found").textContent = ""; });
  navigator.serial.addEventListener("disconnect", (event) => {
    if (port && event.target === port && !busy) {
      closePort();
      $("install").hidden = true;
      say("The board was unplugged.", "bad");
    }
  });
}

start();
