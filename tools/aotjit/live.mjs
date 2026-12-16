// SPDX-License-Identifier: GPL-2.0-or-later
// tools/aotjit/live.mjs elf jit.wasm chunks.txt k runs tierat: tiering up while the program runs. Runs workload k
// `runs` times in the JIT (a2w.py LIVE=1, which counts each function's entries and loops and keeps the blr and br
// targets it sees). After run `tierat` it reads that profile, lifts the hot chunks with the targets
// (live-lift.sh), loads the module into the same process, on the same memory and table, and points the hot
// functions' TIER words at its exports: the next run is lifted where it is hot, with no restart. Prints each run's ms
// and checksum, and the tier-up's own cost. Fails when a checksum differs from the first run's, when nothing is hot,
// or when the tiered functions are still entered about as often after the tier-up (their callers would still be in
// the JIT). MIN is the count that makes a function hot (default 10000); NOTARGETS=1 lifts without the targets;
// NTARGETS is the targets a site a2w.py was built to keep (default 64, as its own default). LIFTER_A64_MAXT (default
// 1000; empty: no limit) is the most targets a site gets compares for in the lift: past that the lifted code finds the
// target in its cache of chunks (objc_msgSend's br with 2,049 methods: frames 42 to 30 ms; with 513, compares are faster). ASYNC=1 lifts and
// compiles in the background while the runs go on, as a browser would in a worker, and switches between two runs;
// the runs then go on past `runs` until 20 have run lifted.
// RETIER (on unless RETIER=0): 5 runs after the tier-up, what the lifted code went on calling the JIT for, at least
// RETIERMIN times (default 1000; live-glue.c counts each pc), is lifted with the hot chunks into a second module that
// takes their place: a site's call targets the profile had no room for, and the code they return to; and so is the
// code that kept calling into the lifted code through the JIT that often (by its return address).
// CACHE=dir keeps the last module lifted, and a later start with the same program, JIT and workload loads it before
// its first run (below).
// SHARED=dir with SHARED_AT=lo-hi (hex): the code in that range is a framework's, mapped at the same addresses in
// other programs (as iOS maps the dyld shared cache); its hot chunks are lifted into a module of their own (below),
// kept in dir for the next program, which loads it before its first run (tools/aotjit/shared.sh).
// QUIET=1 prints only the first run, the tier-up and the medians: of the runs in the JIT after the first, and of the last half
import { readFileSync, writeFileSync, mkdtempSync, mkdirSync, copyFileSync, existsSync, rmSync } from 'fs';
import { createHash } from 'crypto';
import { execFile, spawn } from 'child_process';
import { createInterface } from 'readline';
import { tmpdir } from 'os';
const [elf, jf, cf, k, runs, tierat] = process.argv.slice(2);
const CNT = 280 << 20, TIER = 281 << 20, TGT = 279 << 20, BASE = 282 << 20, GB = 16 << 20, MISS = 278 << 20, CROSS = 276 << 20, ICP = 277 << 20;
const here = new URL('.', import.meta.url).pathname, dir = mkdtempSync(tmpdir() + '/live-');
process.on('exit', () => rmSync(dir, { recursive: true, force: true }));   // the lifts' files, gone at the end
const fail = m => { console.error('live.mjs: ' + m); process.exit(1); };
const trap = pc => { throw new Error('trap ' + pc.toString(16)); };
const j = (await WebAssembly.instantiate(readFileSync(jf), { env: { trap } })).instance.exports;
const hex = f => readFileSync(f, 'utf8').split(/\s+/).filter(Boolean).map(x => parseInt(x, 16));
const funcs = hex(jf + '.funcs'), sites = hex(jf + '.sites'), chunks = hex(cf).sort((a, b) => a - b);
const chunkOf = a => chunks.filter(c => c <= a).pop();
j.setup(); const u32 = () => new Uint32Array(j.memory.buffer), cnt = i => u32()[(CNT >> 2) + i];
// the workloads change their own data (objc's method caches fill up): each run starts from the program as loaded
const image = new Uint8Array(j.memory.buffer, GB, 16 << 20).slice();
let sum0, hot, before, done = false, ready = null; const ms = [[], []];
const med = a => a.slice().sort((x, y) => x - y)[a.length >> 1];
// lifts the chunks of `set` with the targets the JIT saw, as a module with its data at `base`; resolves to a function
// that loads it and points those chunks' functions at it
const nt = +(process.env.NTARGETS || 64), q = () => new BigUint64Array(j.memory.buffer, TGT, sites.length * nt);
const seen = i => [...Array(nt).keys()].map(x => Number(q()[nt * i + x])).filter(Boolean);
// loads a lifted module (its functions at `tb` of the table) and points the functions of the chunks of `set` at it
// a module's table import's minimum: its own functions end there (wasm-ld puts them from --table-base up)
function tableMin(b) {
  let p = 8; const u = () => { let r = 0, s = 0, c; do { c = b[p++]; r += (c & 127) * 2 ** s; s += 7; } while (c & 128); return r; };
  const name = () => { const n = u(); p += n; };
  while (p < b.length) { const id = b[p++], n = u(), e = p + n; if (id != 2) { p = e; continue; }
    for (let c = u(); c--;) { name(); name(); const kind = b[p++];
      if (kind == 0) u(); else if (kind == 2 || kind == 1) { if (kind == 1) p++; const fl = b[p++], min = u(); if (fl & 1) u(); if (kind == 1) return min; }
      else if (kind == 3) p += 2; else { p++; u(); } }
    p = e; }
  return 0;
}
// `end`, when given, is where the table space kept for the module ends: the slots after it are others'
function load(f, set, tb, end, entries) {
  const b = readFileSync(f), need = tableMin(b), tbl = j.__indirect_function_table;
  if (end !== undefined && need > end) fail(`the lifted module needs the table up to ${need}, ${end - tb} slots were kept for it`);
  if (tbl.length < need) tbl.grow(need - tbl.length);
  const l = new WebAssembly.Instance(new WebAssembly.Module(b),
    { env: { memory: j.memory, __indirect_function_table: tbl, a_jit: j.jit, trap } }).exports;
  const slot = {}; for (const h of set) { const i = tbl.grow(1); tbl.set(i, l['h_' + h.toString(16)]); slot[h] = i; }
  // entries (a framework's module): the program that lifted it, its functions' entries and the chunk each is in there
  funcs.forEach((f, i) => { const c = entries ? entries.get(f) : chunkOf(f); if (set.has(c)) u32()[(TIER >> 2) + i] = slot[c]; });
}
// CACHE=dir keeps the last module lifted, keyed by a hash of the program, the JIT's module and the workload, as a
// browser would keep it in its storage: a later start with the same key loads it before the first run, and every run
// is lifted where it was hot last time, with no profile, lift or compile
const CACHE = process.env.CACHE && (mkdirSync(process.env.CACHE, { recursive: true }), process.env.CACHE + '/' +
  createHash('sha256').update(readFileSync(elf)).update(readFileSync(jf)).update(k + ' ' + (process.env.NOTARGETS || '')).digest('hex').slice(0, 16));
