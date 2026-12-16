// SPDX-License-Identifier: GPL-2.0-or-later
// tools/aotjit/live.mjs elf jit.wasm chunks.txt k runs tierat: tiering up while the program runs. Runs workload k
// `runs` times in the JIT (a2w.py LIVE=1, which counts each function's entries and loops and keeps the blr and br
// targets it sees). After run `tierat` it reads that profile, lifts the hot chunks with the targets
// (live-lift.sh), loads the module into the same process, on the same memory and table, and points the hot
// functions' TIER words at its exports: the next run is lifted where it is hot, with no restart. Prints each run's ms
// and checksum, and the tier-up's own cost. Fails when a checksum differs from the first run's, when nothing is hot,
// or when the tiered functions are still entered about as often after the tier-up (their callers would still be in
// the JIT). MIN is the count that makes a function hot (default 10000); NOTARGETS=1 lifts without the targets;
// NTARGETS is the targets a site a2w.py was built to keep (default 64, as its own default)
import { readFileSync, writeFileSync, mkdtempSync } from 'fs';
import { execFileSync } from 'child_process';
import { tmpdir } from 'os';
const [elf, jf, cf, k, runs, tierat] = process.argv.slice(2);
const CNT = 280 << 20, TIER = 281 << 20, TGT = 279 << 20, BASE = 282 << 20, GB = 16 << 20;
const here = new URL('.', import.meta.url).pathname, dir = mkdtempSync(tmpdir() + '/live-');
const fail = m => { console.error('live.mjs: ' + m); process.exit(1); };
const trap = pc => { throw new Error('trap ' + pc.toString(16)); };
const j = (await WebAssembly.instantiate(readFileSync(jf), { env: { trap } })).instance.exports;
const hex = f => readFileSync(f, 'utf8').split(/\s+/).filter(Boolean).map(x => parseInt(x, 16));
const funcs = hex(jf + '.funcs'), sites = hex(jf + '.sites'), chunks = hex(cf).sort((a, b) => a - b);
const chunkOf = a => chunks.filter(c => c <= a).pop();
j.setup(); const u32 = () => new Uint32Array(j.memory.buffer), cnt = i => u32()[(CNT >> 2) + i];
// the workloads change their own data (objc's method caches fill up): each run starts from the program as loaded
const image = new Uint8Array(j.memory.buffer, GB, 16 << 20).slice();
let sum0, hot, before;
for (let r = 0; r < +runs; r++) {
  u32().fill(0, CNT >> 2, (CNT >> 2) + funcs.length);
  new Uint8Array(j.memory.buffer, GB, 16 << 20).set(image);
  const t0 = performance.now(), sum = BigInt.asUintN(64, j.run(BigInt(k))), d = performance.now() - t0;
  console.log(`run ${r + 1}: ${d.toFixed(1)} ms ${sum.toString(16)}` + (r < +tierat ? ' (JIT)' : ''));
  if (r == 0) sum0 = sum; else if (sum != sum0) fail(`run ${r + 1}'s checksum differs`);
  const tiered = hot ? funcs.reduce((s, f, i) => s + (hot.has(chunkOf(f)) ? cnt(i) : 0), 0) : 0;
  if (hot && r + 1 == +runs && tiered * 10 > before) fail(`the tiered functions were entered ${tiered} times, ${before} before`);
  if (r + 1 != +tierat) continue;
  const min = +(process.env.MIN || 10000);
  hot = new Set(funcs.filter((f, i) => cnt(i) >= min).map(chunkOf));
  if (!hot.size) fail('nothing is hot');
  before = funcs.reduce((s, f, i) => s + (hot.has(chunkOf(f)) ? cnt(i) : 0), 0);
  writeFileSync(dir + '/hot.txt', [...hot].map(x => x.toString(16)).join('\n') + '\n');
  const nt = +(process.env.NTARGETS || 64), q = new BigUint64Array(j.memory.buffer, TGT, sites.length * nt);
  writeFileSync(dir + '/targets.txt', process.env.NOTARGETS ? '' : sites.map((s, i) => [s, ...[...Array(nt).keys()].map(x => q[nt * i + x])
    .filter(Boolean)]).filter(l => l.length > 1).map(l => l.map(x => x.toString(16)).join(' ')).join('\n') + '\n');
  const t1 = performance.now(), tbl = j.__indirect_function_table, tb = tbl.length; tbl.grow(1024);
  execFileSync(here + 'live-lift.sh', [elf, dir + '/hot.txt', dir + '/targets.txt', dir + '/lifted.wasm', String(BASE), String(tb)], { stdio: 'inherit' });
  const t2 = performance.now();
  const l = (await WebAssembly.instantiate(readFileSync(dir + '/lifted.wasm'),
    { env: { memory: j.memory, __indirect_function_table: tbl, a_jit: j.jit, trap } })).instance.exports;
  const slot = {}; for (const h of hot) { const i = tbl.grow(1); tbl.set(i, l['h_' + h.toString(16)]); slot[h] = i; }
  funcs.forEach((f, i) => { if (hot.has(chunkOf(f))) u32()[(TIER >> 2) + i] = slot[chunkOf(f)]; });
  const tl = readFileSync(dir + '/targets.txt', 'utf8').split('\n').filter(Boolean);
  console.log(`tier-up: ${hot.size} chunks, ${tl.reduce((n, l) => n + l.split(' ').length - 1, 0)} call targets at ${tl.length} sites, lift and compile ${(t2 - t1).toFixed(0)} ms, load ${(performance.now() - t2).toFixed(1)} ms`);
}
