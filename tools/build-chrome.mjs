// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/build-chrome.mjs <bundle> <app> <input file> [--close-after <pieces>]: an app built by web/builder/ in
// headless Chrome (docs/folded.md#bp2-builder-in-a-page). tools/serve.mjs serves the bundle tools/builder-bundle.sh
// wrote as its root (/play/<v>/builder.json, /files/sha256/), web/ as /files/0/ and the input's folder as /files/1/;
// the builder's page builds the app from that file: /play/<v>/builder/ when tools/web-export.mjs <bundle> put it
// there (as a release publishes it), else web/builder/index.html. Its events are printed as they come
// (`BUILD <json>`), with the seconds since the page was opened, then the peak memory of Chrome's processes (VmRSS
// from /proc every 200 ms: the renderer that holds the page and its workers, and all of them together).
// --close-after n: when n pieces are compiled the page is closed (its workers end), then opened again with the same
// profile: the build goes on from what OPFS kept.
// PLAY=1: once built, the player plays it from OPFS (/play/<v>/?app=<app>&from=opfs&autostart=1, which tools/web-export.mjs
// <bundle> puts there), its lines printed as `PLAY <line>` until `pisco exit <n>`.
// OUT=<dir>: the image kept in OPFS is copied there (index.json, drive.json, blobs/sha256/: the manifest, the config
// and the module). Environment: CHROME (default google-chrome), PROFILE (a profile folder; default a new one),
// JOBS (compilers), TIMEOUT (s, default 1800).
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const argv = process.argv.slice(2); const ci = argv.indexOf('--close-after'); const closeAfter = ci >= 0 ? +argv.splice(ci, 2)[1] : 0;
const [bundle, app, input] = argv;
if (!bundle || !app || !input) { console.error('usage: node tools/build-chrome.mjs <bundle> <app> <input file> [--close-after <pieces>]'); process.exit(2); }
const version = fs.readdirSync(path.join(bundle, 'play')).find((v) => fs.existsSync(path.join(bundle, 'play', v, 'builder.json')));
const port = 7600 + Math.floor(Math.random() * 300), dbg = port + 1000;
const profile = process.env.PROFILE || fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-builder-chrome-'));
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), port, path.resolve(bundle), path.join(root, 'web'), path.dirname(path.resolve(input))], { stdio: ['ignore', 'ignore', 'inherit'] });
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run',
  '--no-sandbox', '--disable-dev-shm-usage', '--autoplay-policy=no-user-gesture-required', 'about:blank'], { stdio: 'ignore' });
const stop = (code) => { try { chrome.kill('SIGKILL'); } catch {} try { server.kill(); } catch {} if (!process.env.PROFILE) try { fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 }); } catch {} process.exit(code); };   // (Chrome's last writes may still land as the profile goes)

const peak = { renderer: 0, all: 0 };
const rss = (pid) => { try { return +/VmRSS:\s+(\d+)/.exec(fs.readFileSync(`/proc/${pid}/status`, 'utf8'))[1] * 1024; } catch { return 0; } };
const sample = setInterval(() => {
  let all = 0, ren = 0;
  for (const pid of fs.readdirSync('/proc').filter((p) => /^\d+$/.test(p))) {
    let cmd; try { cmd = fs.readFileSync(`/proc/${pid}/cmdline`, 'utf8'); } catch { continue; }
    if (!cmd.includes(profile)) continue;
    const r = rss(pid); all += r; if (cmd.includes('--type=renderer')) ren = Math.max(ren, r);
  }
  peak.all = Math.max(peak.all, all); peak.renderer = Math.max(peak.renderer, ren);
}, 200);

