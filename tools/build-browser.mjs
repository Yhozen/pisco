// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/build-browser.mjs <firefox|webkit|chromium> <bundle> <app> <input file>: what the builder in a page needs
// (docs/building-in-the-page.md#results), asked of another browser through Playwright, then the app built there by
// web/builder/ as tools/build-chrome.mjs builds it in Chrome. The bundle is tools/builder-bundle.sh's with
// tools/web-export.mjs's pages (/play/<v>/builder/), served by tools/serve.mjs, the input's folder as /files/1/.
// Prints `PROBE <json>` (cross-origin isolation, OPFS's createWritable and move, a module worker that writes, moves
// and reads a file and takes a Web Lock, and the store's check, TabBuild.ts's canBuildHere), the build's events
// (`BUILD <json>`), then `BUILT <json>`: its state, seconds, and the peak memory of the browser's processes (VmRSS:
// the largest one, and all; read from /proc, so 0 where there is none, as on macOS). PLAY=1: then the player
// plays it from OPFS (`PLAY <line>`, `PLAYED <exit>`).
// PROBE_ONLY=1: the probe alone. TIMEOUT (s, default 1800).
// Playwright is not a dependency of the repository: PLAYWRIGHT names its package folder, else npx's cache is searched
// (`npx playwright install firefox webkit` puts the browsers in the user's cache and fills it).
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path';
const W = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const npxDir = path.join(process.env.HOME, '.npm/_npx');
const npx = process.env.PLAYWRIGHT || (fs.existsSync(npxDir) ? fs.readdirSync(npxDir) : []).map((d) => path.join(npxDir, d, 'node_modules/playwright')).find((d) => fs.existsSync(d));
if (!npx) { console.error('build-browser: no Playwright (PLAYWRIGHT=<its package folder>, or npx playwright install firefox webkit)'); process.exit(2); }
const pw = await import(`${npx}/index.mjs`);
const [kind, bundle, app, input] = process.argv.slice(2);
if (!kind || !bundle || !app || !input) { console.error('usage: node tools/build-browser.mjs <firefox|webkit|chromium> <bundle> <app> <input file>'); process.exit(2); }
const version = fs.readdirSync(path.join(bundle, 'play')).find((v) => fs.existsSync(path.join(bundle, 'play', v, 'builder.json')));
const port = 7600 + Math.floor(Math.random() * 300);
const server = spawn(process.execPath, [path.join(W, 'tools/serve.mjs'), port, path.resolve(bundle), path.join(W, 'web'), path.dirname(path.resolve(input))], { stdio: ['ignore', 'ignore', 'inherit'] });
await new Promise((r) => setTimeout(r, 800));
// the browser's processes: those started from Playwright's copy of it after this point
const pids = () => fs.readdirSync('/proc').filter((p) => /^\d+$/.test(p)).map(Number);
const before = new Set(pids());
let browser;
try { browser = await pw[kind].launch({ headless: true }); } catch (e) { console.log('LAUNCH ' + JSON.stringify(String(e.message).split('\n').slice(0, 16).join('\n'))); server.kill(); process.exit(1); }
const exe = path.dirname(pw[kind].executablePath());
const peak = { one: 0, all: 0 };
const rss = (pid) => { try { return +/VmRSS:\s+(\d+)/.exec(fs.readFileSync(`/proc/${pid}/status`, 'utf8'))[1] * 1024; } catch { return 0; } };
const cmd = (pid) => { try { return fs.readFileSync(`/proc/${pid}/cmdline`, 'utf8'); } catch { return ''; } };
const sample = setInterval(() => {
  let all = 0, one = 0;
  for (const p of pids()) if (!before.has(p) && cmd(p).startsWith(exe)) { const r = rss(p); all += r; one = Math.max(one, r); }
  peak.all = Math.max(peak.all, all); peak.one = Math.max(peak.one, one);
}, 300);
// whatever happens below, the browser (and its profile, which Playwright removes) and the server end
let status = 1;
try {
const page = await (await browser.newContext()).newPage();
const t0 = Date.now(); let done;
const finished = new Promise((r) => { done = r; });
let playing = false;
page.on('console', (m) => {
  const text = m.text();
  if (playing) { console.log('PLAY ' + text); const x = /^pisco exit (\d+)/.exec(text); if (x) done(+x[1]); return; }
  if (!text.startsWith('BUILD ')) { if (/error|fail/i.test(text)) console.log('CONSOLE ' + text); return; }
  const e = JSON.parse(text.slice(6));
  if (e.event === 'progress') return;
  if (e.event !== 'log' || !e.stderr) console.log('BUILD ' + JSON.stringify({ ...e, at: (Date.now() - t0) / 1000 }));
  if (e.event === 'job') done(e.state);
});
page.on('pageerror', (e) => { console.log('PAGEERROR ' + e.message); });
const base = `http://127.0.0.1:${port}/play/${version}/builder/index.html`;
await page.goto(base + '?app=none');
const probe = await page.evaluate(async () => {
  const r = { ua: navigator.userAgent, crossOriginIsolated, SharedArrayBuffer: typeof SharedArrayBuffer !== 'undefined', getDirectory: !!navigator.storage?.getDirectory,
    createWritable: typeof FileSystemFileHandle !== 'undefined' && 'createWritable' in FileSystemFileHandle.prototype,
    move: typeof FileSystemFileHandle !== 'undefined' && 'move' in FileSystemFileHandle.prototype, locks: !!navigator.locks, deviceMemory: navigator.deviceMemory ?? null, cores: navigator.hardwareConcurrency };
  // a module worker that writes, moves and reads a file in OPFS, and takes a lock
  const src = `self.onmessage = async () => { const o = {}; try { const d = await navigator.storage.getDirectory(); const h = await d.getFileHandle('probe.writing~', { create: true });
    const w = await h.createWritable(); await w.write(new Uint8Array([1,2,3])); await w.close(); o.workerWrite = true;
    try { await h.move('probe'); o.workerMove = true; } catch (e) { o.workerMove = String(e); }
    o.read = (await (await d.getFileHandle(o.workerMove === true ? 'probe' : 'probe.writing~')).getFile()).size;
    o.workerLocks = !!navigator.locks; if (navigator.locks) await navigator.locks.request('probe', async () => { o.lock = true; });
    await d.removeEntry(o.workerMove === true ? 'probe' : 'probe.writing~'); } catch (e) { o.error = String(e); } postMessage(o); };`;
  try {
    const w = new Worker(URL.createObjectURL(new Blob([src + '\nexport {};'], { type: 'text/javascript' })), { type: 'module' });
    r.worker = await new Promise((res) => { w.onmessage = (e) => res(e.data); w.onerror = (e) => res({ error: e.message }); w.postMessage(0); setTimeout(() => res({ error: 'timeout' }), 10000); });
  } catch (e) { r.worker = { error: String(e) }; }
  // the store's check (cloud/packages/local/src/TabBuild.ts, canBuildHere and isPhone)
  r.isPhone = matchMedia('(pointer: coarse)').matches && matchMedia('(max-width: 48rem)').matches;
  r.canBuild = crossOriginIsolated === true && 'Worker' in globalThis && 'storage' in navigator && 'getDirectory' in navigator.storage && 'FileSystemFileHandle' in globalThis
    && 'createWritable' in FileSystemFileHandle.prototype && 'move' in FileSystemFileHandle.prototype && !r.isPhone;
  return r;
});
console.log('PROBE ' + JSON.stringify(probe));
if (process.env.PROBE_ONLY) status = 0; else {
const t1 = Date.now();
await page.goto(base + '?' + new URLSearchParams({ app, input: `/files/1/${encodeURIComponent(path.basename(input))}`, auto: '1' }));
const timer = setTimeout(() => done('timeout'), +(process.env.TIMEOUT || 1800) * 1000);
const state = await finished;
console.log('BUILT ' + JSON.stringify({ state, seconds: (Date.now() - t1) / 1000, peak_one_mib: Math.round(peak.one / 2 ** 20), peak_all_mib: Math.round(peak.all / 2 ** 20) }));
if (state === 'done' && process.env.PLAY) {
  playing = true;
  let ended; const end = new Promise((r) => { ended = r; }); done = ended;
  await page.goto(`http://127.0.0.1:${port}/play/${version}/?app=${encodeURIComponent(app)}&from=opfs&autostart=1&SW_CLOCK=16667`);
  const code = await Promise.race([end, new Promise((r) => setTimeout(() => r('timeout'), 120000))]);
  console.log('PLAYED ' + code);
}
clearTimeout(timer);
status = state === 'done' ? 0 : 1;
}
} catch (e) { console.log('FAILED ' + e.message); } finally {
  clearInterval(sample);
  await browser.close().catch(() => {});
  server.kill();
}
process.exit(status);
