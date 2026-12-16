// SPDX-License-Identifier: GPL-2.0-or-later
// node ab.mjs rounds a.wasm b.wasm ...: each workload (KS, default all) in each module, a fresh instance a run, the
// modules in turn; prints each one's median ms, and fails when the modules' checksums for a workload differ
import { readFileSync } from 'fs';
const [rounds, ...files] = process.argv.slice(2); const ks = (process.env.KS || '0 1 2 3 4 5 6').split(' ');
const mods = await Promise.all(files.map(f => WebAssembly.compile(readFileSync(f))));
const t = {}, sums = {};
for (let r = 0; r < +rounds; r++) for (const k of ks) for (let i = 0; i < files.length; i++) {
  const inst = await WebAssembly.instantiate(mods[i], { env: { trap: pc => { throw new Error('trap ' + pc.toString(16)); }, now: () => performance.now() } });
  inst.exports.setup(); const t0 = performance.now(); const s = inst.exports.run(BigInt(k)); const d = performance.now() - t0;
  ((t[k] ??= {})[i] ??= []).push(d); const h = BigInt.asUintN(64, s).toString(16); ((sums[k] ??= {})[h] = 1);
}
const med = a => { a = [...a].sort((x, y) => x - y); return a[a.length >> 1]; };
const names = ['fib', 'fnv', 'sort', 'float', 'gather', 'objc', 'virt']; let bad = 0;
console.log('ms        ' + files.map(f => f.padStart(16)).join('') + '   checksums');
for (const k of ks) { const n = Object.keys(sums[k]).length; bad += n > 1;
  console.log((names[k] ?? k).padEnd(10) + files.map((_, i) => med(t[k][i]).toFixed(1).padStart(16)).join('') + '   ' + (n == 1 ? 'same' : n + ' differ')); }
process.exit(bad ? 1 : 0);
