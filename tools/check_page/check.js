// The settings page in a browser, step by step as an owner uses it: set a password, add a character, write its
// persona with the guided form, choose a background and add a picture of their own, choose and test the AI services,
// talk, look at the memory, set up the day (the weather with its key and town, a wake-up, an alarm tried and
// stopped, good morning, the clock, the photo frame), change the device's settings (speaking first, captions, the
// screen at night among them), watch the Animation tab and change a gesture, record one with a phone (Standard's
// recorder page on an emulated phone, sent a recording of what MediaPipe reads; record_check.js reads a real video
// with MediaPipe itself), let the character copy a face-tracking app (a stand-in phone speaking VTube Studio's
// protocol) and record a gesture from it, download a backup and restore it, change the password, log out and in, and fit a phone's
// screen. Against lite-host serve --stand-in (docs/07, "Trying the settings page on a computer"); CI runs it
// (.github/workflows/page.yml).
//
//   node tools/check_page/check.js http://127.0.0.1:8085 fixtures/characters/good.char OUT_DIR [NAME] [SCALE]
//
// OUT_DIR gets a picture of each step. NAME is the character's name in its file ("Test Character" by default).
const { chromium, devices } = require("playwright");
const fs0 = require("fs");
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
                      "day-msg", "day-weather-msg", "day-place", "day-next", "day-try-msg", "tz-device", "temper-msg", "move-msg"])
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

  step("temperament, and the gestures it makes by itself");
  await page.fill("#tp-liveliness", "0.8");
  await page.click("#btn-save-temper");
  await expectText("#temper-msg", "Saved. It moves this way from now on.");
  // The character is on lite-host's screen, so what it can do is listed (once the stage has said).
  for (let i = 0; ; i++) {
    const ready = await page.evaluate(async () => {
      const r = await fetch("/api/characters/test-character/movement", { headers: { "X-Companion": "1" } });
      return r.ok && (await r.json()).ready;
    });
    if (ready) break;
    if (i === 75) { problems.push("the screen never said what the character can do"); break; }
    await page.waitForTimeout(200);
  }
  await page.click("#char-list li button:has-text('Edit')");
  await page.waitForFunction(() => document.getElementById("tp-liveliness").value === "0.8");
  await page.waitForSelector("#move-body:not([hidden])");
  await page.click("#move-switches summary");
  const boxes = await page.$$("#switch-list input");
  if (!boxes.length) problems.push("no gestures to switch off");
  else {
    await boxes[0].uncheck();
    await page.click("#btn-save-switches");
    await expectText("#switch-msg", "Saved: it never makes these by itself.");
  }

  step("movement settings, tried on the screen");
  const mainRows = (await page.$$("#move-list .move")).length, moreRows = (await page.$$("#move-more .move")).length;
  if (mainRows !== 14 || moreRows !== 17) problems.push("the movements listed: " + mainRows + " and " + moreRows + " more");
  const arm = '#move-list .move[data-control="arm_left"]';
  const choices = await page.$$eval(arm + " select option", (o) => o.map((x) => x.value).filter((v) => v && v !== "-"));
  if (!choices.length) problems.push("no settings of the character's to choose from");
  else {
    const chosen = choices[choices.length - 1];
    await page.selectOption(arm + " select", chosen);
    await page.check(arm + " input[type=checkbox]");
    const tried = page.waitForRequest((r) => r.url().endsWith("/api/stage/preview") && r.postData().includes(chosen));
    await page.click(arm + " button");
    await tried;
    await page.click("#btn-save-move");
    await expectText("#move-msg", "Saved. The character restarts on the screen with it.");
    // Read again after the screen has shown the character with it: kept, reversed.
    await page.waitForFunction(([a, c]) => { const row = document.querySelector(a);
      return row && row.querySelector("select").value === c && row.querySelector("input").checked; }, [arm, chosen], { timeout: 15000 });
    await page.screenshot({ path: shots + "/2-movement.png", fullPage: true });
    page.once("dialog", (d) => d.accept());   // "Let the device choose this character's movement settings again?"
    await page.click("#btn-reset-move");
    await expectText("#move-msg", "Back to automatic.");
    await page.waitForFunction((a) => document.querySelector(a + " select").value === "", arm, { timeout: 15000 });
  }
  const gesture = await page.$("#move-gestures button");
  if (!gesture) problems.push("no gestures to try");
  else {
    const played = page.waitForResponse((r) => r.url().endsWith("/api/stage/preview") && r.ok());
    await gesture.click();
    await played;
  }

  step("how much of the character shows");
  const shotSaved = page.waitForResponse((r) => r.url().endsWith("/api/characters/test-character/shot") && r.ok());
  await page.selectOption("#char-shot", "bust");
  await shotSaved;
  await page.click("#char-list li button:has-text('Edit')");
  await page.waitForFunction(() => document.getElementById("char-shot").value === "bust");
  if (await page.textContent("#char-shot-msg")) problems.push("the shot: " + await page.textContent("#char-shot-msg"));

  step("a voice cloned from a recording");
  // ElevenLabs' key, kept as the AI services tab keeps it; the stand-in answers its cloning as ElevenLabs does.
  await page.evaluate(() => fetch("/api/keys/elevenlabs", { method: "PUT", headers: { "X-Companion": "1", "Content-Type": "application/json" },
                                                           body: JSON.stringify({ value: "sk-stand-in-not-real-0123" }) }));
  await page.selectOption("#clone-provider", "elevenlabs");
  const wavBytes = Buffer.alloc(44 + 4800);
  wavBytes.write("RIFF", 0); wavBytes.writeUInt32LE(36 + 4800, 4); wavBytes.write("WAVEfmt ", 8);
  wavBytes.writeUInt32LE(16, 16); wavBytes.writeUInt16LE(1, 20); wavBytes.writeUInt16LE(1, 22); wavBytes.writeUInt32LE(24000, 24);
  wavBytes.writeUInt32LE(48000, 28); wavBytes.writeUInt16LE(2, 32); wavBytes.writeUInt16LE(16, 34); wavBytes.write("data", 36);
  wavBytes.writeUInt32LE(4800, 40);
  await page.setInputFiles("#voice-file", { name: "my-voice.wav", mimeType: "audio/wav", buffer: wavBytes });
  await page.click("#btn-clone");
  await expectText("#clone-msg", "Done: this character now speaks with the cloned ElevenLabs voice.");
  if ((await page.inputValue("#edit-voice")) !== "stand-in-cloned-voice" || (await page.inputValue("#edit-voice-provider")) !== "elevenlabs")
    problems.push("the cloned voice is not shown as the character's");
  // Back to the voice of the AI services (the stand-in speaks only as OpenAI does), for the steps after.
  await page.selectOption("#edit-voice-provider", "");
  await page.fill("#edit-voice", "");
  await page.click("#btn-save-persona");
  await expectText("#edit-msg", "Saved.");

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
  // The voice starts as the device's own, as Standard's does: no key, no voice to name, said on the device itself.
  if (await page.inputValue("#tts-provider") !== "local") problems.push("the voice is not the device's own to start with");
  if (!await page.isVisible('fieldset[data-group="tts"] .for-local')) problems.push("the device voice's note is not shown");
  if (await page.isVisible("#tts-voice")) problems.push("a voice to name is asked for with the device's own");
  await page.click('button[data-test="tts"]');
  await expectText("#test-tts", "Working: spoke");
  await page.locator('fieldset[data-group="tts"]').screenshot({ path: shots + "/3-voice-on-the-device.png" });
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
  // Wi-Fi: a computer has none of its own to manage, as Standard's page says on one.
  await expectText("#wifi-status", "Wi-Fi is managed outside this page on this machine.");
  if (await page.isVisible("#wifi-form")) problems.push("the Wi-Fi form shows on a computer");
  // Software updates: a computer has no firmware slots to install into, and the page says so (Standard's section).
  await expectText("#upd-status", "This copy of the software cannot be updated from here");
  if (await page.isVisible("#btn-upd-check")) problems.push("Check for updates shows on a computer");
  if (await page.isVisible("#btn-upd-install")) problems.push("Install the update shows with nothing to install");
  if (!(await page.isChecked("#upd-check")) || !(await page.isChecked("#upd-auto"))) problems.push("the update settings are not on by default");
  await page.uncheck("#upd-auto");
  await page.waitForFunction(async () => {
    const u = await (await fetch("/api/update", { headers: { "X-Companion": "1" } })).json();
    return u.settings.auto_install === false && u.settings.check === true;
  }, null, { timeout: 10000 });
  await page.check("#upd-auto");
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

  step("animation: a gesture recorded with a phone");
  await page.click("#btn-rec-start");
  await page.waitForSelector("#rec-box:not([hidden])");
  await expectText("#rec-status", "Waiting for your phone to open the link");
  const link = await page.getAttribute("#rec-link", "href"), code = await page.textContent("#rec-code");
  if (!/^[A-Z2-9]{6}$/.test(code) || !link.endsWith("/r/" + code)) problems.push("the link or its code is not right: " + link + " " + code);
  if (!(await page.textContent("#rec-short")).endsWith("/r")) problems.push("the short address is not shown");
  await page.waitForFunction(() => document.querySelector("#rec-qr").complete && document.querySelector("#rec-qr").naturalWidth > 0);
  await page.screenshot({ path: shots + "/7b-phone-link.png", fullPage: true });
  // Standard's recorder page, opened on a phone (the link on this computer: the address the page itself used).
  const phoneContext = await browser.newContext({ ...devices["Pixel 7"] });
  const phonePage = await phoneContext.newPage();
  phonePage.on("pageerror", (e) => problems.push("recorder page error: " + e.message));
  phonePage.on("console", (m) => { if (m.type() === "error") problems.push("recorder console: " + m.text()); });
  phonePage.on("response", (r) => { if (r.status() >= 400) problems.push("recorder asked for " + r.url() + ": " + r.status()); });
  await phonePage.goto(base + "/r/" + code);
  await phonePage.waitForFunction((w) => document.querySelector("#for").textContent === "for " + w, who);
  // (Filming with the camera app over the home network; with the live camera where the browser allows it, as on
  // this computer's own address.)
  await phonePage.waitForSelector("#film:not([hidden]), #live:not([hidden])");
  await expectText("#rec-status", "Your phone has the recorder open.");
  // What MediaPipe reads in the phone's browser, sent as the recorder sends it (Standard's recording of a turned
  // head): the owner's page follows, and the gesture plays on the device's screen.
  const recording = JSON.parse(fs0.readFileSync(require("path").join(__dirname, "..", "..", "fixtures", "mocap.json"), "utf8"));
  const sent = recording.clips.find((c) => c.name === "face_only");
  const phoneCall = (path, body) => phonePage.evaluate(async ([p, b]) => {
    const r = await fetch(p, { method: "POST", headers: { "X-Companion": "1", "Content-Type": "application/json" }, body: JSON.stringify(b) });
    return { status: r.status, body: await r.json().catch(() => null) };
  }, [path, body]);
  let answer = await phoneCall("/r/" + code + "/motion", sent.payload);
  if (answer.status !== 200 || JSON.stringify(answer.body.moves) !== JSON.stringify(sent.moves) || !answer.body.played)
    problems.push("the phone's gesture was not made and played: " + JSON.stringify(answer));
  await expectText("#rec-status", "A gesture came from your phone and is playing on the screen: it turns its head, opens its mouth.");
  answer = await phoneCall("/r/" + code + "/save", { name: "Head turn", words: "turn your head" });
  if (answer.status !== 200 || answer.body.name !== "head_turn") problems.push("the phone's gesture was not kept: " + JSON.stringify(answer));
  await expectText("#rec-status", "Kept: head turn. Record another on your phone, or stop.");
  await expectText("#ed-pick", "head turn (gesture, added)");
  const fromPhone = (await motionsNow()).clips.head_turn;
  if (!fromPhone || fromPhone.origin !== "added" || fromPhone.words !== "turn your head")
    problems.push("the phone's gesture is not in the editor: " + JSON.stringify(fromPhone));
  await page.screenshot({ path: shots + "/7c-phone-kept.png", fullPage: true });
  await phonePage.screenshot({ path: shots + "/7d-recorder.png" });
  // Stopped: the box goes, and the phone's link with it.
  await page.click("#btn-rec-end");
  await page.waitForSelector("#rec-box", { state: "hidden" });
  if ((await phoneContext.request.get(base + "/r/" + code + "/info")).status() !== 404) problems.push("the phone's link still works after Stop");
  await phoneContext.close();
  page.once("dialog", (d) => d.accept());
  await page.selectOption("#ed-pick", "head_turn");
  await page.click("#btn-ed-reset");
  await expectText("#ed-msg", "Deleted.");

  step("animation: Copy me, from a face-tracking app on a phone");
  // A stand-in for VTube Studio on a phone (its protocol: asked on port 21412, it sends its face to the port given).
  const dgram = require("dgram");
  const vts = dgram.createSocket("udp4");
  let sendTo = 0, yaw = 0;
  vts.on("message", (m) => { try { const r = JSON.parse(m); if (r.messageType === "iOSTrackingDataRequest") sendTo = r.ports[0]; } catch (e) {} });
  await new Promise((done) => vts.bind(21412, "127.0.0.1", done));
  const sending = setInterval(() => {
    if (!sendTo) return;
    yaw += 0.05;
    vts.send(JSON.stringify({ FaceFound: true, Rotation: { x: 2, y: 20 * Math.sin(yaw), z: 1 },
                              BlendShapes: [{ k: "JawOpen", v: 0.3 }, { k: "MouthSmileLeft", v: 0.5 }] }), sendTo, "127.0.0.1");
  }, 16);
  await page.fill("#app-address", "127.0.0.1");
  await page.click("#btn-app-connect");
  await expectText("#live-status", "The character is copying you, from VTube Studio or MeowFace (");
  await page.waitForSelector("#live-tools:not([hidden])");
  await page.click("#btn-live-record");
  await expectText("#btn-live-record", "Stop recording (");
  await page.waitForTimeout(2500);
  await page.click("#btn-live-record");
  await expectText("#live-record-msg", "It is in the editor below: give it a name and what it means, then Save.");
  if ((await page.inputValue("#ed-name")) !== "my_gesture") problems.push("the live recording is not in the editor");
  await page.screenshot({ path: shots + "/7e-copy-me.png", fullPage: true });
  await page.click("#btn-app-stop");
  await page.waitForSelector("#live-tools", { state: "hidden" });
  clearInterval(sending);
  vts.close();

  step("animation: the live camera's HTTPS");
  // On: this computer makes its certificate (OpenSSL), and the recorder's link starts with https.
  await page.click("#live-camera-box > summary");
  await page.check("#live-camera");
  await expectText("#live-camera-msg", "On: the recorder's link now starts with https.", 30000);
  await expectText("#live-fingerprint", "its certificate's SHA-256 fingerprint begins ");
  await page.click("#btn-rec-start");
  await page.waitForSelector("#rec-box:not([hidden])");
  const secureLink = await page.getAttribute("#rec-link", "href");
  if (!/^https:\/\/127\.0\.0\.1:8443\/r\/[A-Z2-9]{6}$/.test(secureLink)) problems.push("the link is not over https: " + secureLink);
  // The phone opens it (past the warning a self-signed certificate brings): the recorder, with the live camera.
  const securePhone = await browser.newContext({ ...devices["Pixel 7"], ignoreHTTPSErrors: true });
  const sp = await securePhone.newPage();
  sp.on("pageerror", (e) => problems.push("recorder page error over https: " + e.message));
  await sp.goto(secureLink);
  await sp.waitForFunction((w) => document.querySelector("#for").textContent === "for " + w, who);
  await sp.waitForSelector("#live:not([hidden])");
  await sp.screenshot({ path: shots + "/7f-recorder-https.png" });
  // Over it, the phone's pages alone: not the settings page, not its API.
  for (const path of ["/", "/api/status", "/api/live"])
    if ((await securePhone.request.get("https://127.0.0.1:8443" + path)).status() !== 404) problems.push(path + " answers over the live camera's HTTPS");
  await securePhone.close();
  // Off again: the links are plain.
  await page.uncheck("#live-camera");
  await page.waitForFunction(() => document.querySelector("#live-camera-msg").textContent === "");
  await page.click("#btn-rec-new");
  await page.waitForFunction(() => document.querySelector("#rec-link").href.startsWith("http://"));
  await page.click("#btn-rec-end");
  await page.waitForSelector("#rec-box", { state: "hidden" });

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
