// SPDX-License-Identifier: GPL-2.0-or-later
// A build of an app wholly in a browser tab (docs/folded.md#bp2-builder-in-a-page): `pisco page <phase>` (pisco.wasm)
// over the kit and pisco's cache held in memory (wasi.mjs), each phase's jobs run here: the lifter (lifter.wasm) on
// the same files, clang and wasm-ld on the compilers (compile.mjs), the cache kept in OPFS as it grows (opfs.mjs),
// and the image kept as a web server serves it (drive.mjs). What it does is said as pisco's own events
// (docs/spec/local.md#events), which the store's BuildSteps and BuildProgress draw:
//   start, then the steps compiler (the bundle's parts, fetched or kept), check, unpack, read, compile (the lifted
//   C, in pieces: `done` of `of`, those kept counted as done), system (the runtime), pack (linked, and the image
//   kept); `step-done` with `cached` when nothing was done again; `log` (what pisco says, and a tool's output, with
//   `stderr`); `built`, then `done`; or `error` (the step it was in ends `failed`), or on a stop `cancelled`; and
//   last `job` with the build's state (done, failed, cancelled).
// A module worker in a page: one per build, started with { start: { app, bundle, inputs, id } } and posting each
// event. In Node (tests/pagebuild.mjs) `build` is called with node.mjs's stand-ins for OPFS and the workers.
import { tree, put, lookup, mkdirs, walk, untar, run, own, Directory } from './wasi.mjs';
import { Store, Mirror } from './opfs.mjs';
import { Pool, compilers } from './compile.mjs';
import { keepImage } from './drive.mjs';
import { sha256 } from '../sha256.mjs';

// Where things are for pisco.wasm and the compilers: the kit at /pisco, the build's files at /pisco-build, the
// sysroot as wasi-sdk has it at /wasi-sdk. Every path in pisco's cache keys and in the image's config is one of these,
// the same in every tab
const KIT = '/pisco', B = '/pisco-build', SDK = '/wasi-sdk', SYSROOT = `${SDK}/share/wasi-sysroot`;
const utf8 = new TextDecoder();
export class Stopped extends Error { constructor() { super('the build was stopped'); this.name = 'Stopped'; } }

// The bundle's parts by name (builder.json: docs/building-in-the-page.md#the-bundle), as its compiler is: clang-wasm
// (BP4: one module, clang and lld from wasi-sdk 34's LLVM) or YoWASP's clang (BP2; builder.json without `compiler`)
const PARTS = {
  'clang-wasm': ['pisco', 'lifter', 'kit', 'sysroot', 'clang'],
  yowasp: ['pisco', 'lifter', 'kit', 'sysroot', 'clang.js', 'clang.core', 'clang.core2', 'clang.core3', 'clang.core4', 'clang.resources'] };

