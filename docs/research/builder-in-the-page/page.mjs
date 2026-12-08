// SPDX-License-Identifier: GPL-2.0-or-later
// The experiment's page (page.html): the steps of `pisco build` after the extraction, in a tab, each timed.
// Every result goes to the console as one line `X0 <json>` (drive.mjs collects them) and to the page.
import { WASI, File, OpenFile, ConsoleStdout, PreopenDirectory } from '/files/1/@bjorn3/browser_wasi_shim/dist/index.js';

const q = new URLSearchParams(location.search);
const B = '/files/0/';
const logEl = document.getElementById('log');
const say = (s) => { logEl.textContent += s + '\n'; };
const report = (o) => { console.log('X0 ' + JSON.stringify(o)); say(JSON.stringify(o)); };
const get = async (p) => new Uint8Array(await (await fetch(B + p)).arrayBuffer());
const sec = (t) => +((performance.now() - t) / 1000).toFixed(2);
const sha256 = async (b) => [...new Uint8Array(await crypto.subtle.digest('SHA-256', b))].map((x) => x.toString(16).padStart(2, '0')).join('');

const steps = (q.get('steps') || 'extract,lift,compile,link,opfs').split(',');
const jobs = +(q.get('jobs') || navigator.hardwareConcurrency);
const m = await (await fetch(B + 'manifest.json')).json();
report({ event: 'start', ua: navigator.userAgent, cores: navigator.hardwareConcurrency, jobs, steps, isolated: crossOriginIsolated });

// OPFS: what is kept between visits (objects by the sha256 of their source and flags, the app's module)
const opfs = await navigator.storage.getDirectory();
if (q.get('clear')) { for await (const k of opfs.keys()) await opfs.removeEntry(k, { recursive: true }); }
const kept = await opfs.getDirectoryHandle('x0', { create: true });
const opfsRead = async (name) => { try { return new Uint8Array(await (await (await kept.getFileHandle(name)).getFile()).arrayBuffer()); } catch { return null; } };
const opfsWrite = async (name, bytes) => { const w = await (await kept.getFileHandle(name, { create: true })).createWritable(); await w.write(bytes); await w.close(); };

// 0. extract (when the bundle has an installer): innoextract built for wasm32-wasip1 (build-extractors.sh), on the same
// WASI of files in memory; the program the lift reads is then the one it took out
let extracted = null;
if (steps.includes('extract') && m.installer) {
  const t0 = performance.now();
  const [wasm, setup] = await Promise.all([get('extract/innoextract.wasm'), get('extract/' + encodeURIComponent(m.installer))]);
  const tFetch = sec(t0);
  const mod = await WebAssembly.compile(wasm);
  const dir = new PreopenDirectory('.', new Map([[m.installer, new File(setup)]]));
  const err = [];
  const wasi = new WASI(['innoextract', '--extract', '--silent', '--output-dir', 'out', m.installer], [], [new OpenFile(new File([])), ConsoleStdout.lineBuffered(() => {}), ConsoleStdout.lineBuffered((l) => err.push(l)), dir]);
  const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.wasiImport });
  const t1 = performance.now();
  let code; try { code = wasi.start(inst); } catch (e) { code = String(e); }
  const tRun = sec(t1);
  const files = []; const walk = (d, p) => { for (const [n, f] of d.contents) { if (f.contents) walk(f, p + n + '/'); else files.push([p + n, f.data]); } };
  const out = dir.dir.contents.get('out'); if (out) walk(out, '');
  extracted = files.find(([p]) => p.toLowerCase().endsWith('/' + m.exe.toLowerCase()))?.[1];
  report({ event: 'extract', code, fetch_s: tFetch, run_s: tRun, files: files.length, bytes: files.reduce((n, [, d]) => n + d.length, 0), exe_sha256: extracted && await sha256(extracted), log: err.slice(0, 3) });
}

// 1. lift: lifter.wasm on a WASI of files in memory (browser_wasi_shim), the person's program in its folder
let pieces = null;
if (steps.includes('lift')) {
  const t0 = performance.now();
  const [wasm, exe] = await Promise.all([get('lifter.wasm'), extracted ?? get('app/' + encodeURIComponent(m.exe))]);
  const tFetch = sec(t0);
  const t1 = performance.now();
  const mod = await WebAssembly.compile(wasm);
  const tCompile = sec(t1);
  const dir = new PreopenDirectory('.', new Map([[m.exe, new File(exe)]]));
  const out = []; const err = [];
  const wasi = new WASI(['lifter', ...m.lifter], [], [new OpenFile(new File([])), ConsoleStdout.lineBuffered((l) => out.push(l)), ConsoleStdout.lineBuffered((l) => err.push(l)), dir]);
  const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.wasiImport });
  const t2 = performance.now();
  const code = wasi.start(inst);
  const tRun = sec(t2);
  pieces = [];
  for (const [name, f] of dir.dir.contents) if (/^app.*\.c$/.test(name)) pieces.push({ name, src: f.data });
  pieces.sort((a, b) => (a.name < b.name ? -1 : 1));
  const shas = {}; for (const p of pieces) shas[p.name] = await sha256(p.src);
  report({ event: 'lift', code, fetch_s: tFetch, compile_s: tCompile, run_s: tRun, pieces: pieces.length, bytes: pieces.reduce((n, p) => n + p.src.length, 0), sha256: shas, log: err.slice(0, 3) });
}

