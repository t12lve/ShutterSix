// The interface in a real browser engine, with the pretend game of ui/mock.js.
//   node tests/ui.smoke.mjs [folder for pictures]
// No package to install. Uses Edge, Chrome or Chromium; BROWSER=<path> picks another one.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname, join, normalize } from "node:path";
import { fileURLToPath } from "node:url";

const here = fileURLToPath(new URL("..", import.meta.url)), pictures = process.argv[2];
const csp = JSON.parse(readFileSync(join(here, "app/tauri.conf.json"), "utf8")).app.security.csp;
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".json": "application/json", ".woff2": "font/woff2" };

// The files, with the same security policy as the program.
const server = createServer((req, res) => {
  const path = normalize(decodeURIComponent(new URL(req.url, "http://x").pathname)).replace(/^[\\/]+/, "") || "index.html";
  const file = join(here, "ui", path);
  if (path.includes("..") || !existsSync(file)) { res.writeHead(404).end(); return; }
  res.writeHead(200, { "content-type": TYPES[extname(file)] || "application/octet-stream", "content-security-policy": csp, "cache-control": "no-store" }).end(readFileSync(file));
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));
const origin = `http://127.0.0.1:${server.address().port}`;

const browser = [process.env.BROWSER, "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Microsoft/Edge/Application/msedge.exe", "C:/Program Files/Google/Chrome/Application/chrome.exe",
  "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge", "/usr/bin/google-chrome", "/usr/bin/chromium", "/usr/bin/chromium-browser"].find((p) => p && existsSync(p));
if (!browser) throw Error("No browser found. Set BROWSER=<path>.");
const profile = mkdtempSync(join(tmpdir(), "s6-ui-"));
const child = spawn(browser, ["--headless=new", "--disable-gpu", "--no-first-run", "--hide-scrollbars", "--disable-extensions", "--disable-component-extensions-with-background-pages", "--disable-background-timer-throttling", "--disable-renderer-backgrounding", "--disable-backgrounding-occluded-windows", "--disable-features=CalculateNativeWinOcclusion,UseEcoQoSForBackgroundProcess", `--user-data-dir=${profile}`, "--remote-debugging-port=0", "about:blank"], { stdio: ["ignore", "ignore", "pipe"] });
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const port = await new Promise((ok, no) => {
  let said = "";
  child.stderr.on("data", (d) => { said += d; const m = said.match(/127\.0\.0\.1:(\d+)/); if (m) ok(m[1]); });
  child.on("exit", () => no(Error("The browser stopped: " + said)));
  setTimeout(() => no(Error("The browser did not start: " + said)), 20000).unref();
});
let page;
for (let i = 0; i < 50 && !page; i++) { page = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((x) => x.type === "page"); if (!page) await wait(100); }
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((r) => { ws.onopen = r; });
let serial = 0;
const open = new Map(), errors = [];
ws.onmessage = ({ data }) => {
  const d = JSON.parse(data);
  if (d.id) { open.get(d.id)(d); open.delete(d.id); }
  if (/chrome-extension:|A listener indicated an asynchronous response/.test(data)) return; // what the browser itself brings
  if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
  if (d.method === "Log.entryAdded" && d.params.entry.level === "error") errors.push(d.params.entry.text);
  if (d.method === "Runtime.consoleAPICalled" && d.params.type === "error") errors.push(JSON.stringify(d.params.args.map((a) => a.description || a.value)));
};
const cdp = (method, params = {}) => new Promise((r) => { open.set(++serial, r); ws.send(JSON.stringify({ id: serial, method, params })); });
for (const m of ["Runtime.enable", "Log.enable", "Page.enable"]) await cdp(m);

