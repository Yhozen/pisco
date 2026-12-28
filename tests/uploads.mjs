// SPDX-License-Identifier: GPL-2.0-or-later
// tests/uploads.mjs: web/gpu/uploads.js, buffers' bytes through mapped buffers of the page's own in place of writeBuffer.
// A made-up device keeps WebGPU's order and its rules: a writeBuffer runs when called, copies at the submit, a buffer
// mapped or destroyed is refused in a submit, and a part's mapping comes back some time after the GPU has used it.
//   - 3,000 segments of writes of all sizes to a few buffers, over each other, some by writeBuffer itself after settle(),
//     buffers destroyed and made: at each submit every buffer holds what writeBuffer alone would have given
//   - each path is taken: a segment under the threshold, one over it, a write larger than a part, no part free
//   - the parts are used again: no more are made than `most`, and none is written while the GPU has it
//   - a lost device: the writes go on by writeBuffer
// And web/gpu/pieces.js, a segment sent in pieces: its commands in their order, at most so many passes a piece, each piece a
// submit of its own, the bytes written before it all with the first; the switch, and the devices it is on for by itself.
globalThis.GPUBufferUsage = { MAP_WRITE: 2, COPY_SRC: 4, COPY_DST: 8 }; globalThis.GPUMapMode = { WRITE: 2 };
const { uploads } = await import(new URL('../web/gpu/uploads.js', import.meta.url));
const { Pieces, piecesOf, encoderOf, PASSES, FRAMES } = await import(new URL('../web/gpu/pieces.js', import.meta.url));
const { leave } = await import(new URL('../web/leave.mjs', import.meta.url));
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; if (fails <= 20) console.log(`FAIL ${what}`); } };
let seed = 7; const rnd = (n) => ((seed = (Math.imul(seed, 1103515245) + 12345) & 0x7FFFFFFF) >>> 12) % n;

function madeUp() {
  const d = { lost: false, busy: [], made: 0, writes: 0, submits: 0 };
  d.createBuffer = ({ size, usage, mappedAtCreation }) => {
    const b = { size, usage, data: new Uint8Array(size), map: null, dead: false, busy: 0 }; if (usage & 2) d.made++;
    if (mappedAtCreation) b.map = new Uint8Array(size);
    b.getMappedRange = () => { if (!b.map) throw new Error('not mapped'); return b.map.buffer; };
    b.unmap = () => { if (!b.map) throw new Error('unmap of a buffer that is not mapped'); b.data.set(b.map); b.map.buffer.transfer(); b.map = null; };   // (transfer: what is written later throws)
    b.mapAsync = () => (d.lost ? Promise.reject(new Error('lost')) : new Promise((ok) => d.busy.push(() => { b.map = Uint8Array.from(b.data); ok(); })));
    return b;
  };
  d.createCommandEncoder = () => { const l = []; return { copyBufferToBuffer: (s, so, t, to, n) => { if ((so | to | n) & 3) check(false, 'a copy that is not of whole words'); l.push([s, so, t, to, n]); }, finish: () => l }; };
  d.queue = {
    writeBuffer: (b, off, buf, from, n) => { d.writes++; check(!b.dead, 'writeBuffer to a destroyed buffer'); b.data.set(new Uint8Array(buf, from, n), off); },
    submit: (lists) => { d.submits++; for (const l of lists) for (const [s, so, t, to, n] of l) { check(!s.map && !s.dead && !t.dead && !t.map, 'a submit with a buffer that is mapped or destroyed'); t.data.set(s.data.subarray(so, so + n), to); } },
  };
  d.gpuDone = async (k = d.busy.length) => { for (const f of d.busy.splice(0, k)) f(); await null; await null; await null; };
  return d;
}

