// SPDX-License-Identifier: GPL-2.0-or-later
// tests/pagebuild-builder.mjs: the builder in a page, web/builder/ (docs/folded.md#bp2-builder-in-a-page), after
// tests/pagebuild.mjs (which leaves `pisco build`'s hello32 in out/pagebuild/native) and tools/builder-bundle.sh
// (out/pagebuild/bundle):
//   1. hello32 built by web/builder/build.mjs in Node (node.mjs: OPFS over a folder, the compilers on worker threads):
//      stopped when one piece is compiled and kept, then built again: the lifted C is not lifted again (read:
//      step-done cached) and the kept pieces are not compiled again (compile's first progress counts them)
//      Then a write to OPFS cut short (the tab closed) in the lifted folder pisco moved into place, in an extraction,
//      and between .kept.json's removal and its new copy's move: the next build succeeds, with the same manifest (and
//      in the last, with the cache kept)
//   2. its image against `pisco build`'s: with the bundle's compiler clang-wasm (BP4: wasi-sdk 34's own LLVM), the
//      same manifest digest; with YoWASP's clang, the base and app layers and drive.json the same, the config the same
//      but for build.clang and build.lift (another clang). Its module passes hello32's 7 checks. The times of the
//      build in Node and of `pisco build` are said
//   3. the same in headless Chrome (tools/build-chrome.mjs; CHROME, or google-chrome; skipped without), the page
//      closed after one piece and opened again: the same manifest as in Node, the times and the peak memory said;
//      then the player plays it from OPFS (?app=hello32&from=opfs, BP5) and its 7 checks pass
//   4. Stockfish's and the PS5 demo's programs lifted by lifter.wasm (Node's WASI) and by the native lifter: the same
//      C. Their inputs from PAGEBUILD_STOCKFISH and PAGEBUILD_PS5 (their recipes' zips; skipped without)
import fs from 'node:fs'; import path from 'node:path'; import { spawnSync } from 'node:child_process'; import { WASI } from 'node:wasi';
import { build } from '../web/builder/build.mjs';
import { opfsAt, spawnNode, bundleAt } from '../web/builder/node.mjs';
import { Store } from '../web/builder/opfs.mjs';
import { openImageDir, manifestOf, blobPath, driveIndex, MEDIA } from '../web/image.mjs';
import { sha256 } from '../web/sha256.mjs';

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const T = path.join(root, 'out/pagebuild');
const fail = (m) => { console.log(m); process.exit(1); };
const input = path.resolve(process.env.PAGEBUILD_INPUT || path.join(root, 'fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe'));
const bundle = bundleAt(path.join(T, 'bundle')), v = bundle.json.pisco;
const json = (f) => JSON.parse(fs.readFileSync(f, 'utf8'));
const same = bundle.json.compiler === 'clang-wasm';   // (the compiler is pisco build's own: the whole image is the same)
const nativeManifest = () => manifestOf(json(path.join(T, 'native/index.json'))).digest;
const s1 = (x) => x.toFixed(1);