const js = async (code) => {
  const { result } = await cdp("Runtime.evaluate", { expression: `(async () => { const q = (s) => document.querySelector(s), all = (s) => [...document.querySelectorAll(s)]; ${code} })()`, awaitPromise: true, returnByValue: true });
  if (result.exceptionDetails) throw Error(result.exceptionDetails.exception?.description || result.exceptionDetails.text);
  return result.result.value;
};
const load = async (query, w = 1280, h = 800) => {
  await cdp("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: 1, mobile: false });
  await cdp("Page.navigate", { url: `${origin}/?${query}` });
  for (let i = 0; i < 300; i++) { await wait(50); if (await js(`return document.readyState === "complete" && !!q("#bar button")`)) return; }
  throw Error("The page did not start: " + query + "\n" + errors.join("\n"));
};
/** A real click at the middle of the element: what covers it takes the click. */
const click = async (selector) => {
  const at = await js(`const e = q(${JSON.stringify(selector)}); if (!e) return null; e.scrollIntoView({ block: "center" }); const r = e.getBoundingClientRect(); return [r.x + r.width / 2, r.y + Math.min(r.height / 2, 60)]`);
  assert.ok(at, "not on the page: " + selector);
  for (const type of ["mousePressed", "mouseReleased"]) await cdp("Input.dispatchMouseEvent", { type, x: at[0], y: at[1], button: "left", clickCount: 1 });
  await wait(180);
};
const CODES = { Enter: 13, Escape: 27, ArrowRight: 39, ArrowDown: 40, ArrowLeft: 37, ArrowUp: 38, Tab: 9 };
const key = async (k, modifiers = 0) => {
  const text = k.length === 1 && !modifiers ? k : k === "Enter" ? "\r" : undefined;
  const windowsVirtualKeyCode = CODES[k] || k.toUpperCase().charCodeAt(0);
  await cdp("Input.dispatchKeyEvent", { type: "keyDown", key: k, modifiers, text, windowsVirtualKeyCode });
  await cdp("Input.dispatchKeyEvent", { type: "keyUp", key: k, modifiers, windowsVirtualKeyCode });
  await wait(120);
};
const type = async (text) => { await cdp("Input.insertText", { text }); await wait(200); };
const layers = () => js(`return Object.fromEntries(all(".layer").map((l) => [l.classList[1], l.querySelector("strong").textContent + "/" + (l.querySelector(".where")?.textContent || "")]))`);
const toast = () => js(`return q("#toast").hidden ? "" : q("#toast").textContent`);
const picture = async (name) => { if (pictures) { mkdirSync(pictures, { recursive: true }); writeFileSync(join(pictures, name + ".png"), Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).result.data, "base64")); } };

const ready = JSON.parse(readFileSync(join(here, "ui/data/presets.json"), "utf8")).length;
let passed = 0, failed = 0;
const test = async (name, run) => {
  errors.length = 0;
  try { await run(); assert.deepEqual(errors, [], "errors in the console"); passed++; console.log("ok   " + name); }
  catch (e) { failed++; console.log("FAIL " + name + "\n     " + String(e.message).split("\n").slice(0, 14).join("\n     ")); await picture("fail-" + failed); }
};

// ---------------------------------------------------------------- what one does with it

