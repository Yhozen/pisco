// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/dxbc-wgsl/diffcheck.mjs [options] <file or folder>...: the differential check of the DXBC translator
// (diff-page.mjs) on every DXBC container found in the files (by its magic, as tools/shader-prep.mjs finds them; one a
// digest; a .asm file is assembled by dxbc-asm.mjs), in headless Chrome: each shader's WGSL run on the GPU and its
// bytecode in the reference interpreter (dxbc-ref.mjs) on the same random inputs, every output compared (a compute
// shader's: what it leaves in its unordered access views).
//   --gpu host|swiftshader   the machine's GPU or Chrome's software one (default swiftshader; CI has only that)
//   --seed <n>               the inputs' seed (default 1); --limit <n> the first n shaders; --json <file> every result
//   --random <n>             n shaders of dxbc-gen.mjs too (from the seed)
//   --only <digest,...>      only those; --trace <draw>:<n> (with one shader) the reference's steps on that vertex or
//                            pixel and both sides' temporaries at the end, in the JSON (draw: vertex, triangle, points)
//   --wgsl <folder>          no check: each one's WGSL written there (<digest>.wgsl), for naga
// Prints a line a stage (shaders, how many agree on every value compared, how many differ) and each class of mismatch:
// the events the reference met on the way to a value that differs (a NaN, an infinity, a denormal, a division by 0, a
// root of a negative number, ...: what WebGPU does not promise to do as Direct3D does), or none. Exit status 1 if a
// value differs with none, a discard differs, a pixel is not drawn, or a shader fails to translate or to run.
// Environment: CHROME (default google-chrome; Chrome's app on macOS)
import { assemble, assembleAll } from './dxbc-asm.mjs'; import { generate } from './dxbc-gen.mjs';
import { spawn } from 'node:child_process'; import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os';
import { leave } from '../../web/leave.mjs';

const argv = process.argv.slice(2), opt = { gpu: 'swiftshader', seed: 1, limit: Infinity, json: null }, inputs = [];
for (let i = 0; i < argv.length; i++) {
  const a = argv[i];
  if (a === '--gpu') opt.gpu = argv[++i]; else if (a === '--seed') opt.seed = +argv[++i]; else if (a === '--limit') opt.limit = +argv[++i];
  else if (a === '--json') opt.json = argv[++i];
  else if (a === '--only') opt.only = argv[++i]; else if (a === '--random') opt.random = +argv[++i]; else if (a === '--wgsl') opt.wgsl = argv[++i]; else if (a === '--trace') { const [d, n] = argv[++i].split(':'); opt.trace = { draw: d, n: +n }; } else inputs.push(a);
}
if (!inputs.length && !opt.random) { console.error('usage: diffcheck.mjs [--gpu host|swiftshader] [--seed n] [--limit n] [--random n] [--json file] <file or folder>...'); process.exit(2); }
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../..');

// ---- the containers ----
const containers = [], seen = new Set();
// (a .asm file: shaders in the assembly of dxbc-asm.mjs)
const walk = (p) => { const st = fs.statSync(p); if (st.isDirectory()) { for (const f of fs.readdirSync(p).sort()) walk(path.join(p, f)); return; } if (p.endsWith('.asm')) { for (const c of assembleAll(fs.readFileSync(p, 'utf8'))) scan(Buffer.from(c), path.basename(p)); return; } scan(fs.readFileSync(p)); };
function scan(b, from) {
  for (let at = b.indexOf('DXBC'); at >= 0 && at + 32 <= b.length; at = b.indexOf('DXBC', at + 4)) {
    const size = b.readUInt32LE(at + 24), n = b.readUInt32LE(at + 28);
    if (size < 32 || at + size > b.length || n > 32) continue;
    const c = b.subarray(at, at + size), digest = c.toString('hex', 4, 20);
    if (seen.has(digest)) continue;
    let code = false; for (let i = 0; i < n; i++) { const o = c.readUInt32LE(32 + 4 * i); if (o + 8 <= size) { const tag = c.toString('latin1', o, o + 4); if (tag === 'SHDR' || tag === 'SHEX') code = true; } }
    if (!code) continue;
    seen.add(digest); containers.push({ digest, bytes: Buffer.from(c), from });
  }
}
for (const p of inputs) walk(p);
// (--random n: n shaders of dxbc-gen.mjs, from the seed)
for (let k = 0; k < (opt.random || 0); k++) scan(Buffer.from(assemble(generate(opt.seed * 100003 + k).text)), `random ${opt.seed * 100003 + k}`);
const list = (opt.only ? containers.filter((c) => opt.only.split(',').includes(c.digest)) : containers).slice(0, opt.limit);