// SHARED: the framework's module has its functions at a fixed place in the table and its data at a fixed address, both
// kept for it in every program, so that it loads into the next one as it is; it is the next program's when the bytes
// of the framework's range are the same (a hash of them names it), and its functions are entered only at the entries
// the program that lifted it had in them
const SH = process.env.SHARED && process.env.SHARED_AT && process.env.SHARED_AT.split('-').map(x => parseInt(x, 16));
const SHTB = 1 << 15, SHEND = SHTB + 16384, SHBASE = BASE + (12 << 20), inSh = c => SH && c >= SH[0] && c < SH[1];
const SHKEY = SH && (mkdirSync(process.env.SHARED, { recursive: true }), process.env.SHARED + '/' + createHash('sha256')
  .update(image.subarray(SH[0], SH[1])).update(SH.join('-') + ' ' + nt + ' ' + (process.env.NOTARGETS || '')).digest('hex').slice(0, 16));
let shared = new Set();
if (SH) {
  const tbl = j.__indirect_function_table; if (tbl.length > SHTB) fail(`the JIT's table already reaches ${tbl.length}`);
  tbl.grow(SHEND - tbl.length);
  if (existsSync(SHKEY + '.json')) {
    const c = JSON.parse(readFileSync(SHKEY + '.json', 'utf8')), t = performance.now(); shared = new Set(c.set);
    load(SHKEY + '.wasm', shared, SHTB, SHEND, new Map(c.entries));
    console.log(`shared: ${shared.size} chunks of the framework, lifted by another program, load ${(performance.now() - t).toFixed(1)} ms`);
  }
}
// the lifter, started now (SERVE=0 leaves it out): it decodes the program and finds its functions while the first
// runs go on in the JIT, and then lifts what each tier-up asks for from there (its LIFTER_A64_SERVE), where a lifter
// started for each lift would do all of that again: most of the lift of a few chunks of a framework-sized program
const srv = process.env.SERVE == '0' ? null : (() => {
  const p = spawn(process.env.LIFTER || here + '../../target/release/lifter', [elf, dir + '/l.c'], {
    env: { ...process.env, LIFTER_A64_SERVE: '1', LIFTER_A64_JIT: '1', LIFTER_A64_NOSEGS: '1', LIFTER_A64_LOCALS: process.env.LIFTER_A64_LOCALS || '1',
      LIFTER_A64_NORET: process.env.LIFTER_A64_NORET || '1', LIFTER_A64_MAXT: process.env.LIFTER_A64_MAXT ?? '1000' },
    stdio: ['pipe', 'pipe', 'ignore'] });
  const waiting = []; let dead = false;
  createInterface({ input: p.stdout }).on('line', l => {
    if (l.startsWith('ready ')) return console.log(`lifter: analysed the program in ${l.slice(6)} ms, at the start`);
    if (l.startsWith('lifted ')) waiting.shift()(l == 'lifted 0');
  });
  // a lifter that is not there, or stopped: each lift runs its own (live-lift.sh)
  const gone = () => { dead = true; waiting.splice(0).forEach(ok => ok(false)); };
  p.on('error', gone); p.on('exit', gone); p.stdin.on('error', () => {});
  return { ask: (only, tg, out, ic, icp) => new Promise(ok => { if (dead) return ok(false); waiting.push(ok); p.stdin.write(`${only} ${tg} ${out} ${ic} ${icp}\n`); }),
    end: () => { p.removeAllListeners('exit'); p.stdin.end(); } };
})();
// IC=1 (with a re-tier): the tier-up's code keeps, at each br with two or more targets, the one it took by the return
// address of the call it is in (LIFTER_A64_ICPROF, at ICP), and the re-tier gets each call site whose br went to one
// target as an inline cache (LIFTER_A64_IC): the callee's lookup copied in and the method called directly, with LTO
// (below). Sends to 512 classes from 512 sites: frames of 1.8 ms after the re-tier, not 3.0, and a re-tier of 10 s,
// not 2; to 1,024, 4.1 to 6.6 ms, not 7.5 to 8.8, in 11 to 13 s, not 2.4 to 6.6; to 2,048, 10.3 to 14.5 ms, not 28
// to 29, in 32 s, not 18 to 21 (once V8 has optimized the frame, 5 to 10 s after the load). Off unless IC=1, for that
// compile
const IC = process.env.IC == '1';
function icsites() {
  const t = new BigUint64Array(j.memory.buffer, ICP, 2 * 32768), l = [];
  for (let i = 0; i < 32768; i++) if (t[2 * i] && t[2 * i + 1] > 1n) l.push(t[2 * i].toString(16) + ' ' + t[2 * i + 1].toString(16));
  return l;
}
function icfile(d) { const l = icsites(); writeFileSync(d + '/ic.txt', l.join('\n') + '\n'); return l.length; }
function lift(set, base, what, extra = new Map(), lto = 'full', fixed, nocross, ic) {
  const d = mkdtempSync(dir + '/l-');
  const icn = ic == 'use' ? icfile(d) : 0, icenv = ic == 'use' ? { LIFTER_A64_IC: d + '/ic.txt' } : ic == 'prof' ? { LIFTER_A64_ICPROF: ICP.toString(16) } : {};
  writeFileSync(d + '/hot.txt', [...set].map(x => x.toString(16)).join('\n') + '\n');
  writeFileSync(d + '/targets.txt', process.env.NOTARGETS ? '' : sites.map((s, i) => [s, ...seen(i), ...(extra.get(i) || [])]).filter(l => l.length > 1)
    .map(l => l.map(x => x.toString(16)).join(' ')).join('\n') + '\n');
  // the table space for its functions, kept now: another module's slots may be taken while it compiles. About a
  // function a chunk, and the runtime's
  const t1 = performance.now(), tbl = j.__indirect_function_table, tb = fixed ? SHTB : tbl.length, end = fixed ? SHEND : tb + 1024 + 4 * set.size;
  if (!fixed) tbl.grow(end - tb);
  // the lift and clang run in another process while the runs go on (ASYNC), or before the next run; the module is
  // loaded, and the hot functions pointed at it, between two runs
  const c = srv && (mkdirSync(d + '/c'), srv.ask(d + '/hot.txt', d + '/targets.txt', d + '/c', icenv.LIFTER_A64_IC || '-', icenv.LIFTER_A64_ICPROF || '-'));
  return Promise.resolve(c).then(served => new Promise((ok, no) => execFile(here + 'live-lift.sh', [elf, d + '/hot.txt', d + '/targets.txt',
    d + '/lifted.wasm', String(base), String(tb)], { env: { ...process.env, ...icenv, LIVE_LTO: process.env.LIVE_LTO || lto, ...(nocross ? { LIVE_CROSS: '0' } : {}), ...(served ? { LIVE_C: d + '/c' } : {}) } }, (e, out, err) => { process.stderr.write(err); e ? no(e) : ok(() => {
    const t2 = performance.now(); if (!fixed) load(d + '/lifted.wasm', set, tb, end);
    if (fixed) { copyFileSync(d + '/lifted.wasm', SHKEY + '.wasm');
      writeFileSync(SHKEY + '.json', JSON.stringify({ set: [...set], entries: funcs.filter(f => set.has(chunkOf(f))).map(f => [f, chunkOf(f)]) })); }
    else if (CACHE) { copyFileSync(d + '/lifted.wasm', CACHE + '.wasm'); writeFileSync(CACHE + '.json', JSON.stringify({ set: [...set], tb })); }
    const tl = readFileSync(d + '/targets.txt', 'utf8').split('\n').filter(Boolean);
    console.log(`${what}: ${set.size} chunks, ${tl.reduce((n, l) => n + l.split(' ').length - 1, 0)} call targets at ${tl.length} sites${icn ? `, ${icn} inline caches` : ''}, lift and compile ${(t2 - t1).toFixed(0)} ms, load ${(performance.now() - t2).toFixed(1)} ms`);
  }); })));
}
// QUICK (on with ASYNC unless QUICK=0): the first lift compiles each file on its own, with no LTO (about half the
// time: the lift is in sooner), and the re-tier, which then always comes, with LTO, as fast as a first lift with it
const QUICK = !!process.env.ASYNC && (process.env.QUICK ?? '1') != '0' && !!(process.env.RETIER ?? '1').match(/^[1-9]/);
// the re-tier (RETIER, above), its data 8 MB past the first module's
let retiered = !(process.env.RETIER ?? '1').match(/^[1-9]/) ? 'off' : '', after = [];
function retier() {
  const m = new BigUint64Array(j.memory.buffer, MISS, 2 * 65536), more = new Set(hot);
  for (let i = 0; i < 65536; i++) if (m[2 * i] && m[2 * i + 1] >= BigInt(process.env.RETIERMIN || 1000) &&
    Number(m[2 * i]) >= chunks[0]) more.add(chunkOf(Number(m[2 * i])));
  // and the code that kept calling into the lifted code through the JIT (live-glue.c's CROSS: by return address)
  const x = new BigUint64Array(j.memory.buffer, CROSS, 2 * 65536);
  for (let i = 0; i < 65536; i++) if (x[2 * i] && x[2 * i + 1] >= BigInt(process.env.RETIERMIN || 1000) &&
    Number(x[2 * i]) >= chunks[0]) more.add(chunkOf(Number(x[2 * i])));
  if (more.size == hot.size && !QUICK) { retiered = 'nothing to add'; return; }
  // the targets go to the hot sites whose profile filled up (three quarters of its slots or more): the lifted code
  // calls them directly there, as the others
  const ent = new Set(funcs), add = [];
  for (let i = 0; i < 65536; i++) if (m[2 * i + 1] >= BigInt(process.env.RETIERMIN || 1000) && ent.has(Number(m[2 * i]))) add.push(Number(m[2 * i]));
  const extra = new Map(); sites.forEach((s, i) => { if (hot.has(chunkOf(s)) && seen(i).length * 4 >= nt * 3) extra.set(i, add); });
  // with LTO unless it is big (LTOMAX chunks, default 256): 515 chunks, a frame of 512 sends among them, took 22 to 28 s
  // with it, 8 without, and the frame ran in 3.5 ms against 4.6 to 5.3; and with no count of the crossings into it
  // (live-glue.c's CROSS), as nothing is lifted after it
  // with inline caches, with LTO up to LTOMAXIC chunks (default 4096): it inlines the methods they call, which are in
  // other files (a frame of 512 sends: 1.8 ms with it, 2.7 without)
  const lto = more.size <= (IC && icsites().length ? +(process.env.LTOMAXIC || 4096) : +(process.env.LTOMAX || 256)) ? 'full' : 'none';
  retiered = 'lifting'; const p = lift(more, BASE + (8 << 20), 're-tier', extra, lto, false, true, IC && 'use'), fin = f => { f(); hot = more; retiered = 'done'; };
  if (process.env.ASYNC) p.then(f => { ready = () => fin(f); }, e => fail(e.message));
  else return p.then(fin);
}
if (CACHE && existsSync(CACHE + '.json')) {
  const c = JSON.parse(readFileSync(CACHE + '.json', 'utf8')), t = performance.now(); hot = new Set(c.set);
  load(CACHE + '.wasm', hot, c.tb); done = true; retiered = 'cached';
  console.log(`cached: ${hot.size} chunks, load ${(performance.now() - t).toFixed(1)} ms`);
}
let last = +runs;   // with ASYNC, the runs go on past `runs` until 20 have run lifted (a slow machine's compiler)
for (let r = 0; r < last; r++) {
  if (ready) { ready(); ready = null; done = true; }
  u32().fill(0, CNT >> 2, (CNT >> 2) + funcs.length);
  new Uint8Array(j.memory.buffer, GB, 16 << 20).set(image);
  const t0 = performance.now(), sum = BigInt.asUintN(64, j.run(BigInt(k))), d = performance.now() - t0;
  if (!process.env.QUIET) console.log(`run ${r + 1}: ${d.toFixed(1)} ms ${sum.toString(16)}` + (done ? '' : shared.size ? ' (JIT and the framework\'s module)' : ' (JIT)'));
  if (r) ms[+done].push(d); else if (process.env.QUIET) console.log(`first run: ${d.toFixed(1)} ms, ${done ? 'lifted' : 'in the JIT'}`);
  if (retiered == 'done') after.push(d);
  if (done && !retiered && ms[1].length == 5) await retier();
  if (r == 0) sum0 = sum; else if (sum != sum0) fail(`run ${r + 1}'s checksum differs`);
  const tiered = hot ? funcs.reduce((s, f, i) => s + (hot.has(chunkOf(f)) ? cnt(i) : 0), 0) : 0;
  if (process.env.ASYNC && r + 1 == last && (!done || ms[1].length < 20 || retiered == 'lifting' || (retiered == 'done' && after.length < 20)) &&
    last < 10 * runs) last++;
  if (r + 1 == last && !done) fail('the tier-up did not finish before the last run');
  if (done && r + 1 == last && tiered * 10 > before) fail(`the tiered functions were entered ${tiered} times, ${before} before`);
  if (process.env.ASYNC) await new Promise(setImmediate);   // lets the lift's end come in between runs
  if (r + 1 != +tierat || retiered == 'cached') continue;
  const min = +(process.env.MIN || 10000);
  hot = new Set(funcs.filter((f, i) => cnt(i) >= min).map(chunkOf));
  // SHARED: when what is hot is all in the framework's module already, there is nothing to lift
  if (![...hot].some(c => !shared.has(c)) && shared.size) { console.log("tier-up: nothing hot beyond the framework's module");
    hot = new Set([...shared].filter(c => chunks.includes(c))); before = Infinity; done = true; continue; }
  if (!hot.size) fail('nothing is hot');
  // and what the hot code calls through a blr or br, by the targets the JIT saw, however few times each was called:
  // the lifted code calls them directly, and each call into the JIT from lifted code copies the registers both ways
  if (!process.env.NOTARGETS) for (let n = 0; n != hot.size;) { n = hot.size;
    sites.forEach((s, i) => { if (hot.has(chunkOf(s))) for (const t of seen(i)) if (t >= chunks[0]) hot.add(chunkOf(t)); }); }
  // SHARED: the framework's module's chunks, which the JIT no longer counts, go into the program's own module with its
  // hot code (a call from one module to another goes through the JIT)
  for (const c of shared) if (chunks.includes(c)) hot.add(c);
  before = funcs.reduce((s, f, i) => s + (hot.has(chunkOf(f)) ? cnt(i) : 0), 0);
  const lifted = lift(hot, BASE, 'tier-up', new Map(), QUICK ? 'none' : 'full', undefined, undefined, IC && retiered != 'off' && 'prof'), t1 = performance.now();
  // SHARED: what is hot in the framework's range, with what the framework's module had, is also lifted into a module for the next program, in the background, and kept, not loaded here
  const sh = new Set([...shared, ...hot].filter(c => inSh(c) && chunks.includes(c)));   // this program's chunks
  if ([...sh].some(c => !shared.has(c))) lift(sh, SHBASE, 'the framework, for the next program', new Map(), 'full', true)
    .then(f => f(), e => fail(e.message));
  if (process.env.ASYNC) lifted.then(f => { ready = f; }, e => fail(e.message));
  else { (await lifted)(); done = true; }
}
if (!ms[0].length && ms[1].length > 1) console.log(`median: ${med(ms[1].slice(0, 20)).toFixed(1)} ms lifted from the start (runs 2 to ${Math.min(21, ms[1].length + 1)}), ` +
  `${med(ms[1].slice(ms[1].length >> 1)).toFixed(1)} ms the last ${ms[1].length - (ms[1].length >> 1)} runs`);
if (ms[0].length && ms[1].length > 1) console.log(`median: ${med(ms[0]).toFixed(1)} ms ${shared.size ? 'with the framework\'s module' : 'in the JIT'} (runs 2 to ${ms[0].length + 1}), ` +
  `${med(ms[1].slice(ms[1].length >> 1)).toFixed(1)} ms after the tier-up (the last ${ms[1].length - (ms[1].length >> 1)} runs)`);
if (retiered == 'done' && after.length > 1) console.log(`median after the re-tier: ${med(after.slice(after.length >> 1)).toFixed(1)} ms (the last ${after.length - (after.length >> 1)} runs)`);
srv?.end();