await test("one click applies the four layers", async () => {
  await load("mock=connected&lang=en");
  await click('.card .go[data-id="gels"]');
  for (const [l, v] of Object.entries(await layers())) assert.match(v, /Two gels/, l);
  assert.equal(await js(`return q('.card.on .go').dataset.id`), "gels");
});
await test("a locked layer stays, variants and shuffle respect it", async () => {
  await click('.lock[data-layer="shot"]');
  const kept = (await layers()).shot;
  await click('.card .go[data-id="rain"]');
  let now = await layers();
  assert.equal(now.shot, kept); assert.match(now.light, /In the rain/);
  await click('.layer.light .vars button:nth-child(2)');
  assert.notEqual((await layers()).light, now.light);
  now = await layers();
  for (let i = 0; i < 4; i++) await click('[data-do="shuffle"]');
  assert.equal((await layers()).shot, kept); assert.notDeepEqual(await layers(), now);
});
await test("a set of walls says what place it needs", async () => {
  await load("mock=connected&lang=en");
  assert.match(await js(`return q('.card:has([data-id="gels"]) .note').textContent`), /clear place/);
  await click('.card .go[data-id="leap"]'); assert.doesNotMatch(await toast(), /clear place/);
  await click('.layer.light .vars button:nth-child(3)'); assert.match(await toast(), /Pink wall, applied\. Needs a clear place/);
});
await test("undo gives the last choice back", async () => {
  await load("mock=connected&lang=en");
  await click('.card .go[data-id="gels"]'); const was = await layers();
  await click('.card .go[data-id="rain"]'); await click('[data-do="undo"]');
  assert.deepEqual(await layers(), was);
});
await test("undo says what did not come back", async () => {
  await click('.card .go[data-id="rain"]');
  await js(`mockNotes = [{ code: "person_lost", detail: "dj" }]`); await click('[data-do="undo"]');
  assert.match(await toast(), /Undone\. One person could not come back\./);
});
await test("a preset empties the hands that the one before filled", async () => {
  await load("mock=connected&lang=en");
  await click('.card .go[data-id="dive"]'); assert.match((await js(`return q(".layer.light").textContent`)), /Clear sky/);
  await click('.card .go[data-id="gels"]');
  const { right_hand, left_hand, marks } = await js(`return mockSent.at(-1).mix.act`);
  assert.deepEqual([right_hand, left_hand, marks], ["none", "none", []]);
  await key("3"); await click('.tools [data-id="faces"]'); await click('.go[data-id="smile"]');
  assert.deepEqual(await js(`return mockSent.at(-1).mix`), { act: { face: "smile" } }, "one value alone does not touch the hands");
});
await test("lamps: undo, then the power slider", async () => {
  await load("mock=connected&lang=en");
  await click('.card .go[data-id="gels"]'); const lamps = await js(`return mockSent.at(-1).mix.light.lamps`);
  await click('.lock[data-layer="shot"]'); await click('.card .go[data-id="crew"]'); await click('.layer.light .vars button:nth-child(2)');
  assert.deepEqual(await js(`return mockSent.at(-1).mix.light.lamps`), []);
  await click('[data-do="undo"]'); await click('[data-do="undo"]');
  await key("4"); await click('.tools [data-id="light"]');
  await js(`const s = q('[data-dial="power"]'); s.value = 1; for (const e of ["input", "change"]) s.dispatchEvent(new Event(e, { bubbles: true }))`);
  assert.deepEqual(await js(`return mockSent.at(-1).mix.light.lamps.map((l) => l.intensity)`), lamps.map((l) => l.intensity * 2));
});
await test("quick clicks during a send: nothing is lost, each for its person", async () => {
  await load("mock=connected&lang=en&screen=acting&part=poses");
  await js(`const go = (s) => q(s).click();
    go('.go[data-id="smoke"]'); go('.go[data-id="phone"]'); go('.tools [data-id="faces"]'); go('.go[data-id="smile"]');
    q("#target").value = "0"; q("#target").dispatchEvent(new Event("change", { bubbles: true })); go('.go[data-id="angry"]');`);
  await wait(700);
  assert.deepEqual(await js(`return mockSent`), [{ mix: { act: { pose: "smoke" } }, actor: -1 }, { mix: { act: { pose: "phone", face: "smile" } }, actor: -1 }, { mix: { act: { face: "angry" } }, actor: 0 }]);
  for (let i = 0; i < 3; i++) await click('[data-do="undo"]');
  assert.match(await js(`return q(".layer.act").textContent`), /As in the game/);
});
await test("keyboard alone: search, move, apply, favourite, screens", async () => {
  await load("mock=connected&lang=en");
  await key("k", 2); await type("rain");
  const found = await js(`return all(".card .go").map((b) => b.dataset.id)`);
  assert.ok(found.includes("rain") && found.length < 8, "found: " + found);
  await key("Enter"); await key("Enter");
  assert.match((await layers()).shot, new RegExp(await js(`return q(".card .name").textContent`)));
  await key("Escape");
  await key("k", 2); await key("Escape");
  assert.equal(await js(`return all(".card").length`), ready);
  await js(`q(".card .go").focus()`);
  await key("ArrowRight"); await key("ArrowDown"); await key("ArrowLeft");
  assert.equal(await js(`return all(".card .go").indexOf(document.activeElement)`), 3);
  assert.notEqual(await js(`const c = getComputedStyle(document.activeElement); return c.outlineStyle + c.outlineWidth`), "none0px");
  const id = await js(`return document.activeElement.dataset.id`);
  await key("f");
  assert.equal(await js(`return q('.card [data-id="${id}"]').closest(".card").querySelector(".star").getAttribute("aria-pressed")`), "true");
  for (const [n, id] of [["2", "people"], ["3", "acting"], ["4", "framing"], ["5", "settings"], ["1", "presets"]]) { await key(n); assert.equal(await js(`return q("nav [aria-current]").dataset.id`), id); }
});
await test("save, delete, put back", async () => {
  await load("mock=connected&lang=en");
  await js(`sessionStorage.clear()`); await load("mock=connected&lang=en");
  await click('.card .go[data-id="golden"]');
  await key("s", 2);
  assert.ok(await js(`return q("#dialog").open`));
  await key("a", 2); await type("My sunset <b>"); await key("Enter"); await wait(200);
  await click('.tools [data-id="mine"]');
  assert.equal(await js(`return q(".card .name").textContent`), "My sunset <b>");
  await click(".card .more"); await click('#menu [data-do="m_delete"]');
  assert.equal(await js(`return all(".card").length`), 0);
  await click("#toast button");
  assert.equal(await js(`return all(".card").length`), 1);
});
await test("the language changes everywhere at once, also for a person of the game", async () => {
  await load("mock=connected&lang=en&screen=people&part=untried");
  await js(`const s = q("#q"); s.value = "fire marshal"; s.dispatchEvent(new Event("input", { bubbles: true }))`);
  await click('.go[data-id="cs_fire_marshal"]');
  const last = `return all("#target option").at(-1).textContent`;
  assert.match(await js(last), /Fire Marshal/);
  await key("5"); await click('[data-do="language"][data-id="fr"]');
  assert.match(await js(last), /Capitaine des pompiers/);
  assert.equal(await js(`return document.documentElement.lang`), "fr");
});

