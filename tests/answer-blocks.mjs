// SPDX-License-Identifier: GPL-2.0-or-later
// web/gpu/answer-blocks.js: what is copied stays as it is until it is given back, whatever is copied meanwhile, and the memory is used again
import { answerBlocks } from '../web/gpu/answer-blocks.js';
const p = answerBlocks(), out = [], big = new Set(); let seed = 7, problem = null; const rnd = (n) => (seed = (seed * 1103515245 + 12345) >>> 0) % 65521 % n;
for (let i = 0; i < 20000 && !problem; i++) {
  if (out.length < 6 && rnd(2)) { const n = 1 + rnd(300) * 1000, v = i & 255, b = p.copy(new Uint8Array(n).fill(v).buffer); if (b.length !== n || b.byteOffset) problem = `a copy of ${n} bytes has ${b.length} at ${b.byteOffset}`; if (n >= 65536) big.add(b.buffer); out.push([b, v]); }
  else if (out.length) { const [b, v] = out.splice(rnd(out.length), 1)[0]; if (!b.every((x) => x === v)) problem = 'bytes written over while in use'; p.back(b); if (rnd(4) === 0) p.back(b); }   // (given back twice: once counts)
}
if (!problem && big.size > 40) problem = `${big.size} blocks made for large copies: they are not used again`;
console.log(problem ? `FAIL answer-blocks: ${problem}` : `PASS answer-blocks: 20,000 steps, ${big.size} large blocks made`); process.exit(problem ? 1 : 0);
