// The device's settings page: Standard's (core/companion/console/app.js in the main project), for what Lite has so
// far. Plain JavaScript; talks to /api on this device only. One difference: the page asks for what happened
// (/api/events?since=N) every second instead of keeping a stream open, which suits the board's small web server.
"use strict";

const $ = (id) => document.getElementById(id);
const KEY_NAMES = {
  openai: "OpenAI", anthropic: "Anthropic", groq: "Groq", openrouter: "OpenRouter",
  openai_compatible: "Gemini / other", elevenlabs: "ElevenLabs", cartesia: "Cartesia",
  fishaudio: "Fish Audio", inworld: "Inworld AI", minimax: "MiniMax", deepgram: "Deepgram",
  google_tts: "Google Cloud (voice)",
  search: "Web search", local_llm: "Your own model server",
  openweather: "OpenWeather (weather)", weatherapi: "WeatherAPI.com (weather)",
};
const VOICE_LIST_PROVIDERS = new Set(["elevenlabs", "cartesia", "fishaudio", "inworld", "minimax", "deepgram", "google"]);
// Services where the voice alone says everything (no model to choose).
const NO_MODEL = new Set(["local", "deepgram", "google"]);
let state = { active: "", characters: [], settings: null, editing: "" };
let keyStatus = {};

async function api(method, path, body, raw) {
  const opts = { method, headers: { "X-Companion": "1" }, credentials: "same-origin" };
  if (raw !== undefined) { opts.body = raw; }
  else if (body !== undefined) { opts.headers["Content-Type"] = "application/json"; opts.body = JSON.stringify(body); }
  const r = await fetch(path, opts);
  const type = r.headers.get("Content-Type") || "";
  const data = type.includes("json") ? await r.json() : await r.text();
  // Logged out (the session ended): log in again. A wrong password typed here (to change it, or to turn
  // family-safe mode off) is answered 401 too, but only said, never taken for being logged out.
  if (r.status === 401 && path !== "/api/login" && data === "please log in") { showLogin(false); throw new Error("please log in"); }
  if (!r.ok) throw new Error(typeof data === "string" ? data : JSON.stringify(data));
  return data;
}

function text(el, value) { el.textContent = value == null ? "" : String(value); }

// ----- login
async function start() {
  const hello = await api("GET", "/api/hello");
  if (hello.needs_setup) return showLogin(true);
  if (!hello.logged_in) return showLogin(false);
  enter();
}

function showLogin(setup) {
  stopListening();
  for (const s of document.querySelectorAll(".tab")) s.hidden = true;
  $("tabs").hidden = true;
  $("login").hidden = false;
  text($("login-title"), setup ? "Set a password" : "Log in");
  text($("login-help"), setup ? "Choose a password for this device's settings page (8 or more characters). Anyone on your home network who knows it can change the device." : "");
  $("login-form").dataset.setup = setup ? "1" : "";
  $("login-password").autocomplete = setup ? "new-password" : "current-password";
}

$("login-form").addEventListener("submit", async (e) => {
  e.preventDefault();
  const setup = $("login-form").dataset.setup === "1";
  try {
    await api("POST", setup ? "/api/setup" : "/api/login", { password: $("login-password").value });
    $("login-password").value = "";
    text($("login-error"), "");
    enter();
  } catch (err) { text($("login-error"), err.message); }
});

function enter() {
  $("login").hidden = true;
  $("tabs").hidden = false;
  show("home");
  refreshCharacters();
  loadSettings();
  listen();
}

// ----- tabs
function show(tab) {
  for (const s of document.querySelectorAll(".tab")) s.hidden = s.id !== tab;
  for (const b of document.querySelectorAll("#tabs button")) b.classList.toggle("on", b.dataset.tab === tab);
  if (tab === "memory") loadMemory();
}
for (const b of document.querySelectorAll("#tabs button")) b.addEventListener("click", () => show(b.dataset.tab));

