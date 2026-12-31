// SPDX-License-Identifier: GPL-2.0-or-later
// tests/copied.mjs: web/gpu/copied.js, the bytes of a buffer of the GPU's known from the copies into it: when they are, and when they must
// be read back; and web/gpu/counts.js, owes: whose bytes a query's words wait for. The first is checked against a model of the buffer that every write is played on, with 20,000 writes and questions by chance.
import assert from 'node:assert/strict';
import { cameFrom, askedFor } from '../web/gpu/copied.js'; import { Counts } from '../web/gpu/counts.js';

const seq = (n, from = 0) => Uint8Array.from({ length: n }, (_, i) => from + i & 255), words = (b) => new Uint32Array(b.slice().buffer);
const wrote = (r) => { r.gpuWrites = (r.gpuWrites ?? 0) + 1; }, copy = (r, off, b) => { wrote(r); cameFrom(r, off, b?.length ?? 16, () => b); };
{ const r = {}; let read = 0; wrote(r); cameFrom(r, 0, 16, () => { read++; return seq(16); }); assert.equal(read, 0, 'nothing is kept of a buffer nobody asks'); assert.equal(askedFor(r, 0, 16), null); copy(r, 0, seq(16)); assert.deepEqual(askedFor(r, 0, 16), words(seq(16))); assert.deepEqual(askedFor(r, 4, 8), words(seq(8, 4))); assert.equal(askedFor(r, 4, 16), null, 'past what was copied');
  wrote(r); assert.equal(askedFor(r, 0, 16), null, 'a shader wrote'); copy(r, 32, seq(16)); assert.equal(askedFor(r, 0, 16), null, 'what was there before that write'); assert.deepEqual(askedFor(r, 32, 16), words(seq(16)));
  copy(r, 0, null); assert.equal(askedFor(r, 32, 16), null, 'a copy of bytes that are not known'); copy(r, 64, seq(16)); assert.equal(askedFor(r, 0, 16), null); assert.deepEqual(askedFor(r, 64, 16), words(seq(16))); }
{ const r = {}; askedFor(r, 0, 4); const b = seq(16); copy(r, 0, b); const w = askedFor(r, 0, 16); w[0] = 7; assert.deepEqual(askedFor(r, 0, 16), words(seq(16)), 'the answer is the asker\'s own'); }
let seed = 1; const any = (n) => (seed = Math.imul(seed, 1103515245) + 12345 >>> 0) % 65536 % n; const model = new Uint8Array(256), r = {}; let known = 0, asked = 0; askedFor(r, 0, 4);
for (let i = 0; i < 20000; i++) {
  const off = 4 * any(48), n = 4 * (1 + any(16)), what = any(20);
  if (what < 9) { const b = Uint8Array.from({ length: n }, () => any(256)); model.set(b, off); copy(r, off, b); } else if (what === 9) { model.fill(any(256), off, off + n); wrote(r); } else if (what === 10) { model.fill(any(256), off, off + n); wrote(r); cameFrom(r, off, n, () => null); }
  else { asked++; const w = askedFor(r, off, n); if (w) { known++; assert.deepEqual(new Uint8Array(w.buffer), model.slice(off, off + n)); } }
}
assert(known > asked / 20, `known ${known} of ${asked}`); assert(r.fromApp.list.length < 64);
{ // bytes owed to two buffers, one of them twice: a place in neither waits for nothing, and what has landed is owed no more
  const c = new Counts({ g: { refresh() {} }, owe() {} }, () => null, () => {}), a = { backing: 1000, size: 100 }, b = { backing: 5000, va: 90000, size: 16 }, go = []; const owe = (l) => c.later([], new Promise((r) => { go.push(r); }), [l, () => {}]);
  assert.equal(c.owes([[1000, 100]]), false); owe([a]); owe([a, b]);
  for (const [at, n, is] of [[1000, 4, true], [996, 4, false], [996, 5, true], [1099, 1, true], [1100, 8, false], [5000, 1, true], [90015, 1, true], [90016, 8, false], [2000, 8, false]]) assert.equal(c.owes([[at, n]]), is, `${at}, ${n}`);
  assert.equal(c.owes([[2000, 8], [1050, 8]]), true); go[0](); await new Promise((r) => setTimeout(r, 5)); assert.equal(c.owes([[1000, 4]]), true, 'the second time still'); go[1](); await new Promise((r) => setTimeout(r, 5)); assert.equal(c.owes([[1000, 4], [5000, 4]]), false); assert.equal(c.homes, 0);
}
console.log(`the bytes of a GPU's buffer from the copies into it: none that is not there, ${known} of ${asked} questions answered so`);
