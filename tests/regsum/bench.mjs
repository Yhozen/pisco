// SPDX-License-Identifier: GPL-2.0-or-later
// bench.mjs <out dir> <fib n> <mix n>: checks every build against the lifted one, then times each (best of 5).
import { readFileSync } from 'node:fs';
import assert from 'node:assert/strict';
const [dir, fibN, mixN] = process.argv.slice(2);
const load = (name) => new WebAssembly.Instance(new WebAssembly.Module(readFileSync(`${dir}/${name}.wasm`)), {}).exports;
const lifted = ['lifted', 'split', 'locals', 'summarized', 'summarized-mv', 'wrapped-mv', 'abi', 'abi-mv', 'lifted-noinline', 'split-noinline', 'locals-noinline', 'summarized-noinline',
  'summarized-mv-noinline', 'wrapped-mv-noinline', 'abi-noinline', 'abi-mv-noinline'];
const mods = Object.fromEntries(lifted.map((n) => [n, load(n)]));
const compiled = load('compiled');
// what a lifted build leaves behind: rax, every register, the guest stack above the stack pointer it started at
const snap = (e, which, n) => {
  const r = BigInt.asUintN(64, e.run(which, BigInt(n)));
  const regs = [...new BigUint64Array(e.memory.buffer, e.state(), 16)];
  const stack = Buffer.from(new Uint8Array(e.memory.buffer, e.stack_base(), 1 << 18)).toString('hex');
  return { r, regs, stack };
};
for (const [which, ns] of [[0, [0, 1, 2, 3, 10, 20]], [1, [0, 1, 2, 1000, 12345]]]) for (const n of ns) {
  const want = snap(mods.lifted, which, n);
  for (const name of lifted.slice(1)) {
    const got = snap(mods[name], which, n);
    assert.equal(got.r, want.r, `${name} ${which} ${n}: rax`);
    assert.deepEqual(got.regs, want.regs, `${name} ${which} ${n}: registers`);
    assert.equal(got.stack, want.stack, `${name} ${which} ${n}: guest stack`);
  }
  const c = which ? compiled.loop_mix(BigInt(n)) : compiled.run_fib(n);
  assert.equal(BigInt.asUintN(64, BigInt(c)), want.r, `compiled ${which} ${n}`);
}
console.log('same rax, registers and guest stack as the lifted build: every build, fib(0..20) and mix(0..12345)');
const time = (f) => { let best = Infinity, r; for (let i = 0; i < 5; i++) { const t = performance.now(); r = f(); best = Math.min(best, performance.now() - t); } return [r, best]; };
const rows = [['compiled (rustc -> wasm32)', () => compiled.run_fib(+fibN), () => compiled.loop_mix(BigInt(mixN))],
  ...lifted.map((n) => [n, () => mods[n].run(0, BigInt(fibN)), () => mods[n].run(1, BigInt(mixN))])];
console.log(`${'build'.padEnd(28)} ${'fib(' + fibN + ') ms'.padStart(4)}  mix x${mixN} ms`);
for (const [name, fib, mix] of rows) {
  const [a, ta] = time(fib), [b, tb] = time(mix);
  console.log(`${name.padEnd(28)} ${ta.toFixed(1).padStart(10)}  ${tb.toFixed(1).padStart(10)}   ${BigInt.asUintN(64, BigInt(a)).toString(16)} ${BigInt.asUintN(64, BigInt(b)).toString(16)}`);
}