// ---- 1. in Node, stopped after one piece, then again ----
const opfs = path.join(T, 'opfs');
fs.rmSync(opfs, { recursive: true, force: true });
const runs = [];
for (const stopAfter of [1, undefined]) {
  const events = [];
  const r = await build({ app: 'hello32', inputs: { program: new Uint8Array(fs.readFileSync(input)) }, bundle, root: opfsAt(opfs), spawn: spawnNode, stopAfter,
    emit: (e) => events.push(e) });
  runs.push({ r, events });
}
const last = (ev, f) => ev.filter(f).pop(), first = (ev, f) => ev.find(f);
{
  const [a, b] = runs;
  if (!a.r.stopped || last(a.events, (e) => e.event === 'job')?.state !== 'cancelled') fail(`the stopped build: ${JSON.stringify(a.events.slice(-3))}`);
  // (a stop is said as the server says it, `cancelled`, not as a step that failed)
  if (!a.events.some((e) => e.event === 'cancelled') || a.events.some((e) => e.failed)) fail(`the stopped build: ${JSON.stringify(a.events.slice(-3))}`);
  const kept = last(a.events, (e) => e.event === 'progress' && e.step === 'compile').done;
  const read = first(b.events, (e) => e.event === 'step-done' && e.step === 'read'), again = first(b.events, (e) => e.event === 'progress' && e.step === 'compile');
  if (!read?.cached) fail(`built again: the lift was done again (${JSON.stringify(read)})`);
  if (!again || again.done < kept) fail(`built again: ${kept} pieces were kept, compile began at ${JSON.stringify(again)}`);
  if (last(b.events, (e) => e.event === 'job')?.state !== 'done' || !b.r.manifest) fail(`built again: ${JSON.stringify(b.events.slice(-3))}`);
  // every event is one InstallEvent knows (cloud/packages/local/src/events.ts), the job's last
  const kinds = new Set(['start', 'step', 'progress', 'step-done', 'log', 'built', 'done', 'error', 'job', 'cancelled']);
  for (const e of [...a.events, ...b.events]) if (!kinds.has(e.event) || typeof e.t !== 'number') fail(`not an InstallEvent: ${JSON.stringify(e)}`);
  if (b.events.at(-1).event !== 'job') fail('the last event is not job');
  const secs = (ev, s) => ev.filter((e) => e.event === 'step-done' && e.step === s).reduce((n, e) => n + e.seconds, 0);
  const of = last(a.events, (e) => e.event === 'progress' && e.step === 'compile').of;
  console.log(`in Node: stopped after ${kept} of ${of} pieces kept (${s1(a.events.at(-1).t)} s), built again from them in ${s1(b.r.seconds)} s (read cached; compile from ${again.done}; system ${s1(secs(b.events, 'system'))} s): ${b.r.manifest}`);
}
const manifestNode = runs[1].r.manifest;

// ---- 1b. a tab closed while the cache was being written to OPFS: the next build is whole, with the same image ----
// (a write fails once, as when the tab closes in it: in the lifted folder pisco moved into place, in an extraction)
{
  const write = Store.prototype.write, said = [];
  // (.kept.json: its new copy written whole, the old one removed, and the tab closed before the move, at its 6th sync)
  const keptCut = async function (p, d) { await write.call(this, `${p}.writing~`, d); await this.remove(p); };
  for (const [what, re, nth = 1, before = null] of [['the lifted C moved into place', /^cache\/lift\/[0-9a-f]{64}\/app_3\.c\.o$/], ['an extraction', /^cache\/extract\/[^/]+\/app\/hello\.exe$/],
    ['the move of the list of what is whole', /^cache\/\.kept\.json$/, 6, keptCut]]) {
    const D = path.join(T, `opfs-cut-${what.split(' ').pop()}`);
    fs.rmSync(D, { recursive: true, force: true }); fs.mkdirSync(path.join(D, 'pisco-build'), { recursive: true });
    fs.cpSync(path.join(opfs, 'pisco-build/toolchain'), path.join(D, 'pisco-build/toolchain'), { recursive: true });
    let armed = true, hit = false, count = 0;
    Store.prototype.write = async function (p, d, o) {
      if (armed && re.test(p) && ++count === nth) { armed = false; hit = true; if (before) await before.call(this, p, d); throw new Error(`(a tab closed while ${p} was written)`); }
      return write.call(this, p, d, o);
    };
    const go = () => build({ app: 'hello32', inputs: { program: new Uint8Array(fs.readFileSync(input)) }, bundle, root: opfsAt(D), spawn: spawnNode, emit: () => {} });
    const cut = await go().then(() => null, (e) => e);
    Store.prototype.write = write;
    if (!hit || !cut) fail(`cut short in ${what}: ${hit ? 'the build went on' : 'no such file was written'}`);
    const again = await go().catch((e) => fail(`cut short in ${what}, then built again: ${e.message}`));
    if (again.manifest !== manifestNode) fail(`cut short in ${what}, then built again: ${again.manifest}, not ${manifestNode}`);
    if (before && !again.kept) fail(`cut short in ${what}: the next build kept nothing of the cache`);
    said.push(what);
  }
  console.log(`a write to OPFS cut short in ${said.join(', in ')}: the next build is whole, with the same manifest`);
}

// ---- 1c. from nothing, timed ----
const fresh = await (async () => {
  const D = path.join(T, 'opfs-fresh'); fs.rmSync(D, { recursive: true, force: true });
  fs.mkdirSync(path.join(D, 'pisco-build'), { recursive: true });
  fs.cpSync(path.join(opfs, 'pisco-build/toolchain'), path.join(D, 'pisco-build/toolchain'), { recursive: true });
  const { compilers } = await import('../web/builder/compile.mjs');
  const jobs = Number(process.env.JOBS) || compilers({ hardwareConcurrency: (await import('node:os')).availableParallelism() });
  const r = await build({ app: 'hello32', inputs: { program: new Uint8Array(fs.readFileSync(input)) }, bundle, root: opfsAt(D), spawn: spawnNode, jobs, emit: () => {} });
  if (r.manifest !== manifestNode) fail(`from nothing: ${r.manifest}, not ${manifestNode}`);
  return { seconds: r.seconds, jobs };
})();