// o: { app, inputs: { <id>: Uint8Array }, bundle: { json, get(sha256, onBytes) -> Uint8Array }, root (the origin's
// OPFS directory), emit(event), spawn() (a compiler: compile.mjs), jobs (compilers; default compilers()), id (the
// job's), stopAfter (tests: stop when that many pieces are compiled and kept), signal (an AbortSignal: stop) }
// -> { manifest, image, seconds }
export async function build(o) {
  const t0 = performance.now(), secs = (t) => Math.round((performance.now() - t) / 100) / 10;
  const emit = (e) => o.emit({ ...e, t: Math.round(performance.now() - t0) / 1000 });
  const id = o.id || `${o.app}-${Date.now().toString(36)}`;
  const json = o.bundle.json, version = json.pisco, compiler = json.compiler || 'yowasp';
  if (!PARTS[compiler]) throw new Error(`builder.json: compiler ${compiler}: not one this builder runs`);
  emit({ event: 'start', command: 'build', what: o.app, pisco: version });
  const store = await Store.open(o.root);
  const job = { id, app: o.app, pisco: version, state: 'running', started: new Date().toISOString(), inputs: {} };
  await store.writeJson(`jobs/${id}.json`, job);
  // (a stop asked is written down: if the tab closes before the build ends, the next one says it was cancelled)
  o.signal?.addEventListener('abort', () => { job.stop = true; store.writeJson(`jobs/${id}.json`, job).catch(() => {}); });
  let open = null, pool = null;
  const step = (s, extra = {}) => { emit({ event: 'step', step: s, text: TEXT[s], ...extra }); open = { s, t: performance.now() }; };
  const stepDone = (extra = {}) => { if (open) emit({ event: 'step-done', step: open.s, seconds: secs(open.t), ...extra }); open = null; };
  const stop = () => { if (o.signal?.aborted) throw new Stopped(); };
  try {
    // what closed tabs left: files half written, and builds said to be running (one build at a time: none but this)
    const swept = await store.sweep(['cache/.kept.json.writing~']);
    if (swept.left) emit({ event: 'log', text: `${swept.left} files a closed tab was writing are still held by it: left for the next build` });
    for await (const [p, h] of store.walk('jobs')) {
      const j = h && p.endsWith('.json') ? await store.json(`jobs/${p}`).catch(() => null) : null;
      if (j?.state === 'running' && p !== `${id}.json`) await store.writeJson(`jobs/${p}`, { ...j, state: j.stop ? 'cancelled' : 'failed', ...(j.stop ? {} : { error: 'the tab was closed while it built' }) });
    }
    // ---- compiler: the bundle's parts, from OPFS or fetched (and kept) ----
    const parts = {}, missing = [];
    if (json.schema !== 1) throw new Error(`builder.json: schema ${json.schema}, and this builder reads 1`);
    for (const name of PARTS[compiler]) {
      const p = json.parts[name]; if (!p) throw new Error(`builder.json has no ${name}`);
      const b = await store.read(`toolchain/${p.sha256}`);
      if (b && b.length === p.size) parts[name] = b; else missing.push(name);
    }
    const total = missing.reduce((n, k) => n + json.parts[k].size, 0);
    step('compiler', { total });
    let got = 0;
    for (const name of missing) {
      const p = json.parts[name];
      const b = await o.bundle.get(p.sha256, (n) => { got += n; emit({ event: 'progress', step: 'compiler', bytes: got, total }); });
      if (b.length !== p.size || sha256(b) !== p.sha256) throw new Error(`${name}: what was fetched is not ${p.sha256}`);
      await store.write(`toolchain/${p.sha256}`, b); parts[name] = b; stop();
    }
    const [pisco, lifter, ...clang] = await Promise.all(['pisco', 'lifter', ...(compiler === 'yowasp' ? ['clang.core', 'clang.core2', 'clang.core3', 'clang.core4'] : ['clang'])].map((k) => WebAssembly.compile(parts[k])));
    stepDone(missing.length ? {} : { cached: true });

    // the kit and the sysroot in memory; the compilers started (they load clang while pisco prepares)
    const kit = untar(parts.kit, tree()), sdk = untar(parts.sysroot, tree()), fs = tree();
    const builtins = [...walk(sdk)].find(([p]) => p.endsWith('/libclang_rt.builtins.a'))?.[0];
    if (!lookup(kit, `recipes/${o.app}/recipe.toml`)) throw new Error(`${o.app}: the bundle has no recipe of that name`);
    const base = { pisco: { rt: plain(lookup(kit, 'rt')) }, 'wasi-sdk': plain(sdk) };
    pool = new Pool({ spawn: o.spawn, count: o.jobs || compilers(), init: compiler === 'clang-wasm' ? { module: clang[0], base } : {
      js: utf8.decode(parts['clang.js']), resources: parts['clang.resources'], builtins: `wasi-sdk/${builtins}`,
      modules: { 'llvm.core.wasm': clang[0], 'llvm.core2.wasm': clang[1], 'llvm.core3.wasm': clang[2], 'llvm.core4.wasm': clang[3] }, base } });
    const ready = pool.start().then((s) => {
      if (pool.version !== json.clang_version) throw new Error(`clang says "${pool.version}", builder.json "${json.clang_version}"`);
      return s;
    });
    ready.catch(() => {});

    // ---- check: each input by its sha256, kept in OPFS; pisco checks it against the recipe ----
    step('check', { input: Object.keys(o.inputs)[0] });
    const given = {};
    for (const [k, bytes] of Object.entries(o.inputs)) {
      const h = sha256(bytes), at = `inputs/sha256/${h}`;
      if (!(await store.has(at, bytes.length))) await store.write(at, bytes);
      put(fs, at, bytes); given[k] = `${B}/${at}`; job.inputs[k] = h;
    }
    await store.writeJson(`jobs/${id}.json`, job);
    stepDone();
    // pisco's cache from OPFS: what a build before this one kept
    const mirror = new Mirror(store, 'cache', {
      walk: function* () { const c = lookup(fs, 'cache'); if (c) for (const [p, n] of walk(c)) yield [p, n instanceof Directory ? 'dir' : n]; },
      put: (p, b) => put(fs, `cache/${p}`, b), mkdir: (p) => mkdirs(fs, `cache/${p}`) });
    const loaded = await mirror.load();
    if (loaded.files) emit({ event: 'log', text: `kept from an earlier build: ${loaded.files} files of pisco's cache (${(loaded.bytes / 1e6).toFixed(1)} MB)` });
    if (loaded.dropped.length) emit({ event: 'log', text: `not whole in OPFS, done again: ${loaded.dropped.join(', ')}` });
    put(fs, 'request.json', new TextEncoder().encode(JSON.stringify({ root: KIT, recipe: `${KIT}/recipes/${o.app}`, inputs: given, cache: `${B}/cache`,
      out: `${B}/out/${o.app}`, tools: { clang: `${SDK}/bin/clang`, lifter: '/bin/lifter', clang_version: json.clang_version } })));

    const heard = new Set();
    const phase = async (name) => {
      const r = await run(pisco, { args: ['pisco', 'page', name, `${B}/request.json`], preopens: { [KIT]: kit, [B]: fs } });
      const said = utf8.decode(r.stderr).split('\n').filter(Boolean).map((l) => l.replace(/^pisco: /, ''));
      for (const text of said) if (!heard.has(text)) { heard.add(text); emit({ event: 'log', text }); }   // (each phase says again what the ones before it said)
      if (r.code !== 0) throw new Error(said.slice(-3).join('\n') || `pisco page ${name}: exit ${r.code}`);
      await mirror.sync();   // (what pisco did itself: an extraction, a folder moved into place)
      return JSON.parse(utf8.decode(r.stdout).trim().split('\n').pop());
    };
    const done = new Set();
    let pieces = 0;
    // a job's end: its log, its `then` steps, the cache kept
    const finish = async (j) => {
      for (const t of j.then) {
        if (t.rename) { const n = lookup(fs, rel(t.rename[0])); if (!n) throw new Error(`${t.rename[0]}: not written`); remove(fs, rel(t.rename[0])); place(fs, rel(t.rename[1]), n); }
        else if (t.touch) put(fs, rel(t.touch), new Uint8Array(0));
      }
      await mirror.sync();
    };
    const runJobs = async (jobs, expect, progress = []) => {
      const groups = { read: [], compile: [], system: [], pack: [] };
      for (const j of jobs) groups[j.tool === 'lifter' ? 'read' : j.tool === 'clang' && j.argv.includes('-c') ? (j.cwd?.startsWith(`${B}/cache/lift/`) ? 'compile' : 'system') : 'pack'].push(j);
      const cached = (s) => { if (!done.has(s)) { step(s, {}); stepDone({ cached: true }); done.add(s); } };
      // read: the lifter, on the same files, in this worker
      if (!groups.read.length && expect.includes('read')) cached('read');
      for (const j of groups.read) {
        step('read', { program: j.what }); done.add('read');
        const cwd = lookup(fs, rel(j.cwd));
        const r = await run(lifter, { args: ['lifter', ...j.argv.slice(1)], preopens: { [B]: fs, [KIT]: kit, '.': cwd } });
        if (j.log) put(fs, rel(j.log), concat2(r.stdout, r.stderr));
        if (r.code !== 0) throw new Error(`the lifter (${j.what}): exit ${r.code}: ${utf8.decode(r.stderr).trim().split('\n').slice(-3).join('\n')}`);
        await finish(j); stepDone(); stop();
      }
      // compile: the lifted C; system: the runtime and the generated C
      for (const s of ['compile', 'system']) {
        if (!groups[s].length) { if (expect.includes(s)) cached(s); continue; }
        await ready;
        const list = groups[s];
        let of = list.length, n = 0;
        if (s === 'compile') {
          const dir = lookup(fs, rel(list[0].cwd));
          of = [...dir.contents.keys()].filter((x) => x.endsWith('.c')).length; n = of - list.length;
          step('compile', { program: o.app });
        } else {
          // (the objects kept are counted as done, as pisco says natively)
          const p = progress.filter((x) => x.step === 'system');
          if (p.length) { n = p.reduce((k, x) => k + x.done, 0); of = n + list.length; }   // (and the generated C, which pisco counts apart)
          step('system', {});
        }
        done.add(s);
        emit({ event: 'progress', step: s, done: n, of });
        await pool.run(list.map((j) => compileTask(fs, j, compiler)), async (t, a) => {
          if (a.log) emit({ event: 'log', text: a.log.trimEnd(), stderr: true });
          put(fs, rel(t.dest), a.out);
          await finish(t.job);
          emit({ event: 'progress', step: s, done: ++n, of });
          if (s === 'compile' && ++pieces === o.stopAfter) throw new Stopped();
          stop();
        });
        stepDone();
      }
      // pack: the link
      if (groups.pack.length) {
        await ready;
        if (open?.s !== 'pack') step('pack', {});
        done.add('pack');
        await pool.run(groups.pack.map((j) => linkTask(fs, j, compiler)), async (t, a) => { put(fs, rel(t.dest), a.out); await finish(t.job); });
        stop();
      }
    };

    // ---- unpack: `pisco page prepare` (the input checked against the recipe, the installer's files out) ----
    const extracted = () => lookup(fs, 'cache/extract')?.contents.size || 0;
    const before = extracted();
    step('unpack', {});
    let a = await phase('prepare');
    stepDone(extracted() === before ? { cached: true } : {});
    for (const name of ['lift', 'compile', 'link', 'pack']) {
      if (a.next !== name) throw new Error(`pisco page ${a.phase}: next is ${a.next}, not ${name}`);
      stop();
      if (name === 'link' || name === 'pack') { if (open?.s !== 'pack') step('pack', {}); done.add('pack'); }
      a = await phase(name);
      // the steps this phase ends; those it gave no job for were kept (said as cached, in their order)
      await runJobs(a.jobs, { lift: ['read'], compile: ['read', 'compile', 'system'] }[name] || [], a.progress);
    }
    if (a.next !== null || !a.manifest) throw new Error(`pisco page pack: no image (${JSON.stringify(a).slice(0, 200)})`);
    // the image kept as served, beside the others
    const out = lookup(fs, `out/${o.app}`);
    const kept = await keepImage(store, (p) => { const n = lookup(out, p); if (!n || n instanceof Directory) throw new Error(`image: no ${p}`); return n.data; }, version);
    if (kept.manifest !== a.manifest) throw new Error(`image: pisco said ${a.manifest}, its index says ${kept.manifest}`);
    stepDone();
    const seconds = secs(t0);
    emit({ event: 'built', app: o.app, image: kept.at, manifest: a.manifest, seconds });
    await pool.end(); pool = null;
    Object.assign(job, { state: 'done', ended: new Date().toISOString(), manifest: a.manifest, image: kept.at, seconds });
    await store.writeJson(`jobs/${id}.json`, job);
    emit({ event: 'done', app: o.app, dir: kept.at, manifest: a.manifest });
    emit({ event: 'job', id, app: o.app, state: 'done' });
    return { manifest: a.manifest, image: kept.at, seconds, drive: kept, kept: loaded.files };
  } catch (e) {
    await pool?.end();
    const stopped = e instanceof Stopped;
    // (a stop is the server's `cancelled`, which puts the step back to waiting; a failure ends the step failed)
    if (stopped) emit({ event: 'cancelled', id, app: o.app, removed: [], kept: [] }); else if (open) stepDone({ failed: true });
    if (!stopped) emit({ event: 'error', message: String(e.message || e) });
    Object.assign(job, { state: stopped ? 'cancelled' : 'failed', ended: new Date().toISOString(), ...(stopped ? {} : { error: String(e.message || e) }) });
    await store.writeJson(`jobs/${id}.json`, job).catch(() => {});
    emit({ event: 'job', id, app: o.app, state: job.state });
    if (stopped) return { stopped: true };
    e.said = true;
    throw e;
  }
}