// ----- what happens: asked for every second (every five while the page is hidden)
let since = null, polling = null;
function listen() {
  stopListening();
  const poll = async () => {
    try {
      const r = await api("GET", "/api/events?since=" + (since === null ? 0 : since));
      // The first answer only says where things are: what happened before the page opened is not shown again.
      if (since !== null) for (const e of r.events) onEvent(Object.assign({}, e.data, { kind: e.kind }));
      since = r.next;
    } catch (e) { /* the device may be restarting: ask again */ }
    polling = setTimeout(poll, document.hidden ? 5000 : 1000);
  };
  poll();
  api("GET", "/api/status").then(setStatus).catch(() => {});
}
function stopListening() { if (polling) clearTimeout(polling); polling = null; }

function addLog(who, words, cls) {
  const li = document.createElement("li");
  if (cls) li.className = cls;
  const w = document.createElement("span"); w.className = "who"; text(w, who);
  li.append(w, document.createTextNode(words));
  $("log").prepend(li);
  while ($("log").children.length > 100) $("log").lastChild.remove();
}

function onEvent(e) {
  if (e.kind === "state") text($("home-state"), e.state);
  else if (e.kind === "heard") addLog("You:", e.text);
  else if (e.kind === "replied" && e.text) addLog("Character:", e.text + (e.interrupted ? " (interrupted)" : ""));
  else if (e.kind === "error" || e.kind === "stage_error") addLog("Problem:", e.message, "error");
  else if (e.kind === "searching") addLog("Searching:", e.query);
  else if (e.kind === "character") { refreshCharacters(); api("GET", "/api/status").then(setStatus).catch(() => {}); }
  else if (e.kind === "button") text($("btn-listen"), e.did === "listen on" ? "Stop listening" : "Start listening");
  else if (e.kind === "microphone") showMicrophone(e);
  if (e.kind === "memory" || e.kind === "replied") api("GET", "/api/status").then(setStatus).catch(() => {});
  // The memory tab, open while the memory changes (a conversation summed up, a reply kept): shown as it now is.
  if ((e.kind === "memory" || e.kind === "replied") && !$("memory").hidden) loadMemory().catch(() => {});
}

// The microphone: on, or off from here.
function showMicrophone(s) {
  if (s.muted === undefined) return;
  $("home-muted").hidden = !s.muted;
  text($("mic-status"), s.muted ? "Off." : "On.");
  text($("btn-mic"), s.muted ? "Turn the microphone on" : "Turn the microphone off");
  state.muted = !!s.muted;
}

async function setMicrophone(muted, where) {
  try { showMicrophone(Object.assign(await api("POST", "/api/microphone", { muted }), { muted })); text(where, ""); }
  catch (err) { text(where, err.message); }
}
$("btn-mic").addEventListener("click", () => setMicrophone(!state.muted, $("mic-msg")));
$("btn-unmute").addEventListener("click", () => setMicrophone(false, $("mic-msg")));

function setStatus(s) {
  text($("home-state"), s.state);
  text($("btn-listen"), s.listening ? "Stop listening" : "Start listening");
  showMicrophone(s);
  if (s.version) text($("dev-version"), s.version);
  if (s.providers) showSteps(s);
}

// What a new owner still has to do, with links to where it is done.
function showSteps(s) {
  const keyFor = { openai: "openai", anthropic: "anthropic", groq: "groq", openrouter: "openrouter",
                   gemini: "openai_compatible", custom: "openai_compatible", elevenlabs: "elevenlabs",
                   cartesia: "cartesia", fishaudio: "fishaudio", inworld: "inworld", minimax: "minimax",
                   deepgram: "deepgram", google: "google_tts" };
  const hasKey = (p) => !p || p === "local" || !keyFor[p] || s.keys[keyFor[p]];
  const steps = [
    ["Choose a language model and add its key", s.providers.llm && hasKey(s.providers.llm), "services"],
    ["Choose a voice and add its key", s.providers.tts && hasKey(s.providers.tts), "services"],
    ["Add a character", s.characters > 0, "characters"],
    ["Press the button on the device (or Start listening) and say hello", s.characters > 0 && s.providers.llm && s.providers.tts, "home"],
  ];
  const list = $("start-steps");
  list.replaceChildren();
  for (const [label, done, tab] of steps) {
    const li = document.createElement("li");
    if (done) li.className = "done";
    const a = document.createElement("a"); text(a, label);
    a.addEventListener("click", () => show(tab));
    li.append(a);
    list.append(li);
  }
  $("start").hidden = steps.every(([, done]) => done);
}