// 2. compile: each piece with clang (YoWASP's, in a module worker each), the largest first, `jobs` at once
const objects = {};
if (steps.includes('compile')) {
  if (!pieces) throw new Error('compile needs lift');
  const only = q.get('only')?.split(',');
  let todo = pieces.filter((p) => !only || only.includes(p.name)).sort((a, b) => b.src.length - a.src.length);
  const inc = {}; for (const f of m.inc) { let d = inc; const parts = f.split('/'); for (const x of parts.slice(0, -1)) d = d[x] ??= {}; d[parts.at(-1)] = await get(f); }
  const flagsKey = await sha256(new TextEncoder().encode(m.cflags.join(' ')));
  let skipped = 0;
  if (q.get('resume')) {
    const left = [];
    for (const p of todo) { p.key = await sha256(new Uint8Array([...new TextEncoder().encode(flagsKey), ...p.src])); const o = await opfsRead(p.key + '.o'); if (o) { objects[p.name] = o; skipped++; } else left.push(p); }
    todo = left;
  }
  report({ event: 'compile-start', pieces: todo.length, kept_in_opfs: skipped });
  const t0 = performance.now(); let maxReady = 0; const times = {};
  const worker = (i) => new Promise((resolve, reject) => {
    const w = new Worker(new URL('compile-worker.mjs', import.meta.url), { type: 'module' });
    const tw = performance.now();
    w.onerror = (e) => reject(new Error(e.message));
    w.onmessage = async ({ data }) => {
      if (data.ready) { maxReady = Math.max(maxReady, sec(tw)); report({ event: 'worker-ready', worker: i, s: sec(tw) }); }
      else if (data.error) { reject(new Error(data.name + ': ' + data.error)); return; }
      else {
        objects[data.name] = data.obj; times[data.name] = data.s;
        report({ event: 'piece', worker: i, name: data.name, bytes: data.bytes, s: data.s, obj: data.obj.length, at_s: sec(t0) });
        const p = pieces.find((x) => x.name === data.name);
        if (p.key) await opfsWrite(p.key + '.o', data.obj);
      }
      const p = todo.shift();
      if (p) w.postMessage({ name: p.name, src: p.src, inc, cflags: m.cflags });
      else { w.terminate(); resolve(); }
    };
  });
  await Promise.all(Array.from({ length: Math.min(jobs, todo.length) }, (_, i) => worker(i)));
  report({ event: 'compile', jobs, wall_s: sec(t0), slowest_worker_start_s: maxReady, cpu_s: +Object.values(times).reduce((a, b) => a + b, 0).toFixed(1) });
}

// 3. link: wasm-ld (YoWASP's) with the lifted objects, the base's runtime compiled ahead and wasi-libc
if (steps.includes('link')) {
  const which = q.get('objects') || (Object.keys(objects).length ? 'page' : 'native');
  const t0 = performance.now();
  const files = { lib: {}, rt: {}, obj: {} };
  for (const f of m.lib) files.lib[f] = await get('lib/' + f);
  for (const f of m.rt) files.rt[f] = await get('rt/' + f);
  const names = which === 'page' ? Object.keys(objects).sort().map((n) => n + '.o') : m.native;
  for (const n of names) files.obj[n] = which === 'page' ? objects[n.slice(0, -2)] : await get('native/' + n);
  const tFetch = sec(t0);
  const { runLLVM } = await import('/files/1/@yowasp/clang/gen/bundle.js');
  const t1 = performance.now();
  await runLLVM(null, {}, { fetchProgress: () => {} });   // the toolchain's files, fetched and compiled
  const tReady = sec(t1);
  const t2 = performance.now();
  const args = ['wasm-ld', ...m.link.before, ...names.map((n) => 'obj/' + n), ...m.rt.map((n) => 'rt/' + n), ...m.link.after, '-o', 'app.wasm'];
  const err = [];
  let out;
  try { out = await runLLVM(args, files, { stderr: (b) => b && err.push(new TextDecoder().decode(b)), stdout: () => {} }); }
  catch (e) { report({ event: 'link', error: String(e), stderr: err.join('').slice(0, 2000) }); throw e; }
  const app = out['app.wasm'];
  report({ event: 'link', objects: which, fetch_s: tFetch, toolchain_ready_s: tReady, link_s: sec(t2), bytes: app.length, sha256: await sha256(app) });
  if (steps.includes('opfs')) {
    const t3 = performance.now(); await opfsWrite('app.wasm', app);
    const est = await navigator.storage.estimate();
    report({ event: 'opfs', write_s: sec(t3), usage: est.usage, quota: est.quota, persisted: await navigator.storage.persisted() });
  }
  window.x0App = app;
}
// what the tab holds (Chrome measures it after a collection; it may take some seconds)
if (q.get('mem') && performance.measureUserAgentSpecificMemory) {
  const r = await performance.measureUserAgentSpecificMemory();
  report({ event: 'memory', bytes: r.bytes });
}
report({ event: 'done' });