// What a person reads for each step (docs/spec/local.md#steps, crates/pisco/src/events.rs)
const TEXT = { compiler: 'Getting the compiler', check: 'Checking it is the right file', unpack: 'Unpacking the installer', read: 'Reading its code',
  compile: 'Compiling it', system: 'Adding the system it expects', pack: 'Putting it together' };

// ---- the memory's files ----
const rel = (p) => { if (!p.startsWith(`${B}/`)) throw new Error(`${p}: not below ${B}`); return p.slice(B.length + 1); };
function remove(dir, path) { const p = path.split('/'), name = p.pop(); lookup(dir, p.join('/'))?.contents.delete(name); }
function place(dir, path, node) { const p = path.split('/'), name = p.pop(); mkdirs(dir, p.join('/')).contents.set(name, node); }
const concat2 = (a, b) => { const r = new Uint8Array(a.length + b.length); r.set(a); r.set(b, a.length); return r; };
// a folder of the memory as a plain tree for a compiler ({ name: tree | bytes }; YoWASP's)
function plain(dir) {
  const r = {};
  for (const [k, n] of dir.contents) r[k] = n instanceof Directory ? plain(n) : n.data;
  return r;
}
function placeTree(t, path, data) {
  const p = path.split('/').filter(Boolean), name = p.pop(); let n = t;
  for (const x of p) n = n[x] ??= {};
  n[name] = data;
}

