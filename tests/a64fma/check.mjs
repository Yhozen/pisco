// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/check.mjs <cases> <cases64> <check.wasm> ...: each check.wasm (check.c built for wasm) on every
// single-precision case, and on every double one where it has check64, 1 MB at a time; prints "<wasm> <single or
// double> <cases> <differ>" a line and exits 1 if any differ
import { readFileSync } from 'fs';
import { leave } from '../../web/leave.mjs';
const [f32, f64, ...mods] = process.argv.slice(2); let bad = 0;
for (const m of mods) {
  const { instance: { exports: e } } = await WebAssembly.instantiate(readFileSync(m), { env: { now: () => 0 } });
  const buf = new Uint8Array(e.memory.buffer, e.buf.value, 1 << 20);
  for (const [kind, file, size, check] of [['single', f32, 16, e.check], ['double', f64, 32, e.check64]]) {
    if (!check) continue;
    const all = readFileSync(file); let n = 0, d = 0;
    for (let o = 0; o < all.length; o += 1 << 20) {
      const c = all.subarray(o, o + (1 << 20)); buf.set(c); new Int32Array(e.memory.buffer, e.first.value, 1)[0] = -1; const k = check(c.length / size);
      if (k && !d) { const i = new Int32Array(e.memory.buffer, e.first.value, 1)[0]; console.log(`${m}: ${kind} case ${n + i} differs: ${[...c.subarray(i * size, i * size + size)].map(x => x.toString(16).padStart(2, '0')).join('')}`); }
      d += k; n += c.length / size;
    }
    console.log(`${m} ${kind} ${n} ${d}`); bad += d;
  }
}
leave(bad ? 1 : 0);