await test("people: add, choose, pose, hands, marks", async () => {
  await load("mock=connected&lang=en&screen=people");
  await click('.tile .go[data-id="bouncer"]');
  assert.equal(await js(`return all(".seat").length`), 4);
  await click(".seat:nth-child(4)");
  assert.match(await js(`return q("#target").selectedOptions[0].textContent`), /3\. Bouncer/);
  await key("3"); await click('.tools [data-id="poses"]'); await click('.go[data-id="dive_side"]');
  assert.equal(await js(`return q('.go[data-id="dive_side"]').getAttribute("aria-pressed")`), "true");
  await click('.tools [data-id="hands"]');
  await click('section:nth-of-type(1) .go[data-id="pistol"]'); await click('section:nth-of-type(2) .go[data-id="pistol"]');
  assert.match(await js(`return q(".layer.act").textContent`), /Side dive.*Pistol ×2/);
  await click('.tools [data-id="marks"]');
  await click('.go[data-id="mud"]'); await click('.go[data-id="black_eye"]'); await click('.go[data-id="mud"]');
  assert.deepEqual(await js(`return all(".tile.on .go").map((b) => b.dataset.id)`), ["black_eye"]);
});
await test("a mod of today: nothing it cannot do, and it is said", async () => {
  await load("mock=old&lang=en&screen=acting");
  assert.deepEqual(await js(`return all(".tools .tabs button").map((b) => b.dataset.id)`), ["ready", "poses", "faces"]);
  await click('.tools [data-id="poses"]');
  assert.equal(await js(`return all('.go[data-id="dive_side"]').length`), 0);
  await key("1");
  assert.deepEqual(await js(`return all(".card:has(.flag) .go").map((b) => b.dataset.id)`), ["aftermath", "dive", "standoff", "leap"]);
  await key("2"); await click('[data-id="untried"]');
  assert.equal(await js(`return all(".tile .go:not(:disabled)").length`), 0);
});
await test("without the game: choices are kept, then sent", async () => {
  await load("mock=offline&lang=en");
  await click('.card .go[data-id="gels"]');
  assert.match(await toast(), /not connected/);
  assert.match((await layers()).light, /Two gels/);
  await click('.card .go[data-id="rain"]'); await click('[data-do="undo"]');
  assert.match((await layers()).light, /Two gels/);
  assert.ok(await js(`return q('[data-do="capture"]').disabled && q('[data-do="freecam"]').disabled`));
  await js(`mockLink("connected")`); await wait(100);
  assert.match(await toast(), /The game is connected/);
  await click("#toast button"); await wait(200);
  await key("3"); await click('.tools [data-id="poses"]');
  assert.equal(await js(`return q(".tile.on .go").dataset.id`), await js(`return (await (await fetch("data/presets.json")).json()).find((p) => p.id === "gels").layers.act[0].pose`));
});
await test("close button: the question comes once with two answers", async () => {
  await load("mock=connected&lang=en");
  await js(`mockEvent("close-asked")`); await wait(100);
  assert.ok(await js(`return q("#dialog").open`)); assert.equal(await js(`return all("#dialog button").length`), 2);
});

