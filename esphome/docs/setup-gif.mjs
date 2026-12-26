// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Animated GIF of the setup for README.md: docs/images/setup.gif (dark theme).
//
//   cd esphome/sim && ./run-qemu.sh                      # the emulation, web interface on :8080
//   node esphome/docs/setup-gif.mjs <chrome> http://localhost:8080/setup /tmp/gif [esphome/docs/images/setup.gif]
//
// Walks through the setup steps, draws a digit box with the mouse and saves (only in the emulation:
// Save & read stores the settings on the device it runs against). Needs Node 22 and ImageMagick.
import { spawn, execFileSync } from "node:child_process";
import { writeFileSync, mkdtempSync, mkdirSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const [chrome, url, out, gif = "esphome/docs/images/setup.gif"] = process.argv.slice(2);
mkdirSync(out, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const port = 9335;
const proc = spawn(chrome, [`--remote-debugging-port=${port}`, "--headless", "--no-sandbox", "--hide-scrollbars",
  `--user-data-dir=${mkdtempSync(join(tmpdir(), "gif-"))}`, "about:blank"], { stdio: "ignore" });
let target;
for (let i = 0; i < 50 && !target; i++) {
  await sleep(200);
  try { target = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((t) => t.type === "page"); } catch {}
}
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((r) => (ws.onopen = r));
let id = 0; const pending = new Map();
ws.onmessage = (m) => { const d = JSON.parse(m.data); if (pending.has(d.id)) { pending.get(d.id)(d); pending.delete(d.id); } };
const cdp = (method, params = {}) => new Promise((r) => { const i = ++id; pending.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
const js = async (expr) => {
  const r = await cdp("Runtime.evaluate", { expression: `(async () => { ${expr} })()`, awaitPromise: true, returnByValue: true });
  if (r.result.exceptionDetails) throw new Error(JSON.stringify(r.result.exceptionDetails));
  return r.result.result.value;
};

const frames = [];   // [file, delay in 1/100 s, caption]
async function frame(caption, delay) {
  await sleep(150);
  const r = await cdp("Page.captureScreenshot", { format: "png", clip: { x: 0, y: 0, width: 1280, height: 720, scale: 1 } });
  const file = join(out, `f${String(frames.length).padStart(3, "0")}.png`);
  writeFileSync(file, Buffer.from(r.result.data, "base64"));
  frames.push([file, delay, caption]);
}
// headless screenshots have no mouse pointer: an arrow drawn in the page follows it
const CURSOR = `<svg xmlns="http://www.w3.org/2000/svg" width="22" height="30" viewBox="0 0 22 30"><path d="M1 1v24l6-6 4 9 4-2-4-9h8z" fill="#fff" stroke="#000" stroke-width="1.5"/></svg>`;
async function mouse(type, x, y) {
  await js(`let c = document.getElementById("gifCursor");
    if (!c) { c = document.createElement("div"); c.id = "gifCursor"; c.innerHTML = ${JSON.stringify(CURSOR)};
      c.style.cssText = "position:fixed;z-index:9999;pointer-events:none;"; document.body.append(c); }
    c.style.left = "${x - 1}px"; c.style.top = "${y - 1}px"; return 1;`);
  await cdp("Input.dispatchMouseEvent", { type, x, y, button: "left", buttons: type === "mouseReleased" ? 0 : 1, clickCount: 1 });
}

await cdp("Page.enable"); await cdp("Runtime.enable");
await cdp("Emulation.setEmulatedMedia", { features: [{ name: "prefers-color-scheme", value: "dark" }] });
await cdp("Emulation.setDeviceMetricsOverride", { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
  localStorage.setItem("aiote.expert", "0");
  localStorage.setItem("aiote.theme", "dark");
  localStorage.setItem("aiote.updChecked", String(Date.now()));
  localStorage.removeItem("aiote.updAvail");
  const realFetch = window.fetch;
  window.fetch = (u, o) => String(u).includes("githubusercontent.com") ? Promise.resolve(new Response("", { status: 404 })) : realFetch(u, o);` });
await cdp("Page.navigate", { url });
await sleep(6000);
await js("for (let i = 0; i < 60 && !(S.raw && S.aligned && S.cfg); i++) await new Promise(r => setTimeout(r, 250)); return 1;");

const page = (p) => js(`document.querySelector('[data-page=${p}]').click(); await new Promise(r => setTimeout(r, 1500)); return 1;`);
const step = (k, sel) => js(`S.step = ${JSON.stringify(k)}; S.sel = ${JSON.stringify(sel || null)}; renderAll(); await new Promise(r => setTimeout(r, 500)); return 1;`);

await page("overview");
await frame("The meter, read by the ESP32-CAM", 250);
await page("setup");
await step("picture"); await frame("1  Picture: straighten it", 220);
await step("markers"); await frame("2  Markers: two distinctive spots for the alignment", 220);

// 3 Digits: take away the last box and draw it again with the mouse
await step("digits");
const box = await js(`const m = meter(), r = m.digits[m.digits.length - 1];
  edit(() => { m.digits.pop(); S.sel = null; }); renderAll(); await new Promise(r => setTimeout(r, 300));
  const c = $("edCanvas"), b = c.getBoundingClientRect(), k = b.width / c.width;
  return { x0: b.left + r.x * k, y0: b.top + r.y * k, x1: b.left + (r.x + r.w) * k, y1: b.top + (r.y + r.h) * k };`);
await frame("3  Digits: drag a box around each digit", 120);
await mouse("mouseMoved", box.x0, box.y0);
await mouse("mousePressed", box.x0, box.y0);
for (let i = 1; i <= 6; i++) {
  await mouse("mouseMoved", box.x0 + (box.x1 - box.x0) * i / 6, box.y0 + (box.y1 - box.y0) * i / 6);
  await frame("3  Digits: drag a box around each digit", 18);
}
await mouse("mouseReleased", box.x1, box.y1);
await sleep(300);
await frame("3  Digits: drag a box around each digit", 200);

await js(`document.getElementById("gifCursor")?.remove(); return 1;`);
await step("dials"); await frame("4  Dials: a square per pointer", 220);
await step("reading"); await frame("5  Reading: decimal point and plausibility checks", 220);
await js(`[...document.querySelectorAll("button")].find((b) => /^Save & read/.test(b.textContent)).click(); return 1;`);
await frame("Save & read", 100);
await js("const n = S.imageSeq; for (let i = 0; i < 60 && S.imageSeq === n; i++) await new Promise(r => setTimeout(r, 250)); return 1;");
await page("overview");
await frame("Done: the value goes to Home Assistant", 350);

ws.close(); proc.kill();

// 960 px wide with the caption below, 160 colours, only the changes stored per frame
const FONT = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf";
const args = [];
for (const [file, delay, caption] of frames) {
  const c = file.replace(".png", "_c.png");
  execFileSync("magick", [file, "-resize", "960x", "-background", "#0b0f17", "-gravity", "south", "-splice", "0x52",
    "-font", FONT, "-pointsize", "24", "-fill", "#e6edf7", "-annotate", "+0+12", caption, c]);
  args.push("-delay", String(delay), c);
}
execFileSync("magick", [...args, "-loop", "0", "-dither", "None", "-colors", "160", "-layers", "Optimize", gif]);
console.log(`${frames.length} frames -> ${gif}`);
process.exit(0);