$("btn-listen").addEventListener("click", () => api("POST", "/api/button").then(setStatus).catch((e) => addLog("Problem:", e.message, "error")));
$("btn-interrupt").addEventListener("click", () => api("POST", "/api/interrupt").catch(() => {}));
$("say-form").addEventListener("submit", async (e) => {
  e.preventDefault();
  const words = $("say-text").value.trim();
  if (!words) return;
  $("say-text").value = "";
  try { await api("POST", "/api/say", { text: words }); } catch (err) { addLog("Problem:", err.message, "error"); }
});

// ----- characters
async function refreshCharacters() {
  const data = await api("GET", "/api/characters");
  state.active = data.active;
  state.characters = data.characters;
  const list = $("char-list");
  list.replaceChildren();
  for (const c of data.characters) {
    const li = document.createElement("li");
    if (c.id === data.active) li.className = "active";
    if (c.preview) { const img = document.createElement("img"); img.src = "/api/characters/" + c.id + "/preview"; img.alt = ""; li.append(img); }
    const name = document.createElement("div"); text(name, c.name); li.append(name);
    const cannot = Object.entries(c.capabilities || {}).filter(([, v]) => !v).map(([k]) => k.replace("_", " "));
    if (cannot.length) { const n = document.createElement("small"); text(n, "cannot: " + cannot.join(", ")); li.append(n); }
    const actions = [["Use", () => api("POST", "/api/characters/" + c.id + "/activate").then(refreshCharacters)],
                     ["Edit", () => editCharacter(c)],
                     ["Remove", () => confirm("Remove " + c.name + "? Its memories stay until you clear them.") &&
                                       api("DELETE", "/api/characters/" + c.id).then(refreshCharacters)]];
    for (const [label, fn] of actions) {
      const b = document.createElement("button"); text(b, label);
      b.addEventListener("click", () => Promise.resolve(fn()).catch((e) => text($("char-error"), e.message)));
      li.append(b);
    }
    list.append(li);
  }
  const active = data.characters.find((c) => c.id === data.active);
  text($("home-name"), active ? active.name : "No character yet");
  text($("mem-name"), active ? active.name : "");
  $("home-preview").hidden = !(active && active.preview);
  if (active && active.preview) $("home-preview").src = "/api/characters/" + active.id + "/preview?" + Date.now();
}

$("char-file").addEventListener("change", async () => {
  const file = $("char-file").files[0];
  if (!file) return;
  text($("char-error"), "Checking and installing…");
  try {
    const q = $("char-replace").checked ? "?replace=1" : "";
    await api("POST", "/api/characters" + q, undefined, file);
    text($("char-error"), "");
    refreshCharacters();
  } catch (err) { text($("char-error"), err.message); }
  $("char-file").value = "";
});

const PERSONA_QUESTIONS = ["name", "personality", "story", "relationship", "likes", "dislikes", "speaking", "never", "greeting"];

async function editCharacter(c) {
  const data = await api("GET", "/api/characters/" + c.id + "/persona");
  state.editing = c.id;
  text($("edit-name"), c.name);
  $("edit-persona").value = data.persona;
  $("edit-voice").value = (data.device && data.device.voice) || "";
  $("edit-voice-provider").value = (data.device && data.device.voice_provider) || "";
  text($("char-voices-msg"), "");
  text($("edit-msg"), "");
  shapeCharVoice();
  for (const q of PERSONA_QUESTIONS) $("pf-" + q).value = (data.form && data.form[q]) || "";
  if (!$("pf-name").value) $("pf-name").value = c.name;
  $("char-edit").hidden = false;
  $("char-edit").scrollIntoView();
}

