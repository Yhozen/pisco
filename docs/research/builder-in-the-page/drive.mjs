// SPDX-License-Identifier: GPL-2.0-or-later
// drive.mjs <bundle dir> <node_modules dir> <query> [--close-after <pieces>]: page.html in headless Chrome, its `X0`
// lines printed as they come, and the peak memory of Chrome's processes (VmRSS from /proc, sampled every 200 ms):
// the renderer that holds the page and its workers, and all of Chrome's processes together.
// --close-after n: the page is closed when n pieces are compiled and opened again (the same profile, so the same OPFS):
// with resume=1 in the query, what was kept is not compiled again.
// Environment: CHROME (default google-chrome), SAVE=<file> (the module the page linked, written there), PROFILE (a profile folder kept between runs; default a new one), PORT.
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
const here = path.dirname(new URL(import.meta.url).pathname), root = path.resolve(here, '../../..');
const argv = process.argv.slice(2); const ci = argv.indexOf('--close-after'); const closeAfter = ci >= 0 ? +argv.splice(ci, 2)[1] : 0;
const [bundle, modules, query = ''] = argv;
const port = +(process.env.PORT || 7600 + Math.floor(Math.random() * 300)), dbg = port + 1000;
const profile = process.env.PROFILE || fs.mkdtempSync(path.join(os.tmpdir(), 'x0-chrome-'));
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), port, here, path.resolve(bundle), path.resolve(modules)], { stdio: ['ignore', 'ignore', 'inherit'] });
const chrome = spawn(process.env.CHROME || 'google-chrome', ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run',
  '--no-sandbox', '--disable-dev-shm-usage', 'about:blank'], { stdio: 'ignore' });
const stop = (code) => { try { chrome.kill('SIGKILL'); } catch {} try { server.kill(); } catch {} process.exit(code); };

// memory: every process of this Chrome (its profile in the command line), the renderer apart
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
  if (i > 100) { console.error('drive: no Chrome'); stop(1); }
  await new Promise((r) => setTimeout(r, 200));
}
await new Promise((r) => ws.addEventListener('open', r));
const url = `http://127.0.0.1:${port}/page.html?${query}`;
let pieces = 0, closed = false, t0 = Date.now();
ws.addEventListener('message', async (ev) => {
  const msg = JSON.parse(ev.data);
  if (msg.id && waiting.has(msg.id)) { waiting.get(msg.id)(msg.result); waiting.delete(msg.id); return; }
  if (msg.method === 'Runtime.exceptionThrown') { console.log('X0 ' + JSON.stringify({ event: 'exception', text: msg.params.exceptionDetails.exception?.description || msg.params.exceptionDetails.text })); stop(1); }
  if (msg.method !== 'Runtime.consoleAPICalled') return;
  const text = msg.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
  if (!text.startsWith('X0 ')) return;
  const o = JSON.parse(text.slice(3));
  console.log('X0 ' + JSON.stringify({ ...o, t_s: (Date.now() - t0) / 1000 }));
  if (o.event === 'piece' && ++pieces === closeAfter && !closed) {
    closed = true;
    console.log('X0 ' + JSON.stringify({ event: 'closed', pieces, peak_renderer_mib: Math.round(peak.renderer / 2 ** 20) }));
    await send('Page.navigate', { url: 'about:blank' });      // the page and its workers end, as when the tab closes
    await new Promise((r) => setTimeout(r, 2000));
    t0 = Date.now(); await send('Page.navigate', { url: url.replace(/([?&])clear=1&?/, '$1') });
  }
  if (o.event === 'done') {
    if (process.env.SAVE) {   // the module the page linked, written here (to compare it, or run it)
      const r = await send('Runtime.evaluate', { expression: `(() => { const a = window.x0App; if (!a) return ''; let s = ''; for (let i = 0; i < a.length; i += 32768) s += String.fromCharCode(...a.subarray(i, i + 32768)); return btoa(s); })()`, returnByValue: true });
      if (r.result.value) fs.writeFileSync(process.env.SAVE, Buffer.from(r.result.value, 'base64'));
    }
    console.log('X0 ' + JSON.stringify({ event: 'peak', renderer_mib: Math.round(peak.renderer / 2 ** 20), chrome_mib: Math.round(peak.all / 2 ** 20) }));
    clearInterval(sample); stop(0);
  }
});
await send('Runtime.enable'); await send('Page.enable');
await send('Page.navigate', { url });
setTimeout(() => { console.error('drive: timed out'); stop(1); }, +(process.env.TIMEOUT || 3600) * 1000);