const src = new SharedArrayBuffer(1 << 16), bytes = new Uint8Array(src); for (let i = 0; i < bytes.length; i++) bytes[i] = rnd(256);
{
  const d = madeUp(), up = uploads({ device: d, after: 4096, part: 16384, most: 5 }), S = 32768;
  const fresh = () => ({ gpu: d.createBuffer({ size: S, usage: 8 }), want: new Uint8Array(S) }); let all = Array.from({ length: 6 }, fresh);
  let under = 0, over = 0, large = 0, own = 0, gone = 0;
  for (let seg = 0; seg < 3000; seg++) {
    const w0 = up.stats.writes;
    for (let k = rnd(24); k > 0; k--) {
      const b = all[rnd(all.length)], n = 4 * (1 + rnd(rnd(12) ? 700 : 6000)), off = 4 * rnd((S - n) / 4 + 1), from = rnd(src.byteLength - n);
      b.want.set(bytes.subarray(from, from + n), off); large += n > 16384;
      if (rnd(40) === 0) { up.settle(); d.queue.writeBuffer(b.gpu, off, src, from, n); own++; } else if (!up.write(b.gpu, off, src, from, n)) d.queue.writeBuffer(b.gpu, off, src, from, n);
      bytes[from + rnd(n)] ^= 0x5A;   // (the app's memory goes on changing: what was written is what was there then)
      if (rnd(60) === 0) { const i = rnd(all.length); up.settle(); all[i].gpu.dead = true; all[i] = fresh(); gone++; }
    }
    if (up.stats.writes > w0) over++; else under++;
    up.submit([[]]);
    for (const [i, b] of all.entries()) check(Buffer.compare(b.gpu.data, b.want) === 0, `segment ${seg}: buffer ${i} is not what writeBuffer gives`);
    if (rnd(3)) await d.gpuDone(rnd(d.busy.length + 1));
  }
  check(under > 300 && over > 300 && large > 100 && own > 100 && gone > 100 && up.stats.full > 50, `each path is taken (under ${under}, over ${over}, large ${large}, own ${own}, gone ${gone}, full ${up.stats.full})`);
  check(d.made === 5 && up.stats.parts === 5, `${d.made} parts made, 5 at most`);
}
{ // the usual frame: nothing waits for a part, two are enough where the GPU is a frame behind
  const d = madeUp(), up = uploads({ device: d, after: 0, part: 16384 }), b = d.createBuffer({ size: 32768, usage: 8 });
  for (let f = 0; f < 200; f++) { for (let k = 0; k < 10; k++) up.write(b, 1024 * k, src, 0, 1024); const n = d.submits; up.submit([[]]); check(d.submits === n + 1, 'the copies go with the segment, in one submit'); if (f) await d.gpuDone(1); }
  check(d.made === 2 && d.writes === 0 && up.stats.settled === 0, `${d.made} parts for 200 frames, ${d.writes} by writeBuffer, ${up.stats.settled} settled`);
}
{ // a lost device: parts do not come back, and a write is the caller's again
  const d = madeUp(), up = uploads({ device: d, after: 0, part: 16384 }), b = d.createBuffer({ size: 32768, usage: 8 });
  check(up.write(b, 0, src, 0, 1024), 'taken before the loss'); d.lost = true; up.submit([[]]); await null; await null; await null;
  check(!up.write(b, 0, src, 0, 1024), 'not taken after the loss'); up.submit([[]]);
}
{ // a segment in pieces: what is recorded comes back in its order, each piece with the passes it may have
  const enc = () => { const l = []; const say = (k) => (...a) => { l.push([k, ...a]); return { end() {} }; }; return { beginRenderPass: say('render'), beginComputePass: say('compute'), copyBufferToBuffer: say('copy'), clearBuffer: say('clear'), copyBufferToTexture: say('to texture'), copyTextureToBuffer: say('from texture'), copyTextureToTexture: say('textures'), resolveQuerySet: say('resolve'), finish: () => l }; };
  const kinds = ['copyBufferToBuffer', 'clearBuffer', 'copyBufferToTexture', 'copyTextureToBuffer', 'copyTextureToTexture', 'resolveQuerySet'], isPass = (c) => c[0] === 'render' || c[0] === 'compute';
  for (const [passes, n] of [[20, 0], [20, 1], [20, 20], [20, 21], [20, 91], [1, 7], [3, 9]]) {
    const p = new Pieces({ createCommandEncoder: enc }, passes), one = enc(); let k = 0;
    for (let i = 0; i < n; i++) { for (const e of [p, one]) { e[kinds[i % 6]]('a', i, k); e[i % 4 ? 'beginRenderPass' : 'beginComputePass'](i).end(); e[kinds[(i + 1) % 6]]('b', i); } k++; }
    const l = p.finish(), sizes = l.map((c) => c.filter(isPass).length);
    check(JSON.stringify(l.flat()) === JSON.stringify(one.finish()), `${n} passes in pieces of ${passes}: every command, in its order`);
    check(l.length === Math.max(1, Math.ceil(n / passes)) && sizes.every((s, i) => s === (i < l.length - 1 ? passes : n - passes * (l.length - 1))), `${n} passes in pieces of ${passes}: ${sizes}`);
  }
  const d = madeUp(), up = uploads({ device: d, after: 0, part: 16384 }), b = d.createBuffer({ size: 32768, usage: 8 }), lists = [], submit = d.queue.submit; d.queue.submit = (l) => { lists.push(l.length); return submit.call(d.queue, l); };
  up.write(b, 0, src, 0, 1024); up.submit([[], [], []]); up.submit([[], []]);
  check(lists.join() === '2,1,1,1,1', `each piece a submit of its own, the copies before the first (${lists})`);
  const apple = { adapterInfo: { vendor: 'apple' }, createCommandEncoder: enc }, other = { adapterInfo: { vendor: 'google' }, createCommandEncoder: enc }, cuts = (dev, p, frame) => encoderOf(dev, p, frame) instanceof Pieces;
  const own = piecesOf(apple); check(own.passes === PASSES && !cuts(apple, own, 0), "an app that asks for no occlusion counts is not cut");
  own.counted = 100; check(cuts(apple, own, 100) && cuts(apple, own, 100 + FRAMES) && !cuts(apple, own, 101 + FRAMES), 'one that asks for some is, until it has not for some frames');
  own.passes = 0; check(!cuts(apple, own, 100), 'nor when it is turned off as it runs');
  for (const dev of [other, { createCommandEncoder: enc }]) { const p = piecesOf(dev); p.counted = 5; check(!cuts(dev, p, 5), "on by itself for Apple's GPUs only"); }
  for (const [dev, asked, passes] of [[apple, '0', 0], [other, '7', 7], [other, 'x', 0], [apple, '', PASSES]]) check(piecesOf(dev, asked).passes === passes, `&pieces=${asked}: ${passes}`);
  check(cuts(other, piecesOf(other, '7'), 0) && !cuts(apple, piecesOf(apple, '0'), 0), 'told so by the page, every list is cut, or none');
}
console.log(fails ? `${fails} of ${checks} checks failed` : `ok: ${checks} checks`);
leave(fails ? 1 : 0);