// ---------------------------------------------------------------- what one sees

const look = () => js(`
  const seen = (e) => { const r = e.getBoundingClientRect(); return r.width > 0 && r.height > 0 && getComputedStyle(e).visibility !== "hidden"; };
  const cv = new OffscreenCanvas(1, 1).getContext("2d", { willReadFrequently: true });
  const rgb = (c) => { cv.clearRect(0, 0, 1, 1); cv.fillStyle = c; cv.fillRect(0, 0, 1, 1); return [...cv.getImageData(0, 0, 1, 1).data]; };
  const lum = (c) => { const [r, g, b] = c.map((v) => { v /= 255; return v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4; }); return 0.2126 * r + 0.7152 * g + 0.0722 * b; };
  const behind = (e) => { for (; e; e = e.parentElement) { const c = rgb(getComputedStyle(e).backgroundColor); if (c[3] > 250) return c; } return [0, 0, 0, 255]; };
  const bad = [];
  const what = (e) => e.tagName.toLowerCase() + "." + e.className + " " + (e.getAttribute("aria-label") || e.textContent || "").trim().slice(0, 30);
  for (const e of all("button, select, input, .check")) if (seen(e) && !e.matches('input[type="range"]')) { const r = e.getBoundingClientRect(); if (r.width < 43.5 || r.height < 43.5) bad.push("small " + Math.round(r.width) + "x" + Math.round(r.height) + " " + what(e)); }
  for (const e of all("body *")) {
    if (e.closest("svg") || !seen(e) || ![...e.childNodes].some((n) => n.nodeType === 3 && n.data.trim())) continue;
    if (e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).display !== "inline" && !e.closest("select")) bad.push("cut " + what(e));
    if (e.closest(":disabled, .off, #toast.quiet")) continue;
    const s = getComputedStyle(e), a = lum(rgb(s.color)), b = lum(behind(e)), ratio = (Math.max(a, b) + 0.05) / (Math.min(a, b) + 0.05);
    if (ratio < 4.5) bad.push("contrast " + ratio.toFixed(2) + " " + what(e));
  }
  for (const e of all(".layer .text")) if (e.scrollHeight > e.clientHeight + 1) bad.push("cut layer " + e.textContent.slice(0, 60));
  const m = q("#main"); if (m.scrollWidth > m.clientWidth + 1) bad.push("wide main");
  if (document.documentElement.scrollWidth > innerWidth || document.documentElement.scrollHeight > innerHeight) bad.push("page larger than the window");
  return [...new Set(bad)].slice(0, 12);`);
const SCREENS = [["presets"], ["people", "tried", "groups", "untried"], ["acting", "ready", "poses", "faces", "marks", "hands"], ["framing", "shot", "light"], ["settings"]];
for (const [w, h] of [[900, 600], [1280, 800], [2560, 1440]]) for (const lang of ["fr", "en"]) {
  await test(`sizes, contrast and text, ${w}x${h}, ${lang}`, async () => {
    const wrong = [];
    for (const mode of ["connected", "offline", "busy"]) for (const [screen, ...parts] of SCREENS) for (const part of parts.length ? parts : [""]) {
      if (mode !== "connected" && (lang === "en" || !["", "tried", "ready", "shot"].includes(part))) continue;
      await load(`mock=${mode}&lang=${lang}&screen=${screen}&part=${part}`, w, h);
      for (const bad of await look()) if (!wrong.some((w) => w.endsWith(bad))) wrong.push(`${mode} ${screen} ${part}: ${bad}`);
      if (mode === "connected") await picture(`${w}-${lang}-${screen}${part && "-" + part}`);
    }
    await load(`mock=connected&lang=${lang}`, w, h);
    await click('.card .go[data-id="crew"]'); await click('.lock[data-layer="light"]');
    for (const bad of await look()) wrong.push("mix: " + bad);
    await picture(`${w}-${lang}-mix`);
    assert.deepEqual(wrong, []);
  });
}

console.log(`${passed} passed, ${failed} failed`);
await Promise.race([cdp("Browser.close"), wait(2000)]);
server.close(); child.kill();
await wait(300);
try { rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }); } catch {}
process.exit(failed ? 1 : 0);
