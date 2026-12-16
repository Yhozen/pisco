// SPDX-License-Identifier: GPL-2.0-or-later
// node hyb.mjs rounds name=file.wasm|name=lifted.wasm,jit.wasm ...: tools/perf/a64/ab.mjs for tools/aotjit/hybrid.sh's
// mixes. A plain module runs as ab.mjs runs it; a pair is the mix: the lifted module first (it owns the memory and
// the registers), then the JIT module (tools/aotjit/a2w.py with HYBRID) on that memory, its env.h_<hex> imports the
// lifted module's h_<hex> exports and env.hot its a_run, and a slot of the lifted module's table holds the JIT's jit
// export, where the lifted a_jit_fn points. Each workload (KS, default all but float) in each, a fresh instance a run,
// the modules in turn; prints each one's median ms and fails when the checksums for a workload differ.
// node hyb.mjs layout lifted.wasm: the lines a2w.py's HYBRID reads (G X SP VR, and FMAP: past the lifted heap base)
import { readFileSync } from 'fs';
const trap = pc => { throw new Error('trap ' + pc.toString(16)); };
if (process.argv[2] == 'layout') {
  const m = await WebAssembly.instantiate(await WebAssembly.compile(readFileSync(process.argv[3])), { env: { trap } });
  const e = m.exports; for (const n of ['G', 'X', 'SP', 'VR']) console.log(n, e[n].value);
  console.log('FMAP', (e.__heap_base.value + 15) & ~15); process.exit(0);
}
const [rounds, ...specs] = process.argv.slice(2); const ks = (process.env.KS || '0 1 2 4 5 6').split(' ');
const mods = await Promise.all(specs.map(async s => { const [n, f] = s.split('='); const [a, j] = f.split(',');
  return { n, a: await WebAssembly.compile(readFileSync(a)), j: j && await WebAssembly.compile(readFileSync(j)) }; }));
async function inst(m) {
  const a = (await WebAssembly.instantiate(m.a, { env: { trap, now: () => performance.now() } })).exports;
  if (!m.j) return a;
  const env = { trap, hot: a.a_run, memory: a.memory };
  for (const [n, f] of Object.entries(a)) if (n.startsWith('h_')) env[n] = f;
  const j = (await WebAssembly.instantiate(m.j, { env })).exports;
  const t = a.__indirect_function_table, i = t.grow(1); t.set(i, j.jit);
  new Uint32Array(a.memory.buffer)[a.a_jit_fn.value >> 2] = i;
  return { setup: a.setup, run: j.run };
}
const t = {}, sums = {};
for (let r = 0; r < +rounds; r++) for (const k of ks) for (let i = 0; i < mods.length; i++) {
  const e = await inst(mods[i]); e.setup(); const t0 = performance.now(); const s = e.run(BigInt(k)); const d = performance.now() - t0;
  ((t[k] ??= {})[i] ??= []).push(d); ((sums[k] ??= {})[BigInt.asUintN(64, s).toString(16)] = 1);
}
const med = a => { a = [...a].sort((x, y) => x - y); return a[a.length >> 1]; };
const names = ['fib', 'fnv', 'sort', 'float', 'gather', 'objc', 'virt']; let bad = 0;
console.log('ms        ' + mods.map(m => m.n.padStart(12)).join('') + '   checksums');
for (const k of ks) { const n = Object.keys(sums[k]).length; bad += n > 1;
  console.log((names[k] ?? k).padEnd(10) + mods.map((_, i) => med(t[k][i]).toFixed(1).padStart(12)).join('') + '   ' + (n == 1 ? 'same' : n + ' differ')); }
process.exit(bad ? 1 : 0);