$("btn-write-persona").addEventListener("click", async () => {
  const form = {};
  for (const q of PERSONA_QUESTIONS) form[q] = $("pf-" + q).value;
  try {
    const r = await api("PUT", "/api/characters/" + state.editing + "/persona", { form });
    $("edit-persona").value = r.persona;
    text($("edit-msg"), "Written and saved. Check it below; you can still edit it freely.");
  } catch (err) { text($("edit-msg"), err.message); }
});

function shapeCharVoice() {
  const vp = $("edit-voice-provider").value || (state.settings && state.settings.tts && state.settings.tts.provider) || "";
  $("btn-char-voices").hidden = !VOICE_LIST_PROVIDERS.has(vp);
}

$("edit-voice-provider").addEventListener("change", () => {
  shapeCharVoice();
  text($("char-voices-msg"), "");
});

$("btn-char-voices").addEventListener("click", async () => {
  const vp = $("edit-voice-provider").value;
  text($("char-voices-msg"), "Loading…");
  try {
    const r = await api("GET", "/api/voices" + (vp ? "?provider=" + encodeURIComponent(vp) : ""));
    const list = $("edit-voice-list");
    list.replaceChildren();
    for (const v of r.voices) { const o = document.createElement("option"); o.value = v.id; o.label = v.name; list.append(o); }
    text($("char-voices-msg"), r.ok ? r.voices.length + " voices found: click the Voice ID box to choose" : "Could not list voices: " + r.message);
  } catch (err) { text($("char-voices-msg"), err.message); }
});

$("btn-save-persona").addEventListener("click", async () => {
  try {
    await api("PUT", "/api/characters/" + state.editing + "/persona", {
      persona: $("edit-persona").value,
      voice: $("edit-voice").value,
      voice_provider: $("edit-voice-provider").value,
    });
    text($("edit-msg"), "Saved.");
  } catch (err) { text($("edit-msg"), err.message); }
});

// ----- memory
async function loadMemory() {
  if (!state.active) return;
  const m = await api("GET", "/api/memory/" + state.active);
  $("mem-notes").value = m.notes;
  const pick = $("mem-add-category");
  if (!pick.options.length) for (const c of m.categories) { const o = document.createElement("option"); o.value = c; o.textContent = c; pick.append(o); }
  text($("mem-now"), m.open ? "A conversation is going on (" + m.open.turns + " turns, began " + m.open.when + ")." : "");
  showMemories(m);
  showSessions(m);
  showDiary(m);
}

function memPath(kind, id) { return "/api/memory/" + state.active + "/" + kind + (id === undefined ? "" : "/" + id); }

function showMemories(m) {
  const box = $("mem-items");
  box.replaceChildren();
  text($("mem-item-count"), m.memories.length ? m.memories.length + " memories." : "None yet: they come from your conversations.");
  for (const category of m.categories) {
    const items = m.memories.filter((x) => x.category === category);
    if (!items.length) continue;
    const head = document.createElement("h4"); text(head, category.charAt(0).toUpperCase() + category.slice(1));
    const list = document.createElement("ul"); list.className = "log";
    for (const x of items) {
      const li = document.createElement("li");
      const words = document.createElement("span");
      const date = x.follow_up ? "  — to ask about after " + x.when + (x.asked ? " (asked)" : "") : x.when ? " (" + x.when + ")" : "";
      text(words, (x.pinned ? "\u{1F4CC} " : "") + x.text + date + "  " + "★".repeat(x.importance || 3));
      const pin = button(x.pinned ? "Unpin" : "Pin", () => api("PUT", memPath("items", x.id), { pinned: !x.pinned }).then(loadMemory));
      const change = button("Change", () => {
        const input = document.createElement("input"); input.size = 50; input.value = x.text;
        const save = button("Save", () => api("PUT", memPath("items", x.id), { text: input.value }).then(loadMemory)
          .catch((err) => alert(err.message)));
        li.replaceChildren(input, " ", save, " ", button("Cancel", loadMemory));
        input.focus();
      });
      const forget = button("Forget", () => api("DELETE", memPath("items", x.id)).then(loadMemory), "danger");
      li.append(words, " ", pin, " ", change, " ", forget);
      list.append(li);
    }
    box.append(head, list);
  }
  if (m.retired && m.retired.length) {
    // What a conversation showed to be no longer true: kept out of mind, but the owner can bring one back.
    const more = document.createElement("details");
    const title = document.createElement("summary");
    text(title, "No longer true (" + m.retired.length + "): replaced or retired after a conversation");
    const list = document.createElement("ul"); list.className = "log";
    for (const x of m.retired) {
      const li = document.createElement("li");
      const words = document.createElement("span"); words.className = "muted"; text(words, x.text);
      li.append(words, " ", button("Restore", () => api("PUT", memPath("items", x.id), { status: "active" }).then(loadMemory)),
        " ", button("Forget", () => api("DELETE", memPath("items", x.id)).then(loadMemory), "danger"));
      list.append(li);
    }
    more.append(title, list);
    box.append(more);
  }
}

