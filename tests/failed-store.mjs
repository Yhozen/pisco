// SPDX-License-Identifier: GPL-2.0-or-later
// tests/failed-store.mjs <app.wasm> <folders.exe> <the second run's lines>: a save the browser cannot keep is told to
// the player (web/browser/kept.js), for tests/user-folders.sh.
//   1. kept.js's order and its retries by themselves, on a store that fails when told to
//   2. fixtures/user-folders in headless Chrome, whose storage for this origin has room for 100,000 bytes (DevTools'
//      Storage.overrideQuotaForOrigin), so that its save of 300,000 is refused as on a full disk: the line is over the
//      picture, also once the picture is in full screen (or, where headless Chrome refuses that, below another element
//      of the top layer, as an element in full screen is); with room again, the page stores the file by itself and the
//      line goes; and the next run, a new page, finds every file the first one wrote
// Exit 0 when it holds; the last line says what was seen. CHROME: Chrome's program. SHOT=<out.png>: the page with the line.
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import net from 'node:net';
import { keeper } from '../web/browser/kept.js';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..'), [wasm, exe, second] = process.argv.slice(2);
let failed = 0;
const ok = (cond, what) => { console.log(`${cond ? 'ok  ' : 'FAIL'} ${what}`); if (!cond) failed++; return cond; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// ---- 1: kept.js ----
{
  const disk = new Map(), said = [], timers = []; let full = false;
  const k = keeper({ log() {}, notice: (t) => said.push(t), later: (fn) => timers.push(fn),
    store: async (m) => { if (m.remove) { disk.delete(m.remove); return; } if (full && m.save.data.length > 2) { const e = new Error('no room'); e.name = 'QuotaExceededError'; throw e; } disk.set(m.save.name, m.save.data); } });
  const save = (name, data) => k.put({ save: { name, data } }), is = (what) => ok(JSON.stringify([...disk]) === what[0] && JSON.stringify(said) === what[1] && timers.length === what[2], `${what[3]}${process.env.VERBOSE ? ` ${JSON.stringify([[...disk], said, timers.length])}` : ''}`);
  const no = 'The last save could not be kept: the browser\'s storage is full.';
  save('a', 'old'); await k.settled(); full = true; save('a', 'new'); save('b', 'bbb'); await k.settled();
  is(['[["a","old"]]', JSON.stringify([no]), 1, 'two saves refused in a row: the old file stays, one line, one try later']);
  save('c', 'c'); await k.settled();
  is(['[["a","old"],["c","c"]]', JSON.stringify([no]), 1, 'a small one that fits does not take the line back']);
  timers.shift()(); await k.settled();
  is(['[["a","old"],["c","c"]]', JSON.stringify([no]), 0, 'the try by itself fails: no other follows it']);
  k.put({ remove: 'b' }); full = false; save('a', 'newer'); await k.settled();
  is(['[["a","newer"],["c","c"]]', JSON.stringify([no, null]), 0, 'room again: the newest is stored, the removed one is not, the line is taken back']);
}

// ---- 2: the page ----
const free = (p) => new Promise((r) => { const s = net.createServer(); s.once('error', () => r(false)); s.listen(p, '127.0.0.1', () => s.close(() => r(true))); });
let port = 9000 + Math.floor(Math.random() * 400); while (!await free(port) || !await free(port + 1000)) port++;
const origin = `http://127.0.0.1:${port}`, profile = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-kept-'));
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), port, path.join(root, 'web'), path.dirname(path.resolve(wasm)), path.dirname(path.resolve(exe)), '--parent', String(process.pid)], { stdio: 'ignore' });
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', `--remote-debugging-port=${port + 1000}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', '--window-size=1100,720', 'about:blank'], { stdio: 'ignore' });
const end = (code) => { chrome.once('exit', () => { fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 }); process.exit(code); }); server.kill(); chrome.kill(); setTimeout(() => process.exit(code), 5000); };
setTimeout(() => { console.log('FAIL no end after 200 s'); end(1); }, 200000);
let target; for (let i = 0; i < 150 && !target; i++) { await sleep(200); try { target = (await (await fetch(`http://127.0.0.1:${port + 1000}/json`)).json()).find((t) => t.type === 'page'); } catch {} }
if (!target) { console.log('FAIL Chrome has no page'); end(1); await new Promise(() => {}); }
const ws = new WebSocket(target.webSocketDebuggerUrl); await new Promise((r) => { ws.onopen = r; });
let id = 0, lines = []; const waiting = new Map();
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  if (m.id) { waiting.get(m.id)?.(m); waiting.delete(m.id); return; }
  if (m.method === 'Runtime.consoleAPICalled') lines.push(...m.params.args.map((a) => a.value ?? '').join(' ').split('\n'));
  if (m.method === 'Runtime.exceptionThrown') lines.push(`page exception ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`);
};
const send = (method, params = {}) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
const page = async (expression) => { const m = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture: true }); if (m.result?.exceptionDetails) lines.push(`in the page: ${m.result.exceptionDetails.exception?.description}`); return m.result?.result?.value; };
const until = async (what, s) => { for (let i = 0; i < s * 10; i++) { if (await what()) return true; await sleep(100); } return false; };
const run = async () => { lines = []; await send('Page.navigate', { url: `${origin}/browser/index.html?wasm=/files/0/${path.basename(wasm)}&exe=/files/1/${path.basename(exe)}&SW_STRICT=1&SW_CLOCK=16667` }); return until(() => lines.some((l) => /^pisco exit 0/.test(l)), 60); };
// the line's text, if a person sees it: its place in a picture of the page is another one without it. (Not asked of
// document.elementFromPoint: in full screen everything outside the element that fills it is inert, seen and not hit.)
const seen = async () => {
  const box = await page(`(() => { const n = document.getElementById('notice'); if (!n || !n.matches(':popover-open')) return null; const b = n.getBoundingClientRect(); return { x: b.x, y: b.y, width: b.width, height: b.height, text: n.textContent }; })()`);
  if (!box) return '';
  const { text, ...at } = box, picture = async () => (await send('Page.captureScreenshot', { format: 'png', clip: { ...at, scale: 1 } })).result.data;
  const visible = (v) => page(`new Promise((r) => { document.getElementById('notice').style.visibility = '${v}'; requestAnimationFrame(() => requestAnimationFrame(() => r(1))); })`);
  const shown = await picture(); await visible('hidden'); const hidden = await picture(); await visible('');
  return shown === hidden ? 'covered' : text;
};
const no = 'The last save could not be kept: the browser\'s storage is full.';
await send('Runtime.enable'); await send('Page.enable');
await send('Page.navigate', { url: `${origin}/browser/index.html?autostart=0` }); await sleep(500);
const q = await send('Storage.overrideQuotaForOrigin', { origin, quotaSize: 100000 }); if (q.error) ok(false, `the quota is not set: ${q.error.message}`);
ok(await run(), 'the app runs to its end with a save refused');
ok(lines.some((l) => /slot\.sav \(300000 bytes\) is not kept: the browser's storage is full/.test(l)) && lines.some((l) => /^storage: saved /.test(l)), 'its save of 300,000 bytes is refused, smaller files are kept');
const first = await seen(); ok(first === no, `the line over the picture: ${first}`);
if (process.env.SHOT) fs.writeFileSync(process.env.SHOT, Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).result.data, 'base64'));
// (full screen asks for a person's click: the mouse's, through DevTools)
await page(`(() => { document.body.classList.remove('text'); const c = document.getElementById('screen'); window.full = new Promise((r) => document.addEventListener('mousedown', () => c.requestFullscreen().then(() => setTimeout(() => r(document.fullscreenElement === c), 300), (e) => r(String(e))), { once: true, capture: true })); })()`);
for (const type of ['mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x: 300, y: 300, button: 'left', clickCount: 1 });
const full = await page('Promise.race([window.full, new Promise((r) => setTimeout(() => r("no click"), 5000))])');
let how = 'in full screen';
if (full !== true) {   // (headless Chrome on macOS refuses it to every page: "not granted")
  how = `in place of full screen, which Chrome refused (${full}), under another element of the top layer, then told of a change of full screen`;
  await page(`(() => { const o = document.createElement('div'); o.id = 'over'; o.popover = 'manual'; o.style = 'inset:0;width:100vw;height:100vh;margin:0;border:0;padding:0;background:#024'; document.body.append(o); o.showPopover(); })()`);
  ok(await seen() === 'covered', 'an element that enters the top layer later lies over the line');
  await page('document.dispatchEvent(new Event("fullscreenchange"))');
}
const inFull = await seen(); ok(inFull === no, `${how}: the line over it: ${inFull}`);
if (process.env.SHOT) fs.writeFileSync(process.env.SHOT.replace(/\.png$/, '-full.png'), Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).result.data, 'base64'));
await page('document.fullscreenElement ? document.exitFullscreen() : document.getElementById("over")?.remove()');
await send('Storage.overrideQuotaForOrigin', { origin }); const t = Date.now();
ok(await until(async () => await seen() === '', 30), `with room again the line goes by itself (after ${((Date.now() - t) / 1000).toFixed(0)} s)`);
ok(lines.some((l) => /^storage: saved .*slot\.sav \(300000 bytes\)/.test(l)), 'and the save is stored');
ok(await run() && await seen() === '', 'the next run ends with no line');
const got = lines.filter((l) => l.startsWith('folders: ')).map((l) => l.replace(/\r$/, '')).join('\n'), want = fs.readFileSync(second, 'utf8').trim();
if (!ok(got === want, 'it finds what the first run wrote, the save of 300,000 bytes whole')) console.log(got);
const bad = lines.find((l) => /^page exception|^in the page/.test(l)); if (bad) ok(false, bad);
if (!failed) console.log(`a save with no room in the browser: said over the picture, ${full === true ? 'in full screen too' : 'and over what enters the top layer after it (Chrome refused full screen here)'}; stored by itself when there is room; the next run finds it`);
end(failed ? 1 : 0);