// A compile job for a compiler: its inputs at their paths (for YoWASP's clang, which runs in /, those in the folder
// it runs in also at the root, where its relative names lead, and the sysroot named; clang-wasm is told the folder
// and reads wasi-sdk's clang.cfg), what it writes
const argvFor = (j, compiler) => (compiler === 'clang-wasm' ? j.argv : ['clang', `--sysroot=${SYSROOT}`, ...j.argv.slice(1)]);
function compileTask(fs, j, compiler) {
  const files = {};
  let size = 0;
  for (const p of j.inputs) {
    if (p.startsWith(`${KIT}/`)) continue;        // the kit's files: the compilers have the runtime (base)
    const n = lookup(fs, rel(p)); if (!n) throw new Error(`${p}: not there for ${j.what}`);
    const data = own(n.data); size += data.length;
    placeTree(files, p, data);
    if (compiler !== 'clang-wasm' && j.cwd && p.startsWith(`${j.cwd}/`)) placeTree(files, p.slice(j.cwd.length + 1), data);
  }
  if (!size) size = (lookup(fs, rel(j.outputs[0]).replace(/\.o(\.tmp\d+)?$/, '')) || { data: [] }).data.length;
  const out = j.argv[j.argv.indexOf('-o') + 1];
  const dest = out.startsWith('/') ? out : `${j.cwd}/${out}`;
  return { job: j, dest, size, msg: { argv: argvFor(j, compiler), files, out, cwd: j.cwd } };
}
// A link: the driver's wasm-ld line (clang-worker.mjs), with every object
function linkTask(fs, j, compiler) {
  const files = {};
  for (const p of j.inputs) { if (p.startsWith(`${KIT}/`)) continue; const n = lookup(fs, rel(p)); if (!n) throw new Error(`${p}: not there for the link`); placeTree(files, p, own(n.data)); }
  const out = j.argv[j.argv.indexOf('-o') + 1];
  return { job: j, dest: out, size: 0, msg: { link: true, argv: argvFor(j, compiler), files, out, cwd: j.cwd } };
}