function showSessions(m) {
  const list = $("mem-sessions");
  list.replaceChildren();
  text($("mem-session-count"), m.session_count === 0 ? "None yet." :
    m.session_count > m.sessions.length ? "The newest " + m.sessions.length + " of " + m.session_count + "." : "");
  for (const e of m.sessions) {
    const li = document.createElement("li");
    const when = document.createElement("span"); when.className = "who";
    const t0 = new Date(e.start * 1000), t1 = new Date(e.end * 1000);
    const hm = (d) => d.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" });
    const from = hm(t0), to = hm(t1);
    text(when, e.when + " " + from + (to !== from ? "–" + to : ""));
    const words = document.createElement("span");
    if (e.title) { const b = document.createElement("b"); text(b, e.title); words.append(b, " — "); }
    words.append((e.summary || (e.done ? "" : "(to be summed up)")) + (e.mood ? " (" + e.mood + ")" : ""));
    const show = button("Show words", async () => {
      const r = await api("GET", memPath("sessions", e.id));
      const name = $("mem-name").textContent || "Character";
      const log = document.createElement("ol"); log.className = "log";
      for (const t of r.turns) {
        const row = document.createElement("li");
        row.append("You: " + (t.user || ""), document.createElement("br"),
          name + ": " + (t.reply || "") + (t.interrupted ? " (interrupted)" : ""));
        log.append(row);
      }
      show.remove();
      li.append(log);
    });
    const edit = button("Change", () => {
      const box = document.createElement("textarea"); box.rows = 3; box.maxLength = 700; box.value = e.summary || "";
      const save = button("Save", () => api("PUT", memPath("sessions", e.id), { summary: box.value }).then(loadMemory)
        .catch((err) => alert(err.message)));
      li.replaceChildren(when, box, save, button("Cancel", loadMemory));
      box.focus();
    });
    const forget = button("Forget", () => confirm("Forget this conversation, every word of it?") &&
      api("DELETE", memPath("sessions", e.id)).then(loadMemory).catch((err) => alert(err.message)), "danger");
    li.append(when, words, " ", show, " ", edit, " ", forget);
    list.append(li);
  }
}

function showDiary(m) {
  const list = $("mem-diary");
  list.replaceChildren();
  if (!m.diary.length) { const li = document.createElement("li"); text(li, "No entries yet."); list.append(li); }
  for (const d of m.diary) {
    const li = document.createElement("li");
    const day = document.createElement("span"); day.className = "who"; text(day, d.day);
    const words = document.createElement("span"); text(words, d.text);
    const edit = button("Change", () => {
      const box = document.createElement("textarea"); box.rows = 5; box.value = d.text;
      const save = button("Save", () => api("PUT", memPath("diary", d.day), { text: box.value }).then(loadMemory));
      li.replaceChildren(day, box, save, button("Cancel", loadMemory));
    });
    const forget = button("Forget", () => api("DELETE", memPath("diary", d.day)).then(loadMemory), "danger");
    li.append(day, words, " ", edit, " ", forget);
    list.append(li);
  }
}