// ---- 2. against pisco build's ----
const ours = path.join(opfs, 'pisco-build/images/hello32', v);
const native = path.join(T, 'native');
function compare(dir, label) {
  const index = json(path.join(dir, 'index.json')), m = json(path.join(dir, blobPath(manifestOf(index).digest)));
  const nIndex = json(path.join(native, 'index.json')), n = json(path.join(native, blobPath(manifestOf(nIndex).digest)));
  const files = (x) => x.layers.filter((l) => l.mediaType === MEDIA.layer).map((l) => JSON.stringify(l));
  if (files(m).join() !== files(n).join()) fail(`${label}: its file layers are not pisco build's:\n${files(m).join('\n')}\n${files(n).join('\n')}`);
  const masked = (c) => { c = { ...c, build: { ...c.build } }; delete c.build.clang; delete c.build.lift; return JSON.stringify(c); };
  const c = json(path.join(dir, blobPath(m.config.digest))), nc = json(path.join(native, blobPath(n.config.digest)));
  if (masked(c) !== masked(nc)) fail(`${label}: its config is not pisco build's (build.clang and build.lift aside):\n${masked(c)}\n${masked(nc)}`);
  if (same && manifestOf(index).digest !== manifestOf(nIndex).digest) fail(`${label}: built with clang-wasm, its manifest ${manifestOf(index).digest} is not pisco build's ${manifestOf(nIndex).digest}:\n${JSON.stringify(c.build)}\n${JSON.stringify(nc.build)}`);
  if (c.build.clang !== bundle.json.clang_version) fail(`${label}: build.clang is ${c.build.clang}`);
  const module = m.layers.find((l) => l.mediaType === MEDIA.module).digest;
  const out = spawnSync(process.execPath, [path.join(root, 'web/run-node.mjs'), path.join(dir, blobPath(module)), input], { encoding: 'utf8', env: { ...process.env, SW_STRICT: '1' }, timeout: 120000 });
  const pass = (out.stdout + out.stderr).split('\n').filter((l) => l.startsWith('[PASS]')).length;
  if (pass !== 7) fail(`${label}: hello32 passed ${pass} of its 7 checks:\n${(out.stdout + out.stderr).split('\n').slice(-5).join('\n')}`);
  return { drive: fs.readFileSync(path.join(dir, 'drive.json'), 'utf8'), module: m.layers.find((l) => l.mediaType === MEDIA.module) };
}
const got = compare(ours, 'in Node');
{
  const img = await openImageDir(native, { wasm: false });
  const want = JSON.stringify(driveIndex(img.drive, (node) => sha256(node.read(node.offset, node.size))));
  if (got.drive !== want) fail('in Node: its drive.json is not the one tools/web-export.mjs writes of pisco build\'s image');
  const nm = json(path.join(native, blobPath(manifestOf(json(path.join(native, 'index.json'))).digest))).layers.find((l) => l.mediaType === MEDIA.module);
  const nt = fs.existsSync(path.join(T, 'native.seconds')) ? ` (pisco build: ${fs.readFileSync(path.join(T, 'native.seconds'), 'utf8').trim()} s natively; in Node ${s1(runs[1].r.seconds)} s from what was kept, ${s1(fresh.seconds)} s from nothing, ${fresh.jobs} compilers)` : '';
  console.log(`${same ? `the same manifest as pisco build's (${nativeManifest()}), with clang-wasm${nt}; ` : ''}its file layers, drive.json and config (build.clang and build.lift aside) are pisco build's; its module (${(got.module.size / 1e6).toFixed(2)} MB, wasi-sdk's ${(nm.size / 1e6).toFixed(2)} MB) passes hello32's 7 checks`);
}

// ---- 3. the bundle as the site has it, from tools/serve.mjs, and in headless Chrome ----
// (the player and the builder's page beside the bundle, as a release publishes them: tools/web-export.mjs)
{
  const ex = spawnSync(process.execPath, [path.join(root, 'tools/web-export.mjs'), path.join(T, 'bundle'), '--version', v], { encoding: 'utf8' });
  if (ex.status !== 0) fail(`web-export: ${ex.stderr}`);
  // builder.json, a module of it as application/wasm and another part not, the builder's page: each isolated
  const port = 20000 + (process.pid % 20000);
  const { spawn } = await import('node:child_process');
  const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), String(port), path.join(T, 'bundle')], { stdio: 'ignore' });
  try {
    const get = async (p) => { for (let i = 0; ; i++) { try { return await fetch(`http://127.0.0.1:${port}${p}`, { headers: { Range: 'bytes=0-3' } }); } catch (e) { if (i > 50) throw e; await new Promise((r) => setTimeout(r, 100)); } } };
    const want = { [`/play/${v}/builder.json`]: 'application/json', [`/files/sha256/${bundle.json.parts.pisco.sha256}`]: 'application/wasm',
      [`/files/sha256/${bundle.json.parts.kit.sha256}`]: 'application/octet-stream', [`/play/${v}/builder/index.html`]: 'text/html; charset=utf-8' };
    for (const [p, type] of Object.entries(want)) {
      const r = await get(p);
      if (r.status !== 206 || r.headers.get('content-type') !== type || r.headers.get('cross-origin-embedder-policy') !== 'require-corp' || r.headers.get('cross-origin-opener-policy') !== 'same-origin')
        fail(`tools/serve.mjs ${p}: ${r.status} ${r.headers.get('content-type')}, COEP ${r.headers.get('cross-origin-embedder-policy')}; 206 ${type}, isolated expected`);
    }
    console.log(`tools/serve.mjs over the web-export tree: builder.json, pisco.wasm as application/wasm, the kit, the builder's page; isolated`);
  } finally { server.kill(); }
}
const chrome = process.env.CHROME || 'google-chrome';
if (spawnSync(chrome, ['--version']).status !== 0) console.log(`no Chrome (${chrome}): the build in a page not run`);
else {
  const out = path.join(T, 'chrome');
  fs.rmSync(out, { recursive: true, force: true });
  const r = spawnSync(process.execPath, [path.join(root, 'tools/build-chrome.mjs'), path.join(T, 'bundle'), 'hello32', input, '--close-after', '1'], { encoding: 'utf8', env: { ...process.env, OUT: out, PLAY: '1' }, timeout: 1800e3 });
  const ev = r.stdout.split('\n').filter((l) => l.startsWith('BUILD ')).map((l) => JSON.parse(l.slice(6)));
  if (r.status !== 0) fail(`in Chrome: ${r.stdout.split('\n').slice(-6).join('\n')}${r.stderr}`);
  const closed = ev.find((e) => e.event === 'closed'), i = ev.indexOf(closed), after = ev.slice(i + 1);
  if (!closed) fail('in Chrome: the page was not closed after a piece');
  const read = after.find((e) => e.event === 'step-done' && e.step === 'read'), again = after.find((e) => e.event === 'progress' && e.step === 'compile');
  if (!read?.cached || !(again?.done >= 1)) fail(`in Chrome: opened again, ${JSON.stringify(read)} ${JSON.stringify(again)}`);
  const built = after.find((e) => e.event === 'built'), peak = ev.find((e) => e.event === 'peak');
  if (built?.manifest !== manifestNode) fail(`in Chrome: ${built?.manifest}, in Node ${manifestNode}`);
  if (same && built.manifest !== nativeManifest()) fail(`in Chrome: ${built.manifest}, pisco build's ${nativeManifest()}`);
  compare(out, 'in Chrome');
  const played = r.stdout.split('\n').filter((l) => l.startsWith('PLAY [PASS]')).length;
  if (played !== 7) fail(`in Chrome: played from OPFS, hello32 passed ${played} of its 7 checks:\n${r.stdout.split('\n').filter((l) => l.startsWith('PLAY')).slice(-5).join('\n')}`);
  const firstRun = ev.slice(0, i).filter((e) => e.at !== undefined).pop();
  console.log(`in Chrome: closed after a piece (${s1(firstRun.at)} s), opened again: built in ${s1(built.seconds)} s from what OPFS kept (compile from ${again.done}), the same manifest as in Node, and played from OPFS by the player (its 7 checks pass); peak memory: renderer ${peak.renderer_mib} MiB, Chrome ${peak.chrome_mib} MiB`);
}

// ---- 4. Stockfish's and the PS5 demo's programs, lifted in WebAssembly and natively ----
const lifterWasm = await WebAssembly.compile(fs.readFileSync(path.join(root, 'target/wasm32-wasip1/release/lifter.wasm')));
const piscoWasm = await WebAssembly.compile(fs.readFileSync(path.join(root, 'target/wasm32-wasip1/release/pisco.wasm')));
for (const [app, env] of [['stockfish', 'PAGEBUILD_STOCKFISH'], ['ps5-raymarch', 'PAGEBUILD_PS5']]) {
  const zip = process.env[env];
  if (!zip || !fs.existsSync(zip)) { console.log(`${app}: no input (${env}=<its recipe's zip>): its lift not compared`); continue; }
  const D = path.join(T, `lift-${app}`); fs.rmSync(D, { recursive: true, force: true }); fs.mkdirSync(D, { recursive: true });
  const id = { stockfish: 'program', 'ps5-raymarch': 'release' }[app];
  const req = path.join(D, 'request.json');
  fs.writeFileSync(req, JSON.stringify({ root, recipe: path.join(root, 'recipes', app), inputs: { [id]: path.resolve(zip) }, cache: path.join(D, 'cache'), out: path.join(D, 'image'),
    tools: { clang: '/wasi-sdk/bin/clang', lifter: '/bin/lifter', clang_version: bundle.json.clang_version } }));
  const wasi = async (module, args, preopens) => {
    const [o, e] = [fs.openSync(path.join(D, 'out'), 'w'), fs.openSync(path.join(D, 'err'), 'w')];
    const w = new WASI({ version: 'preview1', args, env: {}, preopens, stdout: o, stderr: e, returnOnExit: true });
    const t = performance.now(), code = w.start(await WebAssembly.instantiate(module, w.getImportObject()));
    fs.closeSync(o); fs.closeSync(e);
    return { code, s: (performance.now() - t) / 1000, out: fs.readFileSync(path.join(D, 'out'), 'utf8'), err: fs.readFileSync(path.join(D, 'err'), 'utf8') };
  };
  const pre = { [root]: root, [path.dirname(path.resolve(zip))]: path.dirname(path.resolve(zip)) };
  let job = null;
  for (const phase of ['prepare', 'lift']) {
    const r = await wasi(piscoWasm, ['pisco', 'page', phase, req], pre);
    if (r.code !== 0) fail(`${app}: pisco page ${phase}: ${r.err.split('\n').slice(-3).join('\n')}`);
    job = JSON.parse(r.out.trim().split('\n').pop()).jobs.find((j) => j.tool === 'lifter') || job;
  }
  if (!job) fail(`${app}: no lifter job`);
  // natively, in a folder of its own; then lifter.wasm in the job's own folder
  const nat = path.join(D, 'native'); fs.mkdirSync(nat);
  let t = performance.now();
  const n = spawnSync(path.join(root, 'target/release/lifter'), job.argv.slice(1), { cwd: nat, maxBuffer: 1 << 28 });
  const tn = (performance.now() - t) / 1000;
  if (n.status !== 0) fail(`${app}: the native lifter: ${String(n.stderr).slice(-400)}`);
  const before = new Set(fs.readdirSync(job.cwd));
  const w = await wasi(lifterWasm, ['lifter', ...job.argv.slice(1)], { ...pre, '.': job.cwd });
  if (w.code !== 0) fail(`${app}: lifter.wasm: exit ${w.code}: ${w.err.slice(-400)}`);
  const cs = fs.readdirSync(nat).filter((f) => !f.endsWith('.log')).sort();
  let bytes = 0;
  for (const f of cs) {
    const a = fs.readFileSync(path.join(nat, f)), b = fs.existsSync(path.join(job.cwd, f)) ? fs.readFileSync(path.join(job.cwd, f)) : null;
    if (!b || !a.equals(b)) fail(`${app}: ${f} differs between lifter.wasm and the native lifter`);
    bytes += a.length;
  }
  const extra = fs.readdirSync(job.cwd).filter((f) => !f.endsWith('.log') && !cs.includes(f) && !before.has(f));
  if (extra.length) fail(`${app}: lifter.wasm wrote ${extra.join(', ')}, the native lifter did not`);
  console.log(`${app}: ${job.what} lifted by lifter.wasm in Node's WASI (${s1(w.s)} s) and natively (${s1(tn)} s): the same ${cs.length} files (${(bytes / 1e6).toFixed(1)} MB of C)`);
}
