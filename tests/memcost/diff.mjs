// SPDX-License-Identifier: GPL-2.0-or-later
// diff.mjs <diff.wasm>: MB a millisecond for comparing a buffer with its copy, copying it and hashing it, in wasm.
import { readFileSync } from 'node:fs';
const e = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(process.argv[2])), {}).exports;
const n = e.buf_n(), mb = n / (1 << 20), a = new Uint8Array(e.memory.buffer, e.buf_a(), n), b = new Uint8Array(e.memory.buffer, e.buf_b(), n);
for (let i = 0; i < n; i += 4096) a[i] = i >> 12;   // every page present
const time = (f) => { let best = Infinity; for (let i = 0; i < 7; i++) { const t = performance.now(); f(); best = Math.min(best, performance.now() - t); } return best; };
e.copy(n);
const rows = [['compare with a copy (64 bytes a step, simd128)', () => { if (e.diff(n) !== 0) throw new Error('equal buffers differ'); }],
  ['copy (memory.copy)', () => e.copy(n)], ['hash (FNV-1a, 8 bytes a step)', () => e.hash(n)]];
for (const [name, f] of rows) { const t = time(f); console.log(`${name.padEnd(48)} ${(t).toFixed(1).padStart(6)} ms for ${mb} MB   ${(mb / t).toFixed(1).padStart(5)} MB/ms`); }
a[12345678] ^= 1; if (e.diff(n) !== 64) throw new Error('a changed byte not found'); console.log('a changed byte is found');