function button(label, onClick, className) {
  const b = document.createElement("button");
  text(b, label);
  b.className = "small" + (className ? " " + className : "");
  b.addEventListener("click", onClick);
  return b;
}

$("btn-save-notes").addEventListener("click", () => api("PUT", "/api/memory/" + state.active, { notes: $("mem-notes").value }).then(loadMemory));
$("btn-new-conversation").addEventListener("click", () => api("POST", memPath("new")).then(loadMemory));
$("btn-add-memory").addEventListener("click", async () => {
  try {
    await api("POST", memPath("items"), { text: $("mem-add-text").value, category: $("mem-add-category").value,
      when: $("mem-add-when").value || null, follow_up: !!$("mem-add-when").value, pinned: false });
    $("mem-add-text").value = ""; $("mem-add-when").value = "";
    text($("mem-add-msg"), "Added.");
    loadMemory();
  } catch (err) { text($("mem-add-msg"), err.message); }
});
$("btn-clear-memory").addEventListener("click", () => confirm("Forget everything this character remembers: every conversation, every memory, the diary and your notes?") &&
  api("DELETE", "/api/memory/" + state.active).then(loadMemory));

// ----- services and keys
const FIELDS = { llm: ["provider", "model", "base_url", "effort", "max_tokens", "server", "context"], stt: ["provider", "model", "base_url"],
                 tts: ["provider", "model", "voice", "base_url"] };
// For each service: which saved key it uses, where to get one, and a typical model.
const SERVICES = {
  openai: { key: "openai", hint: "Get a key at platform.openai.com → API keys.", llm: "e.g. gpt-4.1-mini", stt: "e.g. gpt-4o-mini-transcribe", tts: "e.g. gpt-4o-mini-tts" },
  anthropic: { key: "anthropic", hint: "Get a key at console.anthropic.com → API keys.", llm: "claude-opus-5-5 (or claude-haiku-5-5: faster, cheaper)" },
  groq: { key: "groq", hint: "Get a free key at console.groq.com → API keys.", llm: "press List models", stt: "whisper-large-v3-turbo" },
  openrouter: { key: "openrouter", hint: "Get a key at openrouter.ai → Keys.", llm: "press List models" },
  gemini: { key: "openai_compatible", hint: "Get a key at aistudio.google.com → Get API key (has a free tier).", llm: "e.g. gemini-3.5-flash-lite" },
  custom: { key: "openai_compatible", hint: "The key for the service at the address below, if it needs one.", llm: "", stt: "", tts: "" },
  elevenlabs: { key: "elevenlabs", hint: "Get a key at elevenlabs.io → Developers → API keys.", tts: "eleven_flash_v2_5" },
  cartesia: { key: "cartesia", hint: "Get a key at play.cartesia.ai → API keys.", tts: "sonic-3.6" },
  fishaudio: { key: "fishaudio", hint: "Get a key at fish.audio → API keys (includes a free model: s2.1-pro-free).", tts: "s2.1-pro" },
  inworld: { key: "inworld", hint: "Get a Basic key at platform.inworld.ai → Settings → API keys.", tts: "inworld-tts-2" },
  minimax: { key: "minimax", hint: "Get a key at platform.minimax.io → API keys.", tts: "speech-2.8-turbo" },
  deepgram: { key: "deepgram", hint: "Get a key at console.deepgram.com → API keys. The voice is its model name: press List voices.", tts: "" },
  google: { key: "google_tts", hint: "A Google Cloud API key with the Text-to-Speech API turned on (console.cloud.google.com → APIs & Services). Press List voices; Chirp 3 HD voices sound best.", tts: "" },
  local: { key: "", hint: "Runs on the device: no key and no cost." },
  selfhosted: { key: "local_llm", hint: "Free, and private: the model runs on your own computer. A key only if your server asks for one.", llm: "press List models" },
};

