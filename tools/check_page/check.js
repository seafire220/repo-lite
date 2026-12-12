// The settings page in a browser, step by step as an owner uses it: set a password, add a character, write its
// persona with the guided form, choose a background and add a picture of their own, choose and test the AI services,
// talk, look at the memory, set up the day (the weather with its key and town, a wake-up, an alarm tried and
// stopped, good morning, the clock, the photo frame), change the device's settings (speaking first, captions, the
// screen at night among them), download a backup and restore it, change the password, log out and in, and fit a
// phone's screen. Against lite-host serve --stand-in (docs/07, "Trying the settings page on a computer"); CI runs it
// (.github/workflows/page.yml).
//
//   node tools/check_page/check.js http://127.0.0.1:8085 fixtures/characters/good.char OUT_DIR [NAME] [SCALE]
//
// OUT_DIR gets a picture of each step. NAME is the character's name in its file ("Test Character" by default).
const { chromium } = require("playwright");
const base = process.argv[2], charFile = process.argv[3], shots = process.argv[4], who = process.argv[5] || "Test Character", scale = Number(process.argv[6] || 1);
(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 900, height: 1000 }, deviceScaleFactor: scale });
  const problems = [];
  // The browser notes each answer 401 as an error: two are meant (a wrong password, twice), so those are left out.
  page.on("console", (m) => { if (m.type() === "error" && !m.text().includes("status of 401")) problems.push("console: " + m.text()); });
  page.on("pageerror", (e) => problems.push("page error: " + e.message));
  const step = (name) => console.log("step: " + name);
  // On a failure: what the page's messages said.
  globalThis.dump = async () => {
    for (const id of ["device-msg", "mic-status", "mic-msg", "pw-msg", "login-error", "test-llm", "test-tts", "test-stt", "edit-msg", "mem-add-msg",
                      "day-msg", "day-weather-msg", "day-place", "day-next", "day-try-msg", "tz-device"])
      console.log("  #" + id + ": " + (await page.textContent("#" + id).catch(() => "?")));
    console.log(problems.join("\n"));
  };
  const expectText = async (selector, want, timeout = 15000) => {
    await page.waitForFunction(([s, w]) => { const el = document.querySelector(s); return el && el.textContent.includes(w); },
                               [selector, want], { timeout });
  };
  await page.goto(base);
  step("set a password");
  await expectText("#login-title", "Set a password");
  await page.fill("#login-password", "a long password");
  await page.click("#login-form button");
  await page.waitForSelector("#tabs:not([hidden])");
  await expectText("#start-steps", "Choose a language model");
  await page.screenshot({ path: shots + "/1-home-new.png", fullPage: true });

  step("add a character");
  await page.click('#tabs button[data-tab="characters"]');
  await page.setInputFiles("#char-file", charFile);
  await expectText("#char-list", who);
  await expectText("#home-name", who);

  step("the persona form");
  await page.click("#char-list li button:has-text('Edit')");
  await page.waitForSelector("#char-edit:not([hidden])");
  await page.fill("#pf-likes", "tea and stars");
  await page.fill("#pf-greeting", "Oh, hello!");
  await page.click("#btn-write-persona");
  await expectText("#edit-msg", "Written and saved");
  const persona = await page.inputValue("#edit-persona");
  if (!persona.includes("You like: tea and stars") || !persona.includes("## Greeting\n\nOh, hello!")) problems.push("persona not written: " + persona);

  step("backgrounds and the photo frame");
  await page.waitForSelector('#bg-grid button[data-picture="night"]');
  await page.click('#bg-grid button[data-picture="night"]');
  await page.waitForSelector('#bg-grid .bg-item.on button[data-picture="night"]');
  // A picture of the owner's: one of the built-in ones, 1080 by 1920, turned into the device's JPEG in the browser.
  const own = require("path").join(require("path").dirname(charFile), "..", "..", "card", "backgrounds", "sunset.jpg");
  await page.setInputFiles("#bg-file", own);
  await page.waitForSelector('#bg-grid .bg-item.on button[data-picture^="my_sunset_"]', { timeout: 20000 });
  const thumbOk = await page.evaluate(async () => {
    const id = document.querySelector('#bg-grid .bg-item.on button').dataset.picture;
    const r = await fetch("/api/backgrounds/" + id + "/thumb", { headers: { "X-Companion": "1" } });
    return r.ok && r.headers.get("Content-Type") === "image/jpeg";
  });
  if (!thumbOk) problems.push("the owner's picture is not kept as a JPEG");
  await page.selectOption("#char-bg", "room");
  await page.waitForTimeout(300);
  if (await page.textContent("#char-bg-msg")) problems.push("the character's background: " + await page.textContent("#char-bg-msg"));
  await page.screenshot({ path: shots + "/2-characters.png", fullPage: true });

  step("the AI services");
  await page.click('#tabs button[data-tab="services"]');
  await page.selectOption("#llm-provider", "openai");
  await page.fill('fieldset[data-group="llm"] .key-input', "sk-stand-in-not-real-123456");
  await page.click('fieldset[data-group="llm"] .keybox button');
  await expectText('fieldset[data-group="llm"] .keybox', "Key saved");
  await page.click("#btn-models");
  await expectText("#test-llm", "2 models found");
  await page.fill("#llm-model", "stand-in-model");
  await page.click('button[data-test="llm"]');
  await expectText("#test-llm", "Working: replied:");
  await page.selectOption("#tts-provider", "openai");
  await page.fill("#tts-voice", "alloy");
  await page.click('button[data-test="tts"]');
  await expectText("#test-tts", "Working: spoke");
  await page.selectOption("#stt-provider", "openai");
  await page.fill("#stt-model", "stand-in-listening");
  await page.click('button[data-test="stt"]');
  await expectText("#test-stt", "Working: accepted a test recording");
  const shown = await page.content();
  if (shown.includes("sk-stand-in-not-real")) problems.push("the key is shown on the page");
  await page.screenshot({ path: shots + "/3-services.png", fullPage: true });

  step("talk on the home page");
  await page.click('#tabs button[data-tab="home"]');
  await page.waitForFunction(() => document.querySelector("#start").hidden);
  await page.fill("#say-text", "Hello there, how are you?");
  await page.click("#say-form button");
  await expectText("#log", "You said: Hello there, how are you?", 20000);
  await page.screenshot({ path: shots + "/4-home-talking.png", fullPage: true });

  step("memory");
  await page.click('#tabs button[data-tab="memory"]');
  await expectText("#mem-now", "A conversation is going on (1 turns");
  await page.fill("#mem-notes", "Call me Sam.");
  await page.click("#btn-save-notes");
  await page.fill("#mem-add-text", "Their sister Kim lives in Perth");
  await page.click("#btn-add-memory");
  await expectText("#mem-items", "Their sister Kim lives in Perth");
  await page.click("#btn-new-conversation");
  await expectText("#mem-sessions", "A chat with the stand-in", 20000);
  await page.screenshot({ path: shots + "/5-memory.png", fullPage: true });

  step("your day");
  await page.click('#tabs button[data-tab="day"]');
  await page.waitForSelector("#day-wakeups li");
  await page.fill("#day-name", "Sam");
  await page.selectOption("#day-bmonth", "03");
  await page.fill("#day-bday", "14");
  await page.selectOption("#day-wx-provider", "openweather");
  await page.fill("#day-wx-key-input", "ow-stand-in-not-real-1234");
  await page.click("#btn-day-wx-key");
  await expectText("#day-wx-key", "Key saved");
  await page.click("#btn-day-place");
  await page.fill("#day-place-q", "perth");
  await page.waitForSelector("#day-place-list li button");
  await page.click("#day-place-list li button >> nth=0");
  await expectText("#day-place", "Perth, Western Australia, Australia");
  await page.click("#btn-day-add-wake");
  if (!(await page.isChecked("#day-morning"))) problems.push("good morning is not on as it comes");
  await page.uncheck("#day-morning");
  await page.selectOption("#day-clock", "idle");
  await page.selectOption("#day-hours", "24");
  await page.selectOption("#day-every", "5");
  await page.click("#btn-day-weather-check");
  await expectText("#day-weather-msg", "The character would say: The weather in Perth", 20000);
  await expectText("#day-next", "Next wake-up:");
  if ((await page.content()).includes("ow-stand-in-not-real")) problems.push("the weather key is shown on the page");
  await page.click("#btn-day-try-wake");
  await page.waitForSelector("#day-ringing:not([hidden])", { timeout: 15000 });
  await page.screenshot({ path: shots + "/6-day.png", fullPage: true });
  await page.click("#btn-day-stop");
  await page.waitForSelector("#day-ringing", { state: "hidden", timeout: 15000 });
  await expectText("#log", "Wake-up:");

  step("the device");
  await page.click('#tabs button[data-tab="device"]');
  const settingsNow = () => page.evaluate(async () => (await fetch("/api/settings", { headers: { "X-Companion": "1" } })).json());
  if ((await settingsNow()).speak_first.morning !== false) problems.push("good morning, turned off on Your day, was not kept");
  const dayKept = await settingsNow(), clock = dayKept.clock;
  if (clock.show !== "idle" || clock.hours !== "24" || clock.weather !== true) problems.push("the clock was not kept: " + JSON.stringify(clock));
  if (dayKept.background.every !== 5 || !dayKept.background.choice.startsWith("my_sunset_"))
    problems.push("the photo frame was not kept: " + JSON.stringify(dayKept.background));
  await page.check("#dev-speak-first");
  await page.selectOption("#dev-speak-after", "8");
  await page.fill("#dev-quiet-from", "23");
  await page.check("#dev-wake");
  await page.fill("#dev-wake-phrase", "hey  tomato face");
  await page.selectOption("#dev-wake-sens", "high");
  await page.check("#dev-captions");
  await page.check("#dev-captions-heard");
  await page.check("#dev-sleep");
  await page.selectOption("#dev-sleep-how", "dim");
  if (!(await page.isHidden("#dev-brightness-row"))) problems.push("a brightness to set, on a computer with no backlight");
  await page.click("#btn-save-device");
  await expectText("#device-msg", "Saved.");
  const kept = await settingsNow(), first = kept.speak_first;
  if (!first.on || first.after_hours !== 8 || first.quiet_from !== 23 || first.quiet_to !== 8 || first.morning !== false)
    problems.push("speaking first was not kept as chosen: " + JSON.stringify(first));
  if (!kept.captions.on || !kept.captions.heard || !kept.screen.sleep || kept.screen.how !== "dim")
    problems.push("captions or the screen at night were not kept: " + JSON.stringify([kept.captions, kept.screen]));
  const wake = kept.wake_word;
  if (!wake.on || wake.phrase !== "hey  tomato face" || wake.sensitivity !== "high")
    problems.push("the wake word was not kept as chosen: " + JSON.stringify(wake));
  // The computer has no speech model loaded here: the page says why it cannot listen, as Standard's does.
  await expectText("#dev-wake-status", "The wake word cannot listen: the wake-word model is not on this device");
  await page.check("#dev-family");
  await page.click("#btn-save-device");
  await expectText("#device-msg", "Saved.");
  await page.uncheck("#dev-family");
  await page.waitForSelector("#dev-family-pw-row:not([hidden])");
  await page.fill("#dev-family-pw", "wrong password");
  await page.click("#btn-save-device");
  await expectText("#device-msg", "the password is wrong");
  await page.fill("#dev-family-pw", "a long password");
  await page.click("#btn-save-device");
  await expectText("#device-msg", "Saved.");
  await page.click("#btn-mic");
  await expectText("#mic-status", "Off.");
  await page.click("#btn-mic");
  await expectText("#mic-status", "On.");
  await page.screenshot({ path: shots + "/7-device.png", fullPage: true });
  await page.uncheck("#dev-wake");
  await page.fill("#dev-wake-phrase", "");
  await page.click("#btn-save-device");
  await expectText("#device-msg", "Saved.");
  if ((await settingsNow()).wake_word.on) problems.push("the wake word did not turn off");

  step("animation: what the character is doing, and the gesture editor");
  await page.click('#tabs button[data-tab="animation"]');
  await expectText("#an-speed", "frames a second");
  if (!(await page.textContent("#an-state")).match(/idle|listening|thinking|speaking/)) problems.push("the live view shows no state");
  await page.waitForSelector("#ed-body:not([hidden])");
  const motionsNow = () => page.evaluate(async () => (await fetch("/api/motions", { headers: { "X-Companion": "1" } })).json());
  // A new gesture, from the one shown: named, given its words and a track of its own, tried, saved.
  page.once("dialog", (d) => d.accept("little_dance"));
  await page.click("#btn-ed-new");
  await page.waitForFunction(() => document.querySelector("#ed-name").value === "little_dance");
  await page.fill("#ed-words", "do a little dance");
  for (const b of await page.$$("#ed-tracks button")) await b.click();
  await page.click("#btn-ed-add");
  await page.selectOption("#ed-tracks tr select", "head_roll");
  await page.fill("#ed-tracks tr input", "0:0, 0.3:0.4, 0.6:-0.4, 0.9:0");
  await page.click("#btn-ed-try");
  await expectText("#ed-msg", "Playing on the device's screen.");
  await page.click("#btn-ed-save");
  await expectText("#ed-msg", "Saved on this device.");
  let lib = await motionsNow();
  const dance = lib.clips.little_dance;
  if (!dance || dance.origin !== "added" || dance.words !== "do a little dance" || !dance.tracks.head_roll)
    problems.push("the new gesture was not kept as made: " + JSON.stringify(dance));
  await expectText("#ed-pick", "little dance (gesture, added)");
  // A built-in one changed, then put back as built.
  await page.selectOption("#ed-pick", "nod");
  await page.fill("#ed-tracks tr input", "0:0, 0.3:-0.9, 0.6:0");
  await page.click("#btn-ed-save");
  await expectText("#ed-msg", "Saved on this device.");
  if ((await motionsNow()).clips.nod.origin !== "changed") problems.push("the changed nod is not shown as changed");
  await page.screenshot({ path: shots + "/7a-animation.png", fullPage: true });
  page.once("dialog", (d) => d.accept());
  await page.click("#btn-ed-reset");
  await expectText("#ed-msg", "Put back as built.");
  if ((await motionsNow()).clips.nod.origin !== "built in") problems.push("the nod was not put back as built");
  // The added one deleted.
  await page.selectOption("#ed-pick", "little_dance");
  page.once("dialog", (d) => d.accept());
  await page.click("#btn-ed-reset");
  await expectText("#ed-msg", "Deleted.");
  if ((await motionsNow()).clips.little_dance) problems.push("the deleted gesture is still there");

  step("a backup, downloaded and restored");
  await page.click('#tabs button[data-tab="device"]');
  const fs = require("fs");
  const downloading = page.waitForEvent("download");
  await page.click("#btn-backup");
  const download = await downloading;
  if (!/^companion-backup-\d{8}\.zip$/.test(download.suggestedFilename())) problems.push("the backup's name: " + download.suggestedFilename());
  const backup = shots + "/backup.zip";
  await download.saveAs(backup);
  const bytes = fs.readFileSync(backup);
  if (bytes.subarray(0, 4).toString("latin1") !== "PK\x03\x04") problems.push("the backup is not a zip");
  for (const secret of ["sk-stand-in-not-real", "ow-stand-in-not-real", "a long password"])
    if (bytes.includes(secret)) problems.push("the backup holds a key or the password: " + secret);
  page.once("dialog", (d) => d.accept());   // "Restore this backup? ..."
  await page.setInputFiles("#restore-file", backup);
  await expectText("#backup-msg", "Restored: test-character. Put your keys in again under AI services.");
  await expectText("#home-name", who);   // and the character is back, still the one in use

  step("password, log out, log in");
  await page.fill("#pw-old", "a long password");
  await page.fill("#pw-new", "another long one");
  await page.click("#pw-form button");
  await expectText("#pw-msg", "Changed.");
  await page.click("#btn-logout");
  await expectText("#login-title", "Log in");
  await page.fill("#login-password", "a long password");
  await page.click("#login-form button");
  await expectText("#login-error", "wrong password");
  await page.fill("#login-password", "another long one");
  await page.click("#login-form button");
  await page.waitForSelector("#tabs:not([hidden])");
  await expectText("#home-name", who);

  step("narrow screen (a phone)");
  await page.setViewportSize({ width: 390, height: 844 });
  const wide = await page.evaluate(() => document.documentElement.scrollWidth);
  if (wide > 390) problems.push("the page is wider than a phone: " + wide + "px");
  await page.screenshot({ path: shots + "/8-phone.png" });

  await browser.close();
  if (problems.length) { console.log("PROBLEMS:\n" + problems.join("\n")); process.exit(1); }
  console.log("all steps passed");
})().catch(async (e) => { console.log("FAILED: " + e.message); if (globalThis.dump) await globalThis.dump(); process.exit(1); });
