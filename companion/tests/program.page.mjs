// Used by program.py: clicks in the page of the real program through the debug port of WebView2.
//   node program.page.mjs <port> [picture.png]
import { writeFileSync } from "node:fs";
const [port, picture] = process.argv.slice(2);
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
let page;
for (let i = 0; i < 80 && !page; i++) { try { page = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((x) => x.type === "page"); } catch {} if (!page) await wait(150); }
if (!page) { console.log("no debug port"); process.exit(1); }
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((r) => { ws.onopen = r; });
let n = 0; const open = new Map(), errors = [];
ws.onmessage = ({ data }) => {
  const d = JSON.parse(data);
  if (d.id) { open.get(d.id)(d); open.delete(d.id); }
  if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description);
  if (d.method === "Log.entryAdded" && d.params.entry.level === "error") errors.push(d.params.entry.text);
};
const cdp = (method, params = {}) => new Promise((r) => { open.set(++n, r); ws.send(JSON.stringify({ id: n, method, params })); });
await cdp("Runtime.enable"); await cdp("Log.enable");
const js = async (code) => (await cdp("Runtime.evaluate", { expression: `(async () => { const q = (s) => document.querySelector(s); ${code} })()`, awaitPromise: true, returnByValue: true })).result?.result?.value;
const until = async (code) => { for (let i = 0; i < 80; i++) { if (await js(code)) return true; await wait(100); } return false; };
let bad = 0;
const step = (name, ok, more = "") => { if (!ok) bad++; console.log((ok ? "PASS " : "FAIL ") + name + (more ? ": " + more : "")); };
step("page started, connected to the pretend mod", await until(`return !!q(".state.connected")`), page.url);
await js(`q('.card .go[data-id="dive"]').click()`);
step("preset applied by the engine", await until(`return q("#toast").textContent.length > 0`), await js(`return q("#toast").textContent`));
await js(`q('nav [data-id="acting"]').click(); q('[data-do="part"][data-id="poses"]').click()`);
step("the game says the pose", await until(`return !!q('.tile.on .go[data-id="dive_side"]')`));
await js(`q('[data-do="undo"]').click()`);
step("undo", await until(`return !!q('.tile.on .go[data-id="none"]')`));
await js(`q('nav [data-id="presets"]').click(); q('.star[data-key="preset:rain"]').click()`);
await wait(300);
if (picture) writeFileSync(picture, Buffer.from((await cdp("Page.captureScreenshot", { format: "png" })).result.data, "base64"));
// The main thread asks for the tray again and again while the watch changes its menu: neither waits for the other for ever.
const busy = js(`const { connect } = await import("./bridge.js"), b = await connect(); for (const end = Date.now() + 4000; Date.now() < end;) await b.call("boot", { language: "fr" }); return "alive"`);
step("window and tray do not block each other", await Promise.race([busy, wait(12000)]) === "alive");
step("no error in the page", !errors.length, errors.join(" | "));
process.exit(bad ? 1 : 0);
