// SPDX-License-Identifier: GPL-2.0-or-later
// The store's build in a tab (docs/folded.md#bp6-store-s6), from /check to playing, in headless
// Chrome, as a person goes: the file dropped on /check, "Build it in this tab (experiment)", "Build it here", the
// build followed, Play; then the player plays it from OPFS and its lines are printed as `PLAY <line>` until
// `pisco exit <n>`; then /library shows it under "Built in this browser".
//   node tools/store-tab-chrome.mjs <store origin> <app> <file> [<shots dir>]
// <store origin>: the store's pages (cloud/apps/store, `vp preview`) with the site behind them (PISCO_SITE): its
// catalogue with `builder` and the app's `in_tab`, /play/<v>/builder.json and builder/, /files/sha256/. The file is
// given to the page from <store origin>/files/e2e/<name>, as a drop: put it there. With <shots dir>, a picture of
// each page on the way (WIDTH, 1280 by default, and THEME). RELOAD=1 reloads the page while it compiles.
import { spawn } from 'node:child_process';
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';

const [origin, app, file, shots] = process.argv.slice(2);
if (!origin || !app || !file) { console.error('usage: node tools/store-tab-chrome.mjs <store origin> <app> <file> [<shots dir>]'); process.exit(2); }
const port = +(process.env.CDP_PORT || 9344);
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'store-tab-'));
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', '--hide-scrollbars', `--remote-debugging-port=${port}`, '--no-first-run',
  `--user-data-dir=${profile}`, '--no-sandbox', '--disable-dev-shm-usage', '--window-size=1280,1400', 'about:blank'], { stdio: 'ignore' });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const t0 = Date.now(), at = () => ((Date.now() - t0) / 1000).toFixed(1);
let target = null;
for (let i = 0; !target; i++) {
  await sleep(200);
  target = await fetch(`http://127.0.0.1:${port}/json`).then((r) => r.json()).then((l) => l.find((t) => t.type === 'page')).catch(() => null);
  if (i > 100) { console.error('store-tab-chrome: no Chrome'); process.exit(1); }
}
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener('open', r));
let id = 0, playing = false, exit = null;
const waiting = new Map();
ws.addEventListener('message', ({ data }) => {
  const m = JSON.parse(data);
  if (waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
  if (m.method === 'Runtime.exceptionThrown') console.log(`page: ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`);
  if (m.method === 'Runtime.consoleAPICalled') {
    const text = m.params.args.map((a) => a.value ?? a.description).join(' ');
    if (playing) { console.log(`PLAY ${text}`); const x = /^pisco exit (\d+)/.exec(text); if (x) exit = +x[1]; }
  }
});
const send = (method, params = {}) => new Promise((r) => { id++; waiting.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
const run = async (expression) => (await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true })).result?.result?.value;
// (the profile goes with it: a build leaves its bundle and the app in its OPFS, about 200 MB)
const stop = (code) => {
  try { chrome.kill('SIGKILL'); } catch {}
  try { fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 }); } catch {}
  process.exit(code);
};
const until = async (what, expression, seconds) => {
  for (let i = 0; i < seconds * 4; i++) { if (await run(expression)) return; await sleep(250); }
  console.error(`store-tab-chrome: ${at()} s: no ${what}`); console.error(await run('document.querySelector("main")?.innerText')); stop(1);
};
const shot = async (name) => {
  if (!shots) return;
  fs.mkdirSync(shots, { recursive: true });
  const { result } = await send('Page.captureScreenshot', { format: 'png', captureBeyondViewport: true });
  fs.writeFileSync(path.join(shots, `${name}.png`), Buffer.from(result.data, 'base64'));
};
// a button or link by its words
const named = (tag, words) => `[...document.querySelectorAll(${JSON.stringify(tag)})].find((e) => e.textContent.trim() === ${JSON.stringify(words)})`;
const go = async (url) => { await send('Page.navigate', { url }); await sleep(500); };

