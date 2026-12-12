// A gesture recorded with a phone, end to end, as an owner does it: the settings page's Animation tab shows a link,
// Standard's recorder page opens on an emulated phone (Chromium as a Pixel 7, software graphics), loads MediaPipe from
// the device's card (its 14 MB WebAssembly among it, under the recorder's own policy), reads the movement in a video
// in the phone's browser, sends it, and keeps the gesture; the settings page follows each step. The page check
// (check.js) does the same without MediaPipe, sending a recording of what it reads instead; this one needs the card's
// mocap folder (tools/fetch_mocap_assets.py) and a video of a person moving (WebM: Playwright's Chromium has no H.264).
// With --camera FILE.y4m, the same video is the phone's camera too, for Copy me with the live camera: the recorder
// page's live mode reads it with MediaPipe and sends the movement over its WebSocket, and the character copies it
// (the camera's page needs a secure context: this computer's own address is one).
// Against lite-host serve --stand-in, on a computer only (not in CI: 25 MB of MediaPipe and a video).
//
// With --https, the live camera's HTTPS is turned on first, so the phone opens the recorder over the device's own
// certificate (past its warning) and the movement goes over a secure WebSocket, as on a real phone.
//
//   node tools/check_page/record_check.js http://127.0.0.1:8087 fixtures/characters/good.char VIDEO OUT_DIR [NAME] [--camera FILE.y4m] [--https]
const { chromium, devices } = require("playwright");
const args = process.argv.slice(2);
const cameraAt = args.indexOf("--camera"), camera = cameraAt >= 0 ? args.splice(cameraAt, 2)[1] : null;
const httpsAt = args.indexOf("--https"), secure = httpsAt >= 0 && args.splice(httpsAt, 1).length > 0;
const [base, charFile, video, shots] = args;
const who = args[4] || "Test Character";
(async () => {
  const browser = await chromium.launch(camera ? { args: ["--use-fake-ui-for-media-stream", "--use-fake-device-for-media-stream",
                                                          "--use-file-for-fake-video-capture=" + camera] } : {});
  const problems = [];
  const page = await browser.newPage({ viewport: { width: 900, height: 1000 } });
  page.on("pageerror", (e) => problems.push("settings page error: " + e.message));
  const expectText = (p, selector, want, timeout = 30000) =>
    p.waitForFunction(([s, w]) => { const el = document.querySelector(s); return el && el.textContent.includes(w); }, [selector, want], { timeout });
  try {
    await page.goto(base);
    await page.fill("#login-password", "a long password");
    await page.click("#login-form button");
    await page.waitForSelector("#tabs:not([hidden])");
    await page.click('#tabs button[data-tab="characters"]');
    await page.setInputFiles("#char-file", charFile);
    await expectText(page, "#char-list", who);
    await page.click('#tabs button[data-tab="animation"]');
    if (secure) {
      await page.click("#live-camera-box > summary");
      await page.check("#live-camera");
      await expectText(page, "#live-camera-msg", "On: the recorder's link now starts with https.");
    }
    await page.click("#btn-rec-start");
    await page.waitForSelector("#rec-box:not([hidden])");
    const link = await page.getAttribute("#rec-link", "href");
    console.log("step: the link " + link);

    const phone = await browser.newContext({ ...devices["Pixel 7"], ignoreHTTPSErrors: secure });
    const p = await phone.newPage();
    p.on("pageerror", (e) => problems.push("recorder page error: " + e.message));
    // (MediaPipe logs its own news as errors: "INFO: Created TensorFlow Lite XNNPACK delegate for CPU.")
  p.on("console", (m) => { if (m.type() === "error" && !m.text().startsWith("INFO:")) problems.push("recorder console: " + m.text()); });
    const sizes = {};
    p.on("response", async (r) => {
      if (r.url().includes("/r/assets/")) sizes[r.url().split("/").pop()] = r.status() + " " + (r.headers()["content-type"] || "");
    });
    await p.goto(link);
    await expectText(page, "#rec-status", "Your phone has the recorder open.");
    console.log("step: the recorder opened; MediaPipe loading from the card");
    // MediaPipe made ready in the phone's browser (the GPU first, else the CPU, as on a phone without WebGL 2).
    await p.waitForFunction(() => {
      const ready = document.querySelector("#getting-ready"), problem = document.querySelector("#problem");
      return (ready.hidden && ready.textContent !== "") || !problem.hidden;
    }, null, { timeout: 180000 });
    if (!(await p.isHidden("#problem"))) throw new Error("the recorder said: " + (await p.textContent("#problem")));
    console.log("step: MediaPipe ready: " + JSON.stringify(sizes));
    // Filmed with the camera app: the video chosen, its whole length read.
    if (await p.isVisible("#live")) await p.click("#to-file");
    await p.setInputFiles("#pick", video);
    await p.waitForSelector("#trim:not([hidden])");
    await p.click("#btn-read");
    await p.waitForSelector("#result:not([hidden]), #problem:not([hidden])", { timeout: 300000 });
    if (!(await p.isHidden("#problem"))) throw new Error("the recorder said: " + (await p.textContent("#problem")));
    console.log("step: read on the phone: " + (await p.textContent("#result-text")));
    await expectText(page, "#rec-status", "A gesture came from your phone and is playing on the screen");
    console.log("step: the settings page says: " + (await page.textContent("#rec-status")));
    await p.screenshot({ path: shots + "/phone-result.png" });
    await p.fill("#name", "Phone tilt");
    await p.fill("#words", "tilt your head");
    await p.click("#btn-keep");
    await p.waitForSelector("#kept:not([hidden])", { timeout: 30000 });
    console.log("step: kept: " + (await p.textContent("#kept-text")));
    await expectText(page, "#rec-status", "Kept: phone tilt.");
    await expectText(page, "#ed-pick", "phone tilt (gesture, added)");
    const kept = await page.evaluate(async () => (await (await fetch("/api/motions", { headers: { "X-Companion": "1" } })).json()).clips.phone_tilt);
    console.log("step: in the gesture editor: " + JSON.stringify({ origin: kept.origin, words: kept.words, needs: kept.needs, tracks: Object.keys(kept.tracks) }));
    await page.screenshot({ path: shots + "/settings-kept.png", fullPage: true });
    await phone.close();
    if (camera) {
      // Copy me with the live camera: the recorder page's own camera, read by MediaPipe on the phone, sent live.
      const live = await browser.newContext({ ...devices["Pixel 7"], permissions: ["camera"], ignoreHTTPSErrors: secure });
      const l = await live.newPage();
      l.on("pageerror", (e) => problems.push("live camera page error: " + e.message));
      l.on("console", (m) => { if (m.type() === "error" && !m.text().startsWith("INFO:")) problems.push("live camera console: " + m.text()); });
      await l.goto(link);
      await l.waitForSelector("#live:not([hidden])");
      await l.click("#btn-cam");
      await l.waitForSelector("#cam-tools:not([hidden])", { timeout: 180000 });
      await l.click("#btn-copy");
      await expectText(l, "#btn-copy", "Stop copying me");
      await expectText(l, "#cam-note", "The character is copying you (", 60000);
      console.log("step: the phone says: " + (await l.textContent("#cam-note")));
      await expectText(page, "#live-status", "The character is copying you, from the phone's live camera (", 30000);
      console.log("step: the settings page says: " + (await page.textContent("#live-status")));
      await l.screenshot({ path: shots + "/phone-live.png" });
      await l.click("#btn-copy");
      await expectText(l, "#btn-copy", "Copy me on the screen");
      await page.waitForFunction(() => document.querySelector("#live-tools").hidden, null, { timeout: 30000 });
      console.log("step: stopped copying; the character has its controls back");
      await live.close();
    }
  } catch (err) {
    problems.push("FAILED: " + err.message);
  }
  await browser.close();
  console.log(problems.length ? "PROBLEMS:\n" + problems.join("\n") : "all steps passed");
  process.exit(problems.length ? 1 : 0);
})();