async function loadSettings() {
  const s = state.settings = await api("GET", "/api/settings");
  for (const [group, names] of Object.entries(FIELDS)) {
    for (const n of names) { const el = $(group + "-" + n); if (el) el.value = s[group][n] ?? ""; }
  }
  if (!$("llm-effort").value) $("llm-effort").value = "low";
  $("dev-volume").value = s.volume;
  $("dev-mode").value = s.listening.mode;
  $("dev-end_silence").value = s.listening.end_silence;
  $("dev-voice_interrupt").checked = !!s.listening.voice_interrupt;
  $("dev-memory").checked = !!s.conversation.memory;
  $("dev-search").checked = s.conversation.web_search !== false;
  $("dev-gestures").checked = s.conversation.gestures !== false;
  $("dev-family").checked = !!(s.family_safe || {}).on;
  $("dev-family-pw-row").hidden = true;
  renderKeys(await api("GET", "/api/keys"));
}

// Show only what the chosen service needs: its key, its address, its options.
function shapeGroup(group) {
  const provider = $(group + "-provider").value;
  const info = SERVICES[provider] || {};
  const box = document.querySelector('fieldset[data-group="' + group + '"]');
  for (const el of box.querySelectorAll(".for-custom")) el.hidden = provider !== "custom";
  for (const el of box.querySelectorAll(".for-selfhosted")) el.hidden = provider !== "selfhosted";
  for (const el of box.querySelectorAll(".for-address")) el.hidden = provider !== "custom" && provider !== "selfhosted";
  const address = box.querySelector(".for-address input");
  if (address) address.placeholder = provider === "selfhosted" ? "e.g. 192.168.1.20 or my-laptop.local" : "https://…/v1";
  for (const el of box.querySelectorAll(".for-anthropic")) el.hidden = provider !== "anthropic";
  for (const el of box.querySelectorAll(".for-cloud")) el.hidden = group === "tts" ? NO_MODEL.has(provider) : provider === "local";
  for (const el of box.querySelectorAll(".for-voicelist")) el.hidden = !VOICE_LIST_PROVIDERS.has(provider);
  const model = $(group + "-model");
  if (model && info[group] !== undefined) model.placeholder = info[group];
  const keybox = box.querySelector(".keybox");
  keybox.replaceChildren();
  keybox.hidden = !provider;
  if (!provider) return;
  const hint = document.createElement("span"); hint.className = "hint"; text(hint, info.hint || "");
  keybox.append(hint);
  if (!info.key) return;
  const saved = !!keyStatus[info.key];
  const status = document.createElement("span"); status.className = saved ? "ok" : "";
  text(status, saved ? "Key saved ✓ " : "No key yet. ");
  const input = document.createElement("input"); input.type = "password"; input.autocomplete = "off";
  input.placeholder = saved ? "paste a new key to replace it" : "paste the key here";
  input.className = "key-input";
  const save = document.createElement("button"); save.type = "button"; text(save, "Save key");
  save.addEventListener("click", async () => {
    try { keyStatus = await api("PUT", "/api/keys/" + info.key, { value: input.value.trim() }); refreshKeys(); }
    catch (err) { text(status, err.message + " "); }
  });
  keybox.append(status, input, save);
}

function refreshKeys() {
  for (const g of Object.keys(FIELDS)) shapeGroup(g);
  renderKeys(keyStatus);
}

for (const g of Object.keys(FIELDS)) $(g + "-provider").addEventListener("change", () => shapeGroup(g));

function renderKeys(status) {
  keyStatus = status;
  const box = $("keys");
  box.replaceChildren();
  for (const [name, set] of Object.entries(status)) {
    const row = document.createElement("div"); row.className = "key";
    const label = document.createElement("span"); text(label, (KEY_NAMES[name] || name) + (set ? " (set)" : ""));
    const input = document.createElement("input"); input.type = "password"; input.autocomplete = "off";
    input.placeholder = set ? "replace key" : "paste key";
    const save = document.createElement("button"); text(save, "Save");
    save.addEventListener("click", async () => { keyStatus = await api("PUT", "/api/keys/" + name, { value: input.value.trim() }); refreshKeys(); });
    row.append(label, input, save);
    if (set) {
      const clear = document.createElement("button"); clear.className = "danger"; text(clear, "Remove");
      clear.addEventListener("click", async () => { keyStatus = await api("PUT", "/api/keys/" + name, { value: "" }); refreshKeys(); });
      row.append(clear);
    }
    box.append(row);
  }
  for (const g of Object.keys(FIELDS)) shapeGroup(g);
  shapeCharVoice();
}