await send('Runtime.enable'); await send('Page.enable');
// THEME=dark|light: the store's theme, as a person's choice is kept; WIDTH=390: a phone's width, with a mouse (a
// phone itself, its pointer coarse, is offered no build: the tests say so)
const width = +(process.env.WIDTH || 1280);
await send('Emulation.setDeviceMetricsOverride', { width, height: 1400, deviceScaleFactor: 1, mobile: false });
if (process.env.THEME) { await go(origin); await run(`localStorage.setItem('pisco-theme', ${JSON.stringify(process.env.THEME)}), true`); }

// /check: the file dropped on the page; its fingerprint read in the tab
await go(`${origin}/check`);
await until('page', 'document.readyState === "complete" && !!document.querySelector("[aria-label=\\"Check a file\\"]")', 30);
await sleep(1000);
await run(`(async () => {
  const b = await (await fetch(${JSON.stringify(`/files/e2e/${path.basename(file)}`)})).blob();
  const dt = new DataTransfer(); dt.items.add(new File([b], ${JSON.stringify(path.basename(file))}));
  window.dispatchEvent(new DragEvent('drop', { dataTransfer: dt, bubbles: true, cancelable: true }));
  return true; })()`);
await until('"Build it in this tab (experiment)" on /check', `!!${named('button', 'Build it in this tab (experiment)')}`, 60);
console.log(`${at()} s: /check knows the file and offers to build it in this tab`);
await shot('1-check');
await run(`${named('button', 'Build it in this tab (experiment)')}.click(), true`);
await until('build page with the file kept', `location.pathname === "/build" && new URLSearchParams(location.search).has("input") && !!${named('button', 'Build it here')}`, 60);
console.log(`${at()} s: ${(await run('location.pathname + location.search'))}: the file kept, the cost said`);
await shot('2-card');
await run(`${named('button', 'Build it here')}.click(), true`);
let last = '', reloaded = !process.env.RELOAD;
for (let i = 0; ; i++) {
  const now = await run('document.querySelector("[role=status] b")?.textContent');
  if (now !== last) { console.log(`${at()} s: ${now}`); last = now; }
  // RELOAD=1: the page reloaded while it compiles; the build is offered to go on, from what was kept
  if (!reloaded && now === 'Compiling it…' && await run('/[1-9][0-9]* of/.test(document.querySelector("[role=progressbar]")?.getAttribute("aria-valuetext") ?? "")')) {
    reloaded = true;
    await send('Page.reload'); await sleep(500);
    await until('"Go on building" after the reload', `!!${named('button', 'Go on building')}`, 60);
    console.log(`${at()} s: reloaded part way; offered to go on`);
    await shot('3-reloaded');
    await run(`${named('button', 'Go on building')}.click(), true`);
  }
  if (i === 40) await shot('3-building');
  if (await run(`!!document.querySelector("h2") && [...document.querySelectorAll("h2")].some((h) => /is ready\\.|did not build/.test(h.textContent))`)) break;
  if (i > 4 * 1800) { console.error('store-tab-chrome: timed out'); stop(1); }
  await sleep(250);
}
await shot('4-done');
const play = await run(`${named('a', 'Play')}?.getAttribute('href') ?? [...document.querySelectorAll('a')].find((a) => /from=opfs/.test(a.href))?.getAttribute('href')`);
if (!play) { console.error('store-tab-chrome: it did not build'); console.error(await run('document.querySelector("main").innerText')); stop(1); }
console.log(`${at()} s: built; Play is ${play}`);

// /library: the app under "Built in this browser"
await go(`${origin}/library`);
await until('"Built in this browser" in the library', `[...document.querySelectorAll("h2")].some((h) => /Built in this browser/.test(h.textContent))`, 30);
console.log(`${at()} s: /library lists it under "Built in this browser"`);
await shot('5-library');

// the player, from OPFS (the person presses start; here autostart)
playing = true;
await go(new URL(`${play}&autostart=1&SW_CLOCK=16667`, origin).href);
for (let i = 0; exit === null; i++) {
  if (i === 4 * 20) await shot('6-playing');
  if (i > 4 * 300) { console.error('store-tab-chrome: the player did not end'); console.error(await run('document.body.innerText')); stop(1); }
  await sleep(250);
}
console.log(`${at()} s: the player ended with ${exit}`);
stop(exit === 0 ? 0 : 1);
