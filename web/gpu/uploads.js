// SPDX-License-Identifier: GPL-2.0-or-later
// The bytes of buffers a segment sends, through mapped buffers of the page's own. queue.writeBuffer costs the page
// about half a millisecond a MiB when the writes are small and many. A buffer that stays mapped takes the
// same bytes by a plain copy, and the GPU copies them to where they go.
//
// The order is writeBuffer's: what is written here is there for all that is submitted later, and for nothing submitted
// before. The copies are recorded in an encoder of their own, and every submit of the back end goes through submit(),
// which puts them first. Two things writeBuffer allows need care, since the copies have not run yet:
//   - a writeBuffer to a buffer that has copies waiting would run before them;
//   - a buffer with copies waiting must not be destroyed.
// settle() submits what waits, by itself; then either is right. write() does so before it says no.
// What the app has ended goes to end(): it is destroyed once the GPU is done with the next submit, which takes the copies
// that wait too. All that ended before a submit is asked for once, not each by a promise of its own, and no copies are sent
// early for it. (`many` of them at most wait for a submit, should none come.)
//
// A part is a buffer of 2 MiB. After its submit it is asked for again (mapAsync), and it is free when the GPU is done
// with it (x.n: the bytes written to it, told to unmap(): the native host copies no more). With none free one more is made, up to `most`. Beyond that, and for a write larger than a part (those are
// cheap by writeBuffer), write() says no and the caller writes as before. The first `after` bytes of a segment are
// writeBuffer's: one that sends a few constants would pay more for the encoder and the mapping than it saves.
export const PART = 2 << 20, MOST = 64, AFTER = 64 << 10, MANY = 64;   // (MOST: a submit has a part of its own, and a frame of Gothic 1 Remake some 20 of them, with three frames under way)

//
// The native host's queue takes many writes at once and puts them at their place among the submits itself (native.mjs
// writeBuffers): there the bytes are gathered in memory of the page's, with nothing mapped, and given at the next submit.
//
// spent: told the ms of each write taken (the log of long frames counts them with writeBuffer's); destroy: given each thing
// that went to end(), once the GPU is done with it
// later(f): calls f once what was submitted has gone to the GPU's queue; holds(): whether some of it waits to go, which a
// writeBuffer would send (joined.js); first(f): f is called right before it goes. With it, the lists that wait together share a part:
// it stays mapped until they go
export function uploads({ device, later = (f) => f(), holds = () => false, first = null, after = AFTER, part = PART, most = MOST, many = MANY, spent = null, destroy = null }) {
  const stats = { after, parts: 0, writes: 0, bytes: 0, full: 0, settled: 0, ended: 0, asked: 0 };   // (after: may be changed as it runs)
  if (device.queue.writeBuffers) return gathered({ device, part, many, spent, destroy });
  const free = []; let used = [], cur = null, at = 0, enc = null, sent = 0, lost = false;
  const back = (x) => x.gpu.mapAsync(GPUMapMode.WRITE).then(() => { x.bytes = new Uint8Array(x.gpu.getMappedRange()); free.push(x); }, () => { lost = true; });   // (rejected: the device is lost)
  const make = () => {
    if (stats.parts >= most) return null;
    const gpu = device.createBuffer({ label: 'uploads', size: part, usage: GPUBufferUsage.MAP_WRITE | GPUBufferUsage.COPY_SRC, mappedAtCreation: true }); stats.parts++;
    return { gpu, bytes: new Uint8Array(gpu.getMappedRange()) };
  };
  // the copies that wait, as a command buffer to be submitted at once; their parts are the GPU's from here
  const mine = new Set();   // (the parts the open encoder copies from: theirs to keep when what was submitted before goes)
  const closed = () => { for (const x of used) if (x.bytes) { x.bytes = null; x.gpu.unmap(x.n); } cur = null; }, take = () => { if (!first) closed(); const c = enc.finish(); enc = null; return c; };
  const again = () => { if (first) return; const l = used; used = []; for (const x of l) back(x); };
  first?.(() => { if (!used.length) return; closed(); const l = enc ? used.filter((x) => !mine.has(x)) : used; used = enc ? [...mine] : []; later(() => { for (const x of l) back(x); }, true); });
  let ending = [];
  const ended = () => { if (!ending.length) return; const l = ending, go = () => { for (const x of l) destroy(x); }; ending = []; stats.asked++; later(() => device.queue.onSubmittedWorkDone().then(go, go)); };
  const settle = () => { if (!enc) return; stats.settled++; device.queue.submit([take()]); again(); };
  const no = () => { settle(); return false; };
  return {
    stats, settle,
    end(x) { stats.ended++; ending.push(x); if (ending.length >= many) { settle(); ended(); } },
    // n bytes at `from` of an ArrayBuffer (or a shared one) to `off` of a buffer; off and n: multiples of 4.
    // false: not taken, the caller writes them itself, now
    write(gpu, off, buf, from, n) {
      if (!enc) { if (((sent += n) <= stats.after && !holds()) || lost) return false; }
      if (n > part) return no();
      if (!cur || at + n > part) { const x = free.pop() ?? make(); if (!x) { stats.full++; return no(); } used.push(cur = x); at = 0; x.n = 0; }
      if (!enc) { enc = device.createCommandEncoder({ label: 'uploads' }); mine.clear(); } mine.add(cur);
      const t0 = spent ? performance.now() : 0;
      cur.bytes.set(new Uint8Array(buf, from, n), at); enc.copyBufferToBuffer(cur.gpu, at, gpu, off, n);
      if (spent) spent(performance.now() - t0);
      cur.n = at += n; stats.writes++; stats.bytes += n;
      return true;
    },
    // the back end's submits, one for each command buffer of the list: what waits goes with the first
    // soon: something waits for what this gives back (the native host's queue holds the others while the GPU has work)
    submit(list) {
      sent = 0; const q = device.queue; if (enc) { q.submit([take(), list[0]]); again(); } else q.submit([list[0]]);
      for (let i = 1; i < list.length; i++) q.submit([list[i]]);
      ended();
    },
  };
}

function gathered({ device, part, many, spent, destroy }) {
  const stats = { after: 0, parts: 1, writes: 0, bytes: 0, full: 0, settled: 0, ended: 0, asked: 0 };
  const bytes = new Uint8Array(part); let to = new Float64Array(4096), n = 0, at = 0, ending = [];
  const settle = () => { if (!n) return; device.queue.writeBuffers(to.subarray(0, 4 * n), bytes.subarray(0, at)); n = at = 0; };
  const ended = () => { if (!ending.length) return; const l = ending, go = () => { for (const x of l) destroy(x); }; ending = []; stats.asked++; device.queue.onSubmittedWorkDone().then(go, go); };
  return {
    stats, settle: () => { if (n) stats.settled++; settle(); },
    end(x) { stats.ended++; ending.push(x); if (ending.length >= many) { settle(); ended(); } },
    write(gpu, off, buf, from, size) {
      if (size > part) { stats.full++; settle(); return false; }
      if (at + size > part) settle();
      const t0 = spent ? performance.now() : 0;
      if (4 * n === to.length) { const l = new Float64Array(2 * to.length); l.set(to); to = l; }
      bytes.set(new Uint8Array(buf, from, size), at); const k = 4 * n++; to[k] = gpu.id; to[k + 1] = off; to[k + 2] = at; to[k + 3] = size; at += size;
      if (spent) spent(performance.now() - t0);
      stats.writes++; stats.bytes += size; return true;
    },
    submit(list, soon) { settle(); list.forEach((c, i) => device.queue.submit([c], soon && i === list.length - 1)); ended(); },
  };
}