// (--wgsl <folder>: each one's translation written there, <digest>.wgsl, for naga; no Chrome)
if (opt.wgsl) {
  const { translate } = await import('../../web/gpu/dxbc2wgsl.js');
  fs.mkdirSync(opt.wgsl, { recursive: true });
  let bad = 0, size = 0, bytes = 0;
  const ms = [];
  for (const c of list) {
    try {
      const t = performance.now(), r = translate(c.bytes);
      ms.push(performance.now() - t);
      fs.writeFileSync(path.join(opt.wgsl, `${c.digest}.wgsl`), r.wgsl);
      size += r.wgsl.length + JSON.stringify(r.info).length + 1; bytes += c.bytes.length;
    } catch (e) { bad++; console.log(`${c.from || c.digest}: ${e.message}`); }
  }
  ms.sort((a, b) => a - b);
  const q = (f) => (ms.length ? ms[Math.min(ms.length - 1, Math.floor(f * ms.length))].toFixed(2) : '-'), n = ms.length || 1;
  console.log(`diffcheck: ${list.length - bad} of ${list.length} shaders translated to ${opt.wgsl}`);
  console.log(`  ${(ms.reduce((a, b) => a + b, 0) / 1000).toFixed(1)} s of translation: a shader's median ${q(0.5)} ms, 99th percentile ${q(0.99)} ms, ` +
    `longest ${q(1)} ms; its WGSL and JSON ${Math.round(size / n)} bytes on average (its DXBC ${Math.round(bytes / n)})`);
  leave(bad ? 1 : 0);
}

