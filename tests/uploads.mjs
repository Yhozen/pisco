// SPDX-License-Identifier: GPL-2.0-or-later
// tests/uploads.mjs: web/gpu/uploads.js, buffers' bytes through mapped buffers of the page's own in place of writeBuffer.
// A made-up device keeps WebGPU's order and its rules: a writeBuffer runs when called, copies at the submit, a buffer
// mapped or destroyed is refused in a submit, and a part's mapping comes back some time after the GPU has used it.
//   - 3,000 segments of writes of all sizes to a few buffers, over each other, some by writeBuffer itself after settle(),
//     buffers destroyed and made: at each submit every buffer holds what writeBuffer alone would have given
//   - each path is taken: a segment under the threshold, one over it, a write larger than a part, no part free
//   - the parts are used again: no more are made than `most`, and none is written while the GPU has it
//   - a lost device: the writes go on by writeBuffer
//   - what has ended (end()) is destroyed after the next submit, once the GPU is done with it, all of it asked for once, and
//     no copies are sent early for it; with no submit to come, so many wait at most
// And web/gpu/pieces.js, a segment sent in pieces: its commands in their order, at most so many passes a piece, each piece a
// submit of its own, the bytes written before it all with the first; the switch, and the devices it is on for by itself.
// And web/gpu/storage.js, a render target without the usage for a shader's writes until the first one: made again with it
// then, once, each level and layer copied; and with it from the start where all such targets so far were written.
//   - with a queue that takes many writes at once (the native host's): the same 3,000 segments, given in one call each
// And web/gpu/descs.js, the sets of descriptors found again by their words, in guest memory of both widths; and
// web/gpu/shader-store.mjs, translations kept for the next run: whole or not there, and those of another translator gone.
globalThis.GPUBufferUsage = { MAP_READ: 1, MAP_WRITE: 2, COPY_SRC: 4, COPY_DST: 8 }; globalThis.GPUMapMode = { WRITE: 2 };
const { uploads } = await import(new URL('../web/gpu/uploads.js', import.meta.url));
const { joinedSubmits } = await import(new URL('../web/gpu/joined.js', import.meta.url));
const { Pieces, piecesOf, encoderOf, PASSES, FRAMES } = await import(new URL('../web/gpu/pieces.js', import.meta.url));
const { lateStorage, FEW } = await import(new URL('../web/gpu/storage.js', import.meta.url));
const { descriptors, OLD } = await import(new URL('../web/gpu/descs.js', import.meta.url)), { shaderStoreIn, translatorIs } = await import(new URL('../web/gpu/shader-store.mjs', import.meta.url));
const fs = await import('node:fs'), os = await import('node:os'), path = await import('node:path');
const { leave } = await import(new URL('../web/leave.mjs', import.meta.url));
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; if (fails <= 20) console.log(`FAIL ${what}`); } };
let seed = 7; const rnd = (n) => ((seed = (Math.imul(seed, 1103515245) + 12345) & 0x7FFFFFFF) >>> 12) % n;

function madeUp() {
  const d = { lost: false, busy: [], made: 0, writes: 0, submits: 0, asked: 0 };
  d.createBuffer = ({ size, usage, mappedAtCreation }) => {
    const b = { size, usage, data: new Uint8Array(size), map: null, dead: false, busy: 0 }; if (usage & 2) d.made++;
    if (mappedAtCreation) b.map = new Uint8Array(size);
    b.destroy = () => { b.dead = true; };
    b.getMappedRange = () => { if (!b.map) throw new Error('not mapped'); return b.map.buffer; };
    b.unmap = () => { if (!b.map) throw new Error('unmap of a buffer that is not mapped'); b.data.set(b.map); b.map.buffer.transfer(); b.map = null; };   // (transfer: what is written later throws)
    b.mapAsync = () => (d.lost ? Promise.reject(new Error('lost')) : new Promise((ok) => d.busy.push(() => { b.map = Uint8Array.from(b.data); ok(); })));
    return b;
  };
  d.createCommandEncoder = () => { const l = []; return { copyBufferToBuffer: (s, so, t, to, n) => { if ((so | to | n) & 3) check(false, 'a copy that is not of whole words'); l.push([s, so, t, to, n]); }, finish: () => l }; };
  d.queue = {
    writeBuffer: (b, off, buf, from, n) => { d.writes++; check(!b.dead, 'writeBuffer to a destroyed buffer'); b.data.set(new Uint8Array(buf, from, n), off); },
    onSubmittedWorkDone: () => { d.asked++; return new Promise((ok, no) => d.busy.push(() => (d.lost ? no(new Error('lost')) : ok()))); },
    submit: (lists) => { d.submits++; for (const l of lists) for (const [s, so, t, to, n] of l) { check(!s.map && !s.dead && !t.dead && !t.map, 'a submit with a buffer that is mapped or destroyed'); t.data.set(s.data.subarray(so, so + n), to); } },
  };
  d.gpuDone = async (k = d.busy.length) => { for (const f of d.busy.splice(0, k)) f(); await null; await null; await null; };
  return d;
}

