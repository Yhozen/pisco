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
//
// A part is a buffer of 2 MiB. After its submit it is asked for again (mapAsync), and it is free when the GPU is done
// with it. With none free one more is made, up to `most`. Beyond that, and for a write larger than a part (those are
// cheap by writeBuffer), write() says no and the caller writes as before. The first `after` bytes of a segment are
// writeBuffer's: one that sends a few constants would pay more for the encoder and the mapping than it saves.
export const PART = 2 << 20, MOST = 16, AFTER = 64 << 10;

// spent: told the ms of each write taken (the log of long frames counts them with writeBuffer's)
export function uploads({ device, after = AFTER, part = PART, most = MOST, spent = null }) {
  const stats = { after, parts: 0, writes: 0, bytes: 0, full: 0, settled: 0 };   // (after: may be changed as it runs)
  const free = []; let used = [], cur = null, at = 0, enc = null, sent = 0, lost = false;
  const back = (x) => x.gpu.mapAsync(GPUMapMode.WRITE).then(() => { x.bytes = new Uint8Array(x.gpu.getMappedRange()); free.push(x); }, () => { lost = true; });   // (rejected: the device is lost)
  const make = () => {
    if (stats.parts >= most) return null;
    const gpu = device.createBuffer({ label: 'uploads', size: part, usage: GPUBufferUsage.MAP_WRITE | GPUBufferUsage.COPY_SRC, mappedAtCreation: true }); stats.parts++;
    return { gpu, bytes: new Uint8Array(gpu.getMappedRange()) };
  };
  // the copies that wait, as a command buffer to be submitted at once; their parts are the GPU's from here
  const take = () => { for (const x of used) { x.bytes = null; x.gpu.unmap(); } const c = enc.finish(); enc = null; cur = null; return c; };
  const again = () => { const l = used; used = []; for (const x of l) back(x); };
  const settle = () => { if (!enc) return; stats.settled++; device.queue.submit([take()]); again(); };
  const no = () => { settle(); return false; };
  return {
    stats, settle,
    // n bytes at `from` of an ArrayBuffer (or a shared one) to `off` of a buffer; off and n: multiples of 4.
    // false: not taken, the caller writes them itself, now
    write(gpu, off, buf, from, n) {
      if (!enc) { if ((sent += n) <= stats.after || lost) return false; }
      if (n > part) return no();
      if (!cur || at + n > part) { const x = free.pop() ?? make(); if (!x) { stats.full++; return no(); } used.push(cur = x); at = 0; }
      enc ??= device.createCommandEncoder({ label: 'uploads' });
      const t0 = spent ? performance.now() : 0;
      cur.bytes.set(new Uint8Array(buf, from, n), at); enc.copyBufferToBuffer(cur.gpu, at, gpu, off, n);
      if (spent) spent(performance.now() - t0);
      at += n; stats.writes++; stats.bytes += n;
      return true;
    },
    // the back end's submits, one for each command buffer of the list: what waits goes with the first
    submit(list) {
      sent = 0; const q = device.queue; if (enc) { q.submit([take(), list[0]]); again(); } else q.submit([list[0]]);
      for (let i = 1; i < list.length; i++) q.submit([list[i]]);
    },
  };
}