let ws, id = 0; const waiting = new Map();
const send = (method, params = {}) => new Promise((res) => { const i = ++id; waiting.set(i, res); ws.send(JSON.stringify({ id: i, method, params })); });
for (let i = 0; ; i++) {
  try { const t = (await (await fetch(`http://127.0.0.1:${dbg}/json`)).json()).find((x) => x.type === 'page'); if (t) { ws = new WebSocket(t.webSocketDebuggerUrl); break; } } catch {}
  if (i > 100) { console.error('build-chrome: no Chrome'); stop(1); }
  await new Promise((r) => setTimeout(r, 200));
}
await new Promise((r) => ws.addEventListener('open', r));
// the builder's page as a release publishes it (tools/web-export.mjs <bundle>: /play/<v>/builder/, reading ../builder.json),
// or web/builder/ from the checkout when the bundle has no page beside it
const exported = fs.existsSync(path.join(bundle, 'play', version, 'builder/index.html'));
const url = `http://127.0.0.1:${port}${exported ? `/play/${version}/builder/index.html` : '/files/0/builder/index.html'}?` + new URLSearchParams({ ...(exported ? {} : { bundle: `/play/${version}/builder.json` }), app, input: `/files/1/${encodeURIComponent(path.basename(input))}`, auto: '1', ...(process.env.JOBS ? { jobs: process.env.JOBS } : {}) });
let closed = false, playing = false, t0 = Date.now(), base = null;
const evaluate = async (expression) => (await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true })).result;
ws.addEventListener('message', async (ev) => {
  const msg = JSON.parse(ev.data);
  if (msg.id && waiting.has(msg.id)) { waiting.get(msg.id)(msg.result); waiting.delete(msg.id); return; }
  if (msg.method === 'Runtime.exceptionThrown') { console.log('BUILD ' + JSON.stringify({ event: 'exception', text: msg.params.exceptionDetails.exception?.description || msg.params.exceptionDetails.text })); stop(1); }
  if (msg.method !== 'Runtime.consoleAPICalled') return;
  const text = msg.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
  if (playing) { console.log('PLAY ' + text); const x = /^pisco exit (\d+)/.exec(text); if (x) stop(+x[1] === 0 ? 0 : 1); return; }   // (the player's last line)
  if (!text.startsWith('BUILD ')) return;
  const e = JSON.parse(text.slice(6));
  if (e.event !== 'log' || !e.stderr) console.log('BUILD ' + JSON.stringify({ ...e, at: (Date.now() - t0) / 1000 }));
  if (e.event === 'progress' && e.step === 'compile') {
    if (base === null) base = e.done;
    if (closeAfter && !closed && e.done - base >= closeAfter) {
      closed = true;
      console.log('BUILD ' + JSON.stringify({ event: 'closed', pieces: e.done - base, peak_renderer_mib: Math.round(peak.renderer / 2 ** 20) }));
      await send('Page.navigate', { url: 'about:blank' });     // the page and its workers end, as when the tab closes
      await new Promise((r) => setTimeout(r, 2000));
      t0 = Date.now(); base = null; await send('Page.navigate', { url });
    }
  }
  if (e.event === 'job') {
    clearInterval(sample);
    console.log('BUILD ' + JSON.stringify({ event: 'peak', renderer_mib: Math.round(peak.renderer / 2 ** 20), chrome_mib: Math.round(peak.all / 2 ** 20) }));
    if (e.state === 'done' && process.env.OUT) {
      const get = async (p) => { const r = await evaluate(`builderFile(${JSON.stringify(p)})`); if (typeof r.value !== 'string') throw new Error(`${p}: ${JSON.stringify(r)}`); return Buffer.from(r.value, 'base64'); };
      const at = `images/${app}/${version}`, out = process.env.OUT;
      const index = await get(`${at}/index.json`), digest = JSON.parse(index).manifests[0].digest.slice(7), manifest = await get(`${at}/blobs/sha256/${digest}`);
      const m = JSON.parse(manifest), blobs = [m.config.digest, ...m.layers.filter((l) => /wasm$/.test(l.mediaType)).map((l) => l.digest)];
      fs.mkdirSync(path.join(out, 'blobs/sha256'), { recursive: true });
      fs.writeFileSync(path.join(out, 'index.json'), index); fs.writeFileSync(path.join(out, 'blobs/sha256', digest), manifest);
      fs.writeFileSync(path.join(out, 'drive.json'), await get(`${at}/drive.json`));
      for (const d of blobs) fs.writeFileSync(path.join(out, 'blobs/sha256', d.slice(7)), await get(`${at}/blobs/sha256/${d.slice(7)}`));
    }
    if (e.state === 'done' && process.env.PLAY) { playing = true; await send('Page.navigate', { url: `http://127.0.0.1:${port}/play/${version}/?app=${encodeURIComponent(app)}&from=opfs&autostart=1&SW_CLOCK=16667` }); return; }
    stop(e.state === 'done' ? 0 : 1);
  }
});
await send('Runtime.enable'); await send('Page.enable');
await send('Page.navigate', { url });
setTimeout(() => { console.error('build-chrome: timed out'); stop(1); }, +(process.env.TIMEOUT || 1800) * 1000);
