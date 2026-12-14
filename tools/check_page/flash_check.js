// Lite's flashing page in a browser (docs/09-flashing.md), with a stand-in board (fake_board.js) in place of a real
// one: the page finds the chip and its revision, writes the firmware where the manifest says (erasing first, or not),
// checks what it wrote, and starts the board; refuses a chip the firmware would not run on, writing nothing; and says
// what to do when the browser cannot reach a board, the port is busy, the list of ports is closed, or the board does
// not answer.
//
//   python3 tools/check_page/make_stand_in_build.py BUILD
//   python3 tools/make_flash_site.py --build BUILD --out SITE
//   (cd SITE && python3 -m http.server 8090 &)
//   node tools/check_page/flash_check.js http://127.0.0.1:8090/
const { chromium } = require("playwright");
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");

const base = process.argv[2];
const problems = [];
const step = (s) => console.log("step: " + s);

(async () => {
  const browser = await chromium.launch();
  const fake = fs.readFileSync(path.join(__dirname, "fake_board.js"), "utf8");

  async function open(config, viewport) {
    const context = await browser.newContext(viewport ? { viewport } : {});
    const page = await context.newPage();
    page.on("pageerror", (e) => problems.push("the page failed: " + e.message));
    page.on("console", (m) => { if (m.type() === "error") problems.push("the page said: " + m.text()); });
    await page.exposeFunction("__nodeMd5", (b64) => crypto.createHash("md5").update(Buffer.from(b64, "base64")).digest("hex"));
    await page.addInitScript((c) => { window.__fakeBoardConfig = c; }, config);
    await page.addInitScript(fake);
    await page.goto(base);
    return { context, page };
  }
  async function expectText(page, selector, want, timeout = 30000) {
    try {
      await page.waitForFunction(([s, w]) => { const el = document.querySelector(s); return el && !el.hidden && el.textContent.includes(w); },
                                 [selector, want], { timeout });
    } catch (e) {
      const now = await page.evaluate((s) => { const el = document.querySelector(s); return el ? el.textContent : "(none)"; }, selector);
      problems.push(selector + " did not say \"" + want + "\"; it says: " + now);
    }
  }
  // What is in the stand-in board's flash, against the manifest.
  async function boardState(page) {
    return page.evaluate(async () => {
      const m = await (await fetch("firmware/manifest.json")).json();
      const b = window.__fakeBoard.board;
      const hex = async (bytes) => Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)),
                                              (x) => x.toString(16).padStart(2, "0")).join("");
      const parts = [];
      for (const p of m.parts) parts.push({ path: p.path, same: (await hex(b.flash.slice(p.offset, p.offset + p.size))) === p.sha256 });
      const nvs = b.flash.slice(0x9000, 0xa000);
      return { parts, log: b.log, nvsErased: nvs.every((x) => x === 0xff), nvsKept: nvs.every((x, i) => x === (i & 0xff)),
               open: window.__fakeBoard.port.readable !== null };
    });
  }

  step("a board whose chip can run it: found, erased, written, checked, started");
  {
    const { context, page } = await open({ revision: 301 });
    await expectText(page, "#version", "Lite version 2026.12.14");
    await expectText(page, "#card-step", "not offered on this page yet: ask Lite's maker for the zip of them");
    await page.click("#connect");
    await expectText(page, "#found", "ESP32-P4 (revision v3.1)");
    await page.waitForSelector("#install:not([hidden])", { timeout: 30000 });
    await page.click("#install");
    try {
      await page.waitForSelector('[data-step="done"]:not([hidden])', { timeout: 120000 });
    } catch (e) {
      problems.push("installing did not finish: " + (await page.textContent("#status")));
    }
    const s = await boardState(page);
    for (const p of s.parts) if (!p.same) problems.push(p.path + " is not in the board's flash as the manifest says");
    if (s.log.erased !== 1) problems.push("the board was erased " + s.log.erased + " times, not once");
    if (!s.nvsErased) problems.push("what was in the flash before is still there after erasing");
    if (s.log.stubStarted !== 1) problems.push("the flasher stub was started " + s.log.stubStarted + " times");
    if (!s.log.baud.includes(460800)) problems.push("the baud rate was not raised: " + JSON.stringify(s.log.baud));
    if (s.log.resetsToApp < 1) problems.push("the board was not started again after writing");
    if (s.open) problems.push("the port was left open");
    console.log("  written: " + s.log.regions.map((r) => "0x" + r.offset.toString(16) + " (" + r.size + " bytes)").join(", "));
    await context.close();
  }

  step("again without erasing: the parts written, what lies between them kept");
  {
    const { context, page } = await open({ revision: 301 });
    await page.click("#connect");
    await page.waitForSelector("#install:not([hidden])", { timeout: 30000 });
    await page.uncheck("#erase");
    await page.click("#install");
    try {
      await page.waitForSelector('[data-step="done"]:not([hidden])', { timeout: 120000 });
    } catch (e) {
      problems.push("installing without erasing did not finish: " + (await page.textContent("#status")));
    }
    const s = await boardState(page);
    for (const p of s.parts) if (!p.same) problems.push("(not erased) " + p.path + " is not in the board's flash as the manifest says");
    if (s.log.erased !== 0) problems.push("the board was erased though the owner said not to");
    if (!s.nvsKept) problems.push("the settings in the flash were lost without erasing");
    await context.close();
  }

  step("an earlier chip (revision v1.3): refused, nothing written");
  {
    const { context, page } = await open({ revision: 103 });
    await page.click("#connect");
    await expectText(page, "#status", "revision v1.3, an earlier design");
    await expectText(page, "#status", "Nothing was written");
    if (await page.isVisible("#install")) problems.push("Install shows for a chip the firmware cannot run on");
    const s = await boardState(page);
    if (s.log.regions.length || s.log.erased) problems.push("something was written to a chip the firmware cannot run on");
    if (s.open) problems.push("the port was left open after refusing");
    await context.close();
  }

  step("a browser without Web Serial");
  {
    const { context, page } = await open({ noSerial: true });
    await expectText(page, '[data-step="unsupported"]', "Open this page in Chrome or Edge on a computer");
    if (await page.isVisible('[data-step="flash"]')) problems.push("the install step shows in a browser that cannot do it");
    await expectText(page, "#version", "Lite version 2026.12.14");
    await context.close();
  }

  step("another program has the port");
  {
    const { context, page } = await open({ busy: true });
    await page.click("#connect");
    await expectText(page, "#status", "Another program may be using it");
    await context.close();
  }

  step("the list of ports closed without choosing: nothing said");
  {
    const { context, page } = await open({ cancel: true });
    await page.click("#connect");
    await page.waitForFunction(() => !document.getElementById("connect").disabled);
    if (await page.isVisible("#status")) problems.push("something was said when the owner just closed the list: " + (await page.textContent("#status")));
    await context.close();
  }

  step("a board that does not answer");
  {
    const { context, page } = await open({ silent: true });
    await page.click("#connect");
    await expectText(page, "#status", "The board did not answer. Hold its BOOT button", 90000);
    if (!(await page.isEnabled("#connect"))) problems.push("Connect stays off after a board did not answer");
    await context.close();
  }

  step("narrow screen (a phone)");
  {
    const { context, page } = await open({ noSerial: true }, { width: 390, height: 800 });
    const wide = await page.evaluate(() => document.documentElement.scrollWidth);
    if (wide > 390) problems.push("the page is wider than a phone's screen (" + wide + " px)");
    await context.close();
  }

  await browser.close();
  if (problems.length) {
    console.log("PROBLEMS:\n  " + problems.join("\n  "));
    process.exit(1);
  }
  console.log("all steps passed");
})().catch((e) => {
  console.error(e);
  process.exit(1);
});
