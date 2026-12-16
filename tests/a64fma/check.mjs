// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/check.mjs <cases> <check.wasm> ...: each check.wasm (check.c built for wasm) on every case, 65,536
// at a time; prints "<wasm> <cases> <differ>" a line and exits 1 if any differ
import { readFileSync } from 'fs';
const [cases, ...mods] = process.argv.slice(2); const all = readFileSync(cases); let bad = 0;
for (const m of mods) {
  const { instance: { exports: e } } = await WebAssembly.instantiate(readFileSync(m), { env: { now: () => 0 } });
  const buf = new Uint8Array(e.memory.buffer, e.buf.value, 16 << 16); let n = 0, d = 0;
  for (let o = 0; o < all.length; o += 16 << 16) {
    const c = all.subarray(o, o + (16 << 16)); buf.set(c); const k = e.check(c.length / 16);
    if (k && !d) { const i = new Int32Array(e.memory.buffer, e.first.value, 1)[0]; console.log(`${m}: case ${n + i} differs: ${[...new Uint32Array(c.buffer, c.byteOffset + i * 16, 4)].map(x => x.toString(16)).join(' ')}`); }
    d += k; n += c.length / 16;
  }
  console.log(`${m} ${n} ${d}`); bad += d;
}
process.exit(bad ? 1 : 0);