// ---- the page ----
const page = `<!doctype html><title>diffcheck</title><script type="module">
import { check } from '/tools/dxbc-wgsl/diff-page.mjs'; import { computeLimits } from '/web/gpu/compute-limits.js';
let dev = null, lost = 0;
async function device() {
  if (dev) return dev;
  const a = await navigator.gpu.requestAdapter(); if (!a) throw new Error('no WebGPU adapter');
  const requiredFeatures = ['clip-distances', 'float32-filterable'].filter((f) => a.features.has(f)), requiredLimits = computeLimits(a.limits);
  for (const k of ['maxStorageBuffersPerShaderStage', 'maxSampledTexturesPerShaderStage', 'maxSamplersPerShaderStage', 'maxInterStageShaderVariables', 'maxBindingsPerBindGroup', 'maxUniformBuffersPerShaderStage', 'maxStorageBuffersInFragmentStage', 'maxStorageBuffersInVertexStage']) if (k in a.limits) requiredLimits[k] = a.limits[k];
  dev = await a.requestDevice({ requiredFeatures, requiredLimits });
  dev.lost.then(() => { dev = null; lost++; });
  window.metal = a.info?.vendor === 'apple';
  window.adapterInfo = [a.info?.vendor, a.info?.architecture, a.info?.description].filter(Boolean).join(' ') + ' (' + requiredFeatures.join(' ') + ')';
  return dev;
}
window.batch = async (from, to, seeds) => {
  const out = [];
  for (let i = from; i < to; i++) {
    window.at = i;   // (the shader being checked, for one who looks at a page that hangs)
    const bytes = new Uint8Array(await (await fetch('/c/' + i)).arrayBuffer());
    // (a check that does not end in a minute is tried once more on a device made again, and then is a failure: a
    // GPU may hang now and then, and Chrome on Metal did once in a run of the 18,460 shaders of a game)
    for (let tries = 2; tries--; ) {
      const d = await device();
      let timer; const late = new Promise((_, no) => { timer = setTimeout(() => no(new Error('no result in 60 s')), 60000); });
      try { out.push(await Promise.race([check(d, bytes, { seed: seeds[i - from], trace: window.traceAt?.[i], offsetsClamp: window.metal }), late])); break; }
      catch (e) {
        const hung = /no result in/.test(e.message);
        if (hung) { try { d.destroy(); } catch {} if (dev === d) dev = null; }
        if (!hung || !tries) out.push({ error: String(e.message || e).slice(0, 300) + (hung ? ', twice' : '') });
        if (!hung) break;
      } finally { clearTimeout(timer); }
    }
  }
  const l = lost; lost = 0;
  return { out, lost: l, info: window.adapterInfo };
};
window.ready = true;
</script>`;
const serve = new Set(['tools/dxbc-wgsl/diff-page.mjs', 'tools/dxbc-wgsl/dxbc-ref.mjs', 'web/gpu/dxbc2wgsl.js', 'web/gpu/compute-limits.js']);
const server = http.createServer((q, s) => {
  const u = decodeURIComponent(new URL(q.url, 'http://x').pathname);
  if (u === '/' ) { s.writeHead(200, { 'content-type': 'text/html' }); s.end(page); return; }
  if (u.startsWith('/c/')) { const c = list[+u.slice(3)]; if (!c) { s.writeHead(404); s.end(); return; } s.writeHead(200, { 'content-type': 'application/octet-stream' }); s.end(c.bytes); return; }
  const f = u.slice(1);
  if (!serve.has(f)) { s.writeHead(404); s.end(); return; }
  s.writeHead(200, { 'content-type': 'text/javascript' }); s.end(fs.readFileSync(path.join(root, f)));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const port = server.address().port;
const gpuFlags = opt.gpu === 'host' ? ['--enable-unsafe-webgpu'] : ['--enable-unsafe-webgpu', '--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-webgpu-adapter=swiftshader', '--enable-unsafe-swiftshader', '--use-angle=swiftshader', '--use-gl=angle'];
const bin = process.env.CHROME || (process.platform === 'darwin' ? '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' : 'google-chrome');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
// headless Chrome with the page, driven over its debugging port; started again when its GPU stops answering
async function launch() {
  const dbg = 9300 + Math.floor(Math.random() * 500), profile = fs.mkdtempSync(path.join(os.tmpdir(), 'diffcheck-'));
  const chrome = spawn(bin, ['--headless=new', `--remote-debugging-port=${dbg}`, `--user-data-dir=${profile}`, '--no-first-run', '--no-sandbox', ...gpuFlags, 'about:blank'], { stdio: 'ignore' });
  // (the profile removed a second after Chrome's end: its GPU process may still write its caches there; 200 MB each)
  const rm = () => { try { fs.rmSync(profile, { recursive: true, force: true }); } catch {} };
  const close = () => new Promise((r) => { const done = () => setTimeout(() => { rm(); r(); }, 1000); chrome.on('exit', done); chrome.kill('SIGKILL'); setTimeout(done, 3000); });
  let target;
  for (let i = 0; i < 100 && !target; i++) { await sleep(200); try { target = (await (await fetch(`http://127.0.0.1:${dbg}/json/list`)).json()).find((t) => t.type === 'page'); } catch {} }
  if (!target) { await close(); return null; }
  const ws = new WebSocket(target.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener('open', r));
  let id = 0; const waiting = new Map();
  ws.addEventListener('message', (m) => { const d = JSON.parse(m.data); if (d.id && waiting.has(d.id)) { waiting.get(d.id)(d); waiting.delete(d.id); } });
  const send = (method, params) => new Promise((r) => { const i = ++id; waiting.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
  const evaluate = async (expression) => { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); if (r.result.exceptionDetails) throw new Error(r.result.exceptionDetails.exception?.description || r.result.exceptionDetails.text); return r.result.result.value; };
  await send('Page.navigate', { url: `http://127.0.0.1:${port}/` });
  for (let i = 0; i < 100; i++) { await sleep(100); if (await evaluate('window.ready === true').catch(() => false)) break; }
  // (--only one shader --trace draw:n: the reference's instructions on that pixel, in the JSON)
  if (opt.trace) await evaluate(`window.traceAt = { 0: ${JSON.stringify(opt.trace)} }`);
  return { evaluate, close: () => { ws.close(); return close(); } };
}
let C = await launch();
const end = async (code) => { server.close(); if (C) await C.close(); leave(code); };
if (!C) { console.log('diffcheck: Chrome did not start'); await end(1); }

// ---- the run, in batches ----
const t0 = Date.now(), results = [], place = new Map(containers.map((c, k) => [c, k]));
let info = '', lost = 0, restarts = 0;
// shaders from..to, or null when the page gives no answer in time (a GPU that hangs: Chrome's Metal back end has)
const batch = (from, to, ms) => Promise.race([
  // (a shader's inputs: from the seed and its place among the containers, the same with --only)
  C.evaluate(`batch(${from}, ${to}, ${JSON.stringify(list.slice(from, to).map((c) => opt.seed + place.get(c)))})`)
    .catch((e) => ({ out: list.slice(from, to).map(() => ({ error: String(e.message || e).slice(0, 300) })) })),
  sleep(ms).then(() => null)]);
const again = async () => { restarts++; await C.close(); C = await launch(); if (!C) { console.log('diffcheck: Chrome did not start again'); await end(1); } };
for (let i = 0; i < list.length; i += 50) {
  const to = Math.min(list.length, i + 50);
  let r = await batch(i, to, 600000);
  if (!r) { // one at a time, after Chrome again: the shader that hangs is a failure
    await again();
    r = { out: [] };
    for (let k = i; k < to; k++) {
      const one = await batch(k, k + 1, 120000);
      if (one) { r.out.push(one.out[0]); r.info = one.info; r.lost = one.lost; }
      else { r.out.push({ error: 'the GPU gave no answer in 2 minutes (Chrome was started again)' }); await again(); }
    }
  }
  r.out.forEach((x, k) => results.push({ digest: list[i + k].digest, from: list[i + k].from, ...x }));
  info = r.info || info; lost += r.lost || 0;
  if (process.stderr.isTTY) process.stderr.write(`\r${results.length} / ${list.length}`);
  else if (results.length % 1000 === 0) process.stderr.write(`${results.length} / ${list.length}, ${Math.round((Date.now() - t0) / 1000)} s\n`);
}
if (process.stderr.isTTY) process.stderr.write('\n');
if (opt.json) fs.writeFileSync(opt.json, JSON.stringify(results, null, 1));

// ---- the report ----
const by = {}, classes = {}, errors = {}, notes = {};
const sets = [0, 0];
let plain = 0, explained = 0, agree = 0, notRun = 0;
// (a class explains a difference when one of its events is what WebGPU does not promise to do as Direct3D does: a NaN,
// an infinity, a denormal... The translator itself gives Direct3D's min, max, saturate, ftoi and ftou of a NaN or past
// the ends, so those alone explain nothing)
const promised = new Set(['min/max of NaN', 'saturate of NaN', 'ftoi/ftou out of range']);
const unexplained = (k) => {
  if (k === 'none' || k === 'not drawn') return true;
  const ev = k.startsWith('discard') ? /\((.*)\)$/.exec(k)?.[1] : k;
  return !ev || ev.split(', ').every((e) => promised.has(e));
};
for (const r of results) {
  if (r.gpuError && !r.error) r.error = `WebGPU: ${r.gpuError}`;
  if (r.error) { const k = r.error.replace(/\b[0-9a-f]{32}\b/g, '<digest>').replace(/\d+/g, 'N'); (errors[k] ??= []).push(r.from || r.digest); continue; }
  const s = by[r.stage] ??= { n: 0, bad: 0, checked: 0, unknown: 0, notRun: 0 };
  s.n++; s.checked += r.checked; s.unknown += r.unknown;
  if (r.sets) { sets[0]++; if (Object.values(r.sets).every((x) => !x)) sets[1]++; }
  // (a run after which the reference knew nothing it could compare is not one that agrees)
  if (!r.note && !r.bad && !r.checked && r.unknown) r.note = 'every value depends on what the reference cannot know (the order threads come in, a value near a boundary)';
  if (r.note) { s.notRun++; notRun++; (notes[r.note] ??= []).push(r.from || r.digest); } else if (!r.bad) agree++;
  if (r.bad) { s.bad++; for (const [k, n] of Object.entries(r.classes)) { const c = classes[`${r.stage}: ${k}`] ??= { shaders: 0, values: 0, example: r.from || r.digest, m: r.mismatches.find((m) => m.events === k) }; c.shaders++; c.values += n; } if (Object.keys(r.classes).some(unexplained)) plain++; else explained++; }
}
console.log(`diffcheck: ${list.length} shaders on ${info || opt.gpu}, ${((Date.now() - t0) / 1000).toFixed(0)} s, seed ${opt.seed}${lost ? `, the device was lost ${lost} times` : ''}${restarts ? `, Chrome started again ${restarts} times` : ''}`);
for (const [st, s] of Object.entries(by)) console.log(`  ${st}: ${s.n} shaders, ${s.n - s.bad - s.notRun} agree on all ${s.checked} values compared (${s.unknown} not compared: the reference cannot know them), ${s.bad} differ${s.notRun ? `, ${s.notRun} not compared` : ''}`);
for (const [k, c] of Object.entries(classes).sort((a, b) => b[1].shaders - a[1].shaders)) console.log(`  differ, ${k}: ${c.shaders} shaders, ${c.values} values (${c.example}: ${JSON.stringify(c.m)})`);
if (sets[0]) console.log(`  ${sets[0]} compute shaders write words that depend on the order of threads: in ${sets[1]} they are the same words as in one order the reference took, in any place`);
for (const [k, d] of Object.entries(notes)) console.log(`  not compared, ${k}: ${d.length} (${d.slice(0, 3).join(' ')})`);
for (const [k, d] of Object.entries(errors)) console.log(`  failed, ${k}: ${d.length} (${d.slice(0, 3).join(' ')})`);
const failed = Object.values(errors).reduce((n, d) => n + d.length, 0);
console.log(`diffcheck: ${list.length} shaders: ${agree} agree, ${explained} differ only after a NaN, an infinity, a denormal or the like, ${plain} differ otherwise, ${notRun} not compared, ${failed} failed`);
end(plain || failed ? 1 : 0);
