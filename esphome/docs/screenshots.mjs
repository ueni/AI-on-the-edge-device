// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Screenshots of the web interface for esphome/README.md (dark theme, 1280 px wide, plus a phone).
//
//   cd esphome/sim && ./run-qemu.sh                      # the emulation, web interface on :8080
//   node esphome/docs/screenshots.mjs <chrome> http://localhost:8080/setup /tmp/shots
//   node esphome/docs/screenshots.mjs <chrome> http://<device>/setup /tmp/shots   # or a real device
//
// Only reads and navigates, nothing is saved. THEME=light for the light theme. The WiFi name and the
// MAC part of the host name are replaced in the pictures.
// <chrome>: a Chrome/Chromium binary (e.g. chrome-headless-shell). Needs Node 22 (built-in WebSocket).
// The camera panel needs an esp32_camera: for its screenshot the status is completed with the
// sensor state of an ESP32-CAM (OV2640), as the emulation has no camera sensor.
// The PNGs are converted to the JPEGs in docs/images/ (camera panel cropped, phone views side by side).
import { spawn } from "node:child_process";
import { writeFileSync, mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const [chrome, url, out] = process.argv.slice(2);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const port = 9333;
const proc = spawn(chrome, [`--remote-debugging-port=${port}`, "--headless", "--no-sandbox", "--hide-scrollbars",
  `--user-data-dir=${mkdtempSync(join(tmpdir(), "shots-"))}`, "about:blank"], { stdio: "ignore" });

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
async function size(w, h, mobile = false) {
  await cdp("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: 1, mobile });
}
async function shot(name, clipToContent = true) {
  await sleep(700);
  let clip;
  if (clipToContent) {
    const hgt = await js("const m = document.querySelector('main'); return Math.ceil(m.getBoundingClientRect().bottom + 16);");
    const w = await js("return document.documentElement.clientWidth;");
    clip = { x: 0, y: 0, width: w, height: hgt, scale: 1 };
  }
  const r = await cdp("Page.captureScreenshot", { format: "png", clip, captureBeyondViewport: true });
  writeFileSync(join(out, name + ".png"), Buffer.from(r.result.data, "base64"));
  console.log("saved", name);
}

await cdp("Page.enable"); await cdp("Runtime.enable");
await cdp("Emulation.setEmulatedMedia", { features: [{ name: "prefers-color-scheme", value: process.env.THEME || "dark" }] });
await size(1280, 800);
// Camera status of an ESP32-CAM (OV2640): the emulation has no esp32_camera, the panel needs one
await cdp("Page.addScriptToEvaluateOnNewDocument", { source: `
  localStorage.setItem("aiote.expert", "0");
  localStorage.setItem("aiote.devOpen", '["devModels"]');   // the device page with the models open
  localStorage.setItem("aiote.theme", ${JSON.stringify(process.env.THEME || "dark")});
  localStorage.setItem("aiote.updChecked", String(Date.now()));   // no update notice in the pictures
  localStorage.removeItem("aiote.updAvail");
  const realFetch = window.fetch;
  const mask = (t) => t.replace(/"ssid":"[^"]*"/g, '"ssid":"MyWiFi"').replace(/ai-meter-[0-9a-f]{6}/g, "ai-meter-a1b2c3");
  window.fetch = async (u, o) => {
    if (String(u).includes("githubusercontent.com")) return new Response("", { status: 404 });  // no update notice
    const r = await realFetch(u, o);
    if (!["/status", "/device", "/config"].some((e) => String(u).endsWith(e)) || !r.ok) return r;
    const text = mask(await r.text());
    const d = JSON.parse(text);
    if (!String(u).endsWith("/status") || !window.__fakeCamera || (d.camera && d.camera.sensor))
      return new Response(text, { status: 200, headers: { "Content-Type": "application/json" } });
    d.camera = { settings: true, flash: true, flash_brightness: 50, sensor: { pid: 0x26, brightness: 0, contrast: 0, saturation: 0,
      sharpness: 0, denoise: 0, special_effect: 0, wb_mode: 0, awb: 1, awb_gain: 1, aec: 1, aec2: 0, ae_level: 0, aec_value: 300,
      agc: 1, agc_gain: 0, gain_ceiling: 0, bpc: 0, wpc: 1, raw_gma: 1, lenc: 1, hmirror: 0, vflip: 0, dcw: 1, jpeg_quality: 10 } };
    return new Response(JSON.stringify(d), { status: 200, headers: { "Content-Type": "application/json" } });
  };` });
await cdp("Page.navigate", { url });
await sleep(6000);
const waitIdle = "for (let i = 0; i < 60 && !(S.raw && S.aligned && S.cfg); i++) await new Promise(r => setTimeout(r, 250)); return true;";
await js(waitIdle);

const page = (p) => js(`document.querySelector('[data-page=${p}]').click(); await new Promise(r => setTimeout(r, 2500)); return 1;`);
const step = (k, sel) => js(`S.step = ${JSON.stringify(k)}; S.sel = ${JSON.stringify(sel || null)}; renderAll(); return 1;`);
const expert = (on) => js(`const e = document.getElementById('expert'); if (e.checked !== ${on}) { e.checked = ${on}; e.dispatchEvent(new Event('change')); } await new Promise(r => setTimeout(r, 1000)); return 1;`);

await page("overview"); await shot("overview");
await page("setup");
await step("picture"); await shot("setup-picture");
await step("markers"); await shot("setup-markers");
await step("digits", { kind: "digits", i: 1 }); await shot("setup-digits");
await step("dials", { kind: "analogs", i: 0 }); await shot("setup-dials");
await step("reading"); await shot("setup-reading");
await step("backup"); await shot("setup-backup");
await page("device"); await shot("device");

await expert(true);
await page("overview"); await shot("expert-diagnostics");
await js("window.__fakeCamera = true; await poll(); return 1;");
await page("setup"); await step("camera"); await shot("expert-camera");
await step("digits", { kind: "digits", i: 1 }); await shot("expert-digits");
await step("reading"); await shot("expert-reading");
await js("window.__fakeCamera = false; return 1;");
await expert(false);

// phone
await size(390, 844, true);
await page("overview"); await shot("mobile-overview");
await page("setup"); await step("digits", { kind: "digits", i: 1 }); await shot("mobile-setup");
await page("device"); await shot("mobile-device");

ws.close(); proc.kill();
process.exit(0);