const src = new SharedArrayBuffer(1 << 16), bytes = new Uint8Array(src); for (let i = 0; i < bytes.length; i++) bytes[i] = rnd(256);
{
  const d = madeUp(), up = uploads({ device: d, after: 4096, part: 16384, most: 5, destroy: (b) => { check(!b.gpu.dead, 'destroyed once'); b.gpu.dead = true; } }), S = 32768;
  const fresh = () => ({ gpu: d.createBuffer({ size: S, usage: 8 }), want: new Uint8Array(S) }); let all = Array.from({ length: 6 }, fresh);
  let under = 0, over = 0, large = 0, own = 0, gone = 0;
  for (let seg = 0; seg < 3000; seg++) {
    const w0 = up.stats.writes;
    for (let k = rnd(24); k > 0; k--) {
      const b = all[rnd(all.length)], n = 4 * (1 + rnd(rnd(12) ? 700 : 6000)), off = 4 * rnd((S - n) / 4 + 1), from = rnd(src.byteLength - n);
      b.want.set(bytes.subarray(from, from + n), off); large += n > 16384;
      if (rnd(40) === 0) { up.settle(); d.queue.writeBuffer(b.gpu, off, src, from, n); own++; } else if (!up.write(b.gpu, off, src, from, n)) d.queue.writeBuffer(b.gpu, off, src, from, n);
      bytes[from + rnd(n)] ^= 0x5A;   // (the app's memory goes on changing: what was written is what was there then)
      if (rnd(60) === 0) { const i = rnd(all.length); if (gone % 2) up.end(all[i]); else { up.settle(); all[i].gpu.dead = true; } all[i] = fresh(); gone++; }
    }
    if (up.stats.writes > w0) over++; else under++;
    up.submit([[]]);
    for (const [i, b] of all.entries()) check(Buffer.compare(b.gpu.data, b.want) === 0, `segment ${seg}: buffer ${i} is not what writeBuffer gives`);
    if (rnd(3)) await d.gpuDone(rnd(d.busy.length + 1));
  }
  check(under > 300 && over > 300 && large > 100 && own > 100 && gone > 100 && up.stats.full > 50, `each path is taken (under ${under}, over ${over}, large ${large}, own ${own}, gone ${gone}, full ${up.stats.full})`);
  check(d.made === 5 && up.stats.parts === 5, `${d.made} parts made, 5 at most`);
}
{ // joined submits (web/gpu/joined.js): lists wait for each other and share the parts, and go at the 8th, at a writeBuffer, at a
  // question or after a while, in the middle of the next list's copies too. Every list reads what it would have read by itself
  const d = madeUp(); d.createTexture = () => ({ destroy() {} }); const own = d.queue.submit, j = joinedSubmits(d, 8), S = 32768, want = [], got = []; j.join(true);
  const up = uploads({ device: d, later: j.later, holds: j.holds, first: j.first, after: 4096, part: 16384, most: 6 }), bufs = [0, 1, 2].map(() => d.createBuffer({ size: S, usage: 8 })), ref = bufs.map(() => new Uint8Array(S));
  for (let n = 0; n < 3000; n++) {
    for (let k = rnd(12); k > 0; k--) {
      const b = rnd(3), size = 4 * (1 + rnd(rnd(8) ? 200 : 5000)), to = 4 * rnd((S - size) / 4), from = 4 * rnd((src.byteLength - size) / 4);
      if (!up.write(bufs[b], to, src, from, size)) d.queue.writeBuffer(bufs[b], to, src, from, size);
      ref[b].set(bytes.subarray(from, from + size), to);
      if (!rnd(40)) { j.send('test'); await d.gpuDone(); }   // (a submit that goes, and is done, while this list's copies are being written)
    }
    const b = rnd(3), o = 4 * rnd((S - 256) / 4), to = d.createBuffer({ size: 256, usage: 8 }); want.push(ref[b].slice(o, o + 256)); got.push(to);
    up.submit([[[bufs[b], o, to, 0, 256]]]);
    if (!rnd(6)) await d.gpuDone(rnd(3)); if (!rnd(300)) await new Promise((r) => setTimeout(r, 5));
  }
  j.send('end'); for (let i = 0; i < want.length; i++) check(Buffer.compare(Buffer.from(got[i].data), Buffer.from(want[i])) === 0, `joined: list ${i} read something else`);
  check(j.stats.asked >= 3000 && j.stats.sent < 0.75 * j.stats.asked && j.stats.for.full > 0 && j.stats.for.writeBuffer > 0, `joined: ${JSON.stringify(j.stats)}`);
}
{ // from the first submit that is refused each list goes alone: what is held goes, and nothing waits after
  const d = madeUp(); d.createTexture = () => ({ destroy() {} }); const sent = []; d.queue.submit = (l) => sent.push(l.length); const j = joinedSubmits(d, 8); j.join(true);
  for (let i = 0; i < 3; i++) d.queue.submit([i]); check(sent.length === 0 && j.holds(), 'joined: three lists wait'); j.apart(); d.queue.submit([3]); d.queue.submit([4]);
  check(`${sent}` === '1,1,1,1,1' && !j.holds(), `joined, apart: ${sent}`);
  j.join(true); d.queue.submit([5]); check(sent.length === 6 && !j.holds(), 'joined, apart: a later join(true) joins them again');
}
{ // and when they are not to be joined: a few lists a frame, and a list in pieces (web/gpu/pieces.js), each piece a submit of its own, before and after a time of joining
  const d = madeUp(); d.createTexture = () => ({ destroy() {} }); const sent = []; d.queue.submit = (l) => sent.push(l.length); const j = joinedSubmits(d, 32); let n = 0;
  const u = uploads({ device: d, later: j.later, holds: j.holds, first: j.first });
  const list = (passes) => { const e = encoderOf({ createCommandEncoder: () => ({ beginRenderPass() {}, finish: () => ({ n: n++ }) }) }, { passes: 20, always: true }, 0); for (let i = 0; i < passes; i++) e.beginRenderPass(); u.submit([e.finish()].flat()); };
  let told = 0; j.later(() => told++); check(told === 1, 'not joined: what waits for the lists is called at once');
  list(100); check(`${sent}` === '1,1,1,1,1' && !j.holds(), `not joined: five pieces went as ${sent}`);
  j.join(true); d.queue.submit([1]); d.queue.submit([2]); check(sent.length === 5 && j.holds(), 'joined: two lists wait'); j.later(() => told++); check(told === 1, 'joined: it is called before they went');
  j.join(false); check(`${sent.slice(5)}` === '2' && told === 2 && !j.holds(), `no longer joined: ${sent.slice(5)}, ${told}`); list(40); check(`${sent.slice(6)}` === '1,1', `no longer joined: two pieces went as ${sent.slice(6)}`);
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
{ // what has ended: destroyed when the GPU is done with the submit after it, asked for once a submit
  const d = madeUp(), dead = [], up = uploads({ device: d, after: 0, part: 16384, many: 64, destroy: (b) => { b.dead = true; dead.push(b); } }), make = () => d.createBuffer({ size: 32768, usage: 8 });
  const l = Array.from({ length: 5 }, make); for (const b of l) { up.write(b, 0, src, 0, 1024); up.end(b); }
  check(d.submits === 0 && d.asked === 0 && !dead.length, 'nothing is sent, asked or destroyed for it before the next submit');
  up.submit([[]]); check(d.submits === 1 && d.asked === 1 && up.stats.settled === 0 && !dead.length, `5 ended: ${d.submits} submit, asked ${d.asked} times, ${dead.length} destroyed before the GPU is done`);
  await d.gpuDone(); check(dead.length === 5 && l.every((b, i) => dead[i] === b), `${dead.length} of 5 destroyed when it is done`);
  up.submit([[]]); check(d.asked === 1, 'nothing ended, nothing asked');
  for (let i = 0; i < 64; i++) { const b = make(); if (i === 9) up.write(b, 0, src, 0, 1024); up.end(b); }
  check(d.asked === 2 && d.submits === 3 && up.stats.settled === 1, `64 with no submit: asked ${d.asked - 1} times, the copies that waited sent first`); await d.gpuDone(); check(dead.length === 69, 'and destroyed');
  up.end(make()); d.lost = true; up.submit([[]]); await d.gpuDone(); check(dead.length === 70, 'a lost device: destroyed all the same');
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
{ // a render target a shader may write: without the usage for it until one does
  globalThis.GPUTextureUsage = { COPY_SRC: 1, COPY_DST: 2, TEXTURE_BINDING: 4, STORAGE_BINDING: 8, RENDER_ATTACHMENT: 16 };
  const device = { createTexture: (d) => ({ d }) }, copies = [], enc = { copyTextureToTexture: (s, t, z) => copies.push([s.texture, s.mipLevel, t.texture, t.mipLevel, `${z.width}x${z.height}x${z.depthOrArrayLayers}`]) };
  const target = (late, width, height, layers = 1, mips = 1, dimension = '2d') => { const r = { views: new Map([[0, 'old']]), made: { size: { width, height, depthOrArrayLayers: layers }, format: 'rgba16float', usage: 31, mipLevelCount: mips, sampleCount: 1, dimension, viewFormats: [] } }; late.made(r); r.gpu = device.createTexture(r.made); return r; };
  const late = lateStorage(device), r = target(late, 8, 4, 6, 3), was = r.gpu;
  check(was.d.usage === 23 && r.unstored, 'made without the usage, and only without that');
  check(late.written(r, enc) === was && r.gpu !== was && r.gpu.d.usage === 31 && r.made.usage === 31 && !r.unstored && r.views.size === 0, 'at the first write another one with it, no view of the old kept');
  check(copies.every((c) => c[0] === was && c[2] === r.gpu && c[1] === c[3]) && copies.map((c) => c[4]).join() === '8x4x6,4x2x6,2x1x6', `each level with all its layers: ${copies.map((c) => c[4])}`);
  copies.length = 0; late.written(target(late, 8, 8, 4, 3, '3d'), enc); check(copies.map((c) => c[4]).join() === '8x8x4,4x4x2,2x2x1', `a 3D texture's levels are less deep: ${copies.map((c) => c[4])}`);
  for (let i = 0; i < FEW; i++) { const t = target(late, 16, 16); check(t.unstored, `target ${i} of a size is made without`); late.written(t, enc); }
  check(!target(late, 16, 16).unstored && target(late, 16, 16).gpu.d.usage === 31, 'all of a size written: the next have it at once'); check(target(late, 32, 16).unstored, 'those of another size have not');
  const some = lateStorage(device); for (let i = 0; i < 9; i++) { const t = target(some, 16, 16); check(t.unstored, `one never written: target ${i} is made without`); if (i) some.written(t, enc); }
  check(some.stats.without === 9 && some.stats.again === 8, 'counted'); check(target(lateStorage(device, false), 8, 8).gpu.d.usage === 31, '&storage=made: with it from the start');
}
{ // a queue that takes many writes at once: at their place among the submits, in as few calls as there are submits
  const d = madeUp(), S = 32768, by = []; let calls = 0, soon = 0; const submit = d.queue.submit; d.queue.submit = (l, s) => { soon += !!s; submit(l); };
  d.queue.writeBuffers = (to, given) => { calls++; for (let k = 0; k < to.length; k += 4) { const [id, off, at, n] = to.subarray(k, k + 4); check(!by[id].dead, 'a write of a destroyed buffer'); by[id].data.set(given.subarray(at, at + n), off); } };
  const up = uploads({ device: d, part: 65536, many: 64, destroy: (b) => { check(!b.gpu.dead, 'destroyed once'); b.gpu.dead = true; } });
  const fresh = () => { const gpu = d.createBuffer({ size: S, usage: 8 }); gpu.id = by.length; by.push(gpu); return { gpu, want: new Uint8Array(S) }; }, all = Array.from({ length: 6 }, fresh); let large = 0, wrote = 0;
  for (let seg = 0; seg < 3000; seg++) {
    for (let k = rnd(24); k > 0; k--) {
      const b = all[rnd(all.length)], big = rnd(300) === 0, n = big ? S : 4 * (1 + rnd(700)), off = big ? 0 : 4 * rnd((S - n) / 4 + 1), from = 4 * rnd((src.byteLength - n) / 4 + 1); wrote++;
      b.want.set(bytes.subarray(from, from + n), off); if (!up.write(b.gpu, off, src, from, n)) { large++; d.queue.writeBuffer(b.gpu, off, src, from, n); } bytes[from + rnd(n)] ^= 0x5A;
      if (rnd(60) === 0) { const i = rnd(all.length); up.end(all[i]); all[i] = fresh(); }
    }
    up.submit([[]], seg % 3 === 0); for (const [i, b] of all.entries()) check(Buffer.compare(b.gpu.data, b.want) === 0, `many at once, segment ${seg}: buffer ${i}`);
    if (rnd(3)) await d.gpuDone(rnd(d.busy.length + 1));
  }
  check(!large && up.stats.writes === wrote && calls < 3600 && calls > 2000 && soon === 1000 && d.made === 0, `${wrote} writes in ${calls} calls, ${large} not taken, ${soon} submits the app waits for, ${d.made} mapped buffers`);
  check(!up.write(all[0].gpu, 0, src, 0, 65540) && up.stats.full === 1, 'more than a part is not taken');
}
for (const wide of [false, true]) { // sets of descriptors: 24 of three tables, eight words each
  const m = wide ? new WebAssembly.Memory({ initial: 64n, maximum: 262144n, shared: true, address: 'i64' }) : new WebAssembly.Memory({ initial: 64, maximum: 65536, shared: true }), said = [], d = descriptors(m, wide, (l) => said.push(l)), w64 = wide ? 'wasm64' : 'wasm32';
  if (!d) { check(false, `${w64}: ${said}`); continue; }
  const g = new Uint32Array(m.buffer), n = 24, of = Array.from({ length: n }, (_, k) => [k % 3, 32 * k]), r = d.room(3, of), r2 = d.room(3, of), w = d.words();
  const seat = (x) => { for (const q of [r, r2]) for (let t = 0; t < 3; t++) w[q.bases / 4 + 2 * t] = x + 1024 * t; }, find = (q = r, s = 7) => d.find(q.at, n, s), is = (got, want, what) => check(got === want, `${w64}: ${what}: ${got}, not ${want}`);
  const fill = (x, s) => { for (let k = 0; k < n; k++) for (let j = 0; j < 8; j++) g[(x + 1024 * (k % 3) + 32 * k) / 4 + j] = Math.imul(s * 31 + 8 * k + j, 0x12345679); };
  fill(4096, 1); fill(12288, 1); fill(20480, 2); seat(4096); is(find(), -1, 'not there yet'); d.add(r.at, n, 11); is(find(), 11, 'found'); seat(12288); is(find(), 11, 'the same words elsewhere');
  is(find(r2), -1, "another pipeline's places"); is(find(r, 8), -1, 'another seed'); seat(20480); is(find(), -1, 'other words'); d.add(r.at, n, 12); is(find(), 12, 'added'); g[(20480 + 2048 + 32 * 23) / 4 + 7] ^= 1; is(find(), -1, 'the last word changed');
  seat(4096); d.turn(); is(find(), 11 + OLD, 'one of the older'); d.add(r.at, n, 3); is(find(), 3, 'and new again'); d.turn(); d.turn(); is(find(), -1, 'gone after two turns');
  let many = 0, wrong = 0; while (!d.full()) { fill(4096, 1000 + many); wrong += d.find(r.at, n, 0) !== -1; d.add(r.at, n, many++); } for (let i = 0; i < many; i++) { fill(4096, 1000 + i); wrong += d.find(r.at, n, 0) !== i; }
  check(many > 10000 && !wrong, `${w64}: ${many} sets, ${wrong} of them wrong`);
}
{ // translations kept
  const at = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-store-')), is = translatorIs(), other = '0123456789abcdef', a = shaderStoreIn(at, other); await a.put('aa', { code: 'old', info: {} }); fs.writeFileSync(path.join(at, 'own.txt'), 'x');
  const s = shaderStoreIn(at, is); check(/^[0-9a-f]{16}$/.test(is) && is === translatorIs() && !fs.existsSync(path.join(at, other)) && fs.existsSync(path.join(at, 'own.txt')), "another translator's are deleted, and nothing else");
  check(await s.get('aa') === null, 'none there'); await s.put('aa', { code: 'fn f() {}', info: { stage: 'compute' } }); const got = await shaderStoreIn(at, is).get('aa'); check(got?.code === 'fn f() {}' && got.info.stage === 'compute', 'kept for the next run');
  fs.writeFileSync(path.join(at, is, 'bb.json'), '{}'); fs.writeFileSync(path.join(at, is, 'bb.wgsl.part'), 'fn'); check(await s.get('bb') === null, 'one half written is not there');
  const lib = path.join(at, 'own.txt'); check(translatorIs([lib]) !== is, "the library's bytes are part of its name"); fs.rmSync(at, { recursive: true });
}
console.log(fails ? `${fails} of ${checks} checks failed` : `ok: ${checks} checks`);
leave(fails ? 1 : 0);