// ---- a page's worker: one build, its events posted ----
if (typeof WorkerGlobalScope !== 'undefined' && globalThis instanceof WorkerGlobalScope) {
  const stopping = new AbortController();
  globalThis.onmessage = async ({ data }) => {
    if (data.stop) { stopping.abort(); return; }   // (a stop: at the next piece, the build ends cancelled)
    if (!data.start) return;
    const s = data.start, emit = (e) => postMessage(e);
    try {
      const url = new URL(s.bundle, location.href);
      const json = await (await fetch(url, { cache: 'no-cache' })).json();
      const bundle = { json, async get(hex, onBytes) {
        const r = await fetch(new URL(`../../files/sha256/${hex}`, url));
        if (!r.ok) throw new Error(`${hex}: ${r.status}`);
        const chunks = [], reader = r.body.getReader(); let n = 0;
        for (let c; !(c = await reader.read()).done;) { chunks.push(c.value); n += c.value.length; onBytes(c.value.length); }
        const b = new Uint8Array(n); n = 0; for (const c of chunks) { b.set(c, n); n += c.length; }
        return b;
      } };
      const spawn = () => {
        const w = new Worker(new URL('./clang-worker.mjs', import.meta.url), { type: 'module' });
        return { post: (m, t) => w.postMessage(m, t), on: (f, err) => { w.onmessage = (e) => f(e.data); w.onerror = (e) => { e.preventDefault?.(); err(new Error(e.message || 'a compiler failed')); }; }, end: () => w.terminate() };
      };
      const inputs = {};
      for (const [k, v] of Object.entries(s.inputs)) inputs[k] = v instanceof Uint8Array ? v : new Uint8Array(await v.arrayBuffer());
      const go = () => build({ app: s.app, inputs, bundle, root: navigator.storage.getDirectory(), emit, spawn, id: s.id, jobs: s.jobs, stopAfter: s.stopAfter, signal: stopping.signal });
      // one build at a time in this origin
      await (navigator.locks ? navigator.locks.request('pisco-build', { ifAvailable: true }, (lock) => {
        if (!lock) throw new Error('another build is running in this browser: one at a time');
        return go();
      }) : go());
    } catch (e) {
      // (a failure before the build began: no bundle, another build running)
      if (!e.said) { emit({ event: 'error', message: String(e.message || e) }); emit({ event: 'job', id: s.id || '', app: s.app, state: 'failed' }); }
    }
  };
}