async function saveServices() {
  const changes = {};
  for (const [group, names] of Object.entries(FIELDS)) {
    changes[group] = {};
    for (const n of names) {
      const el = $(group + "-" + n);
      if (el) changes[group][n] = el.type === "number" ? Number(el.value) : el.value.trim();
    }
  }
  state.settings = await api("PUT", "/api/settings", changes);
  shapeCharVoice();
}

for (const b of document.querySelectorAll("[data-test]")) {
  b.addEventListener("click", async () => {
    const out = $("test-" + b.dataset.test);
    text(out, "Saving and testing…");
    try {
      await saveServices();
      const r = await api("POST", "/api/test/" + b.dataset.test);
      text(out, (r.ok ? "Working: " : "Not working yet: ") + r.message);
      api("GET", "/api/status").then(setStatus).catch(() => {});
    } catch (err) { text(out, "Not working yet: " + err.message); }
  });
}

$("btn-models").addEventListener("click", async () => {
  try { await saveServices(); } catch (err) { return text($("test-llm"), err.message); }
  const r = await api("GET", "/api/models");
  const list = $("llm-models");
  list.replaceChildren();
  for (const m of r.models) { const o = document.createElement("option"); o.value = m; list.append(o); }
  text($("test-llm"), r.ok ? r.models.length + " models found: click the Model box to choose" : "Could not list models: " + r.message);
});

$("btn-voices").addEventListener("click", async () => {
  try { await saveServices(); } catch (err) { return text($("test-tts"), err.message); }
  const r = await api("GET", "/api/voices");
  const list = $("tts-voices");
  list.replaceChildren();
  for (const v of r.voices) { const o = document.createElement("option"); o.value = v.id; o.label = v.name; list.append(o); }
  text($("test-tts"), r.ok ? r.voices.length + " voices found: click the Voice box to choose" : "Could not list voices: " + r.message);
});

// ----- the device
$("dev-family").addEventListener("change", () => {
  // Turning family-safe mode off asks for the password again (a child may have the page open).
  $("dev-family-pw-row").hidden = $("dev-family").checked || !(state.settings.family_safe || {}).on;
});
$("btn-save-device").addEventListener("click", async () => {
  try {
    await api("PUT", "/api/settings", {
      volume: Number($("dev-volume").value),
      listening: { mode: $("dev-mode").value, end_silence: Number($("dev-end_silence").value),
                   voice_interrupt: $("dev-voice_interrupt").checked },
      conversation: { memory: $("dev-memory").checked, web_search: $("dev-search").checked,
                      gestures: $("dev-gestures").checked },
    });
    const family = $("dev-family").checked;
    if (family !== !!(state.settings.family_safe || {}).on) {
      await api("POST", "/api/family-safe", family ? { on: true } : { on: false, password: $("dev-family-pw").value });
      $("dev-family-pw").value = "";
    }
    await loadSettings();
    text($("device-msg"), "Saved.");
  } catch (err) { text($("device-msg"), err.message); }
});

$("pw-form").addEventListener("submit", async (e) => {
  e.preventDefault();
  try { await api("POST", "/api/password", { old: $("pw-old").value, new: $("pw-new").value }); text($("pw-msg"), "Changed."); }
  catch (err) { text($("pw-msg"), err.message); }
  $("pw-old").value = ""; $("pw-new").value = "";
});

$("btn-logout").addEventListener("click", async () => { await api("POST", "/api/logout"); showLogin(false); });

start().catch((err) => { text($("login-error"), err.message); showLogin(false); });
