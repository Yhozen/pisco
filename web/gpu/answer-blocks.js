// SPDX-License-Identifier: GPL-2.0-or-later
// What the GPU gave back, copied out of its mapped buffer: into memory that was used for that before. Gothic 1 Remake reads back 3.6 MB a
// frame on Direct3D 12. A new block for each is memory that a browser counts against the page's heap: with a full heap it collected garbage
// nearly all the time.
//   copy(range)   -> a Uint8Array with the range's bytes, at the start of its buffer, which may be longer
//   back(bytes)   they are not needed any more: the same block is given to a later copy
const SMALL = 1 << 16, KEPT = 8;   // (a small one is not worth it; more than KEPT at once are let go)
export function answerBlocks() {
  const free = [], ours = new WeakSet();
  return {
    copy(range) {
      const n = range.byteLength; if (n < SMALL) return new Uint8Array(range.slice(0));
      let at = -1; for (let i = 0; i < free.length; i++) if (free[i].byteLength >= n && (at < 0 || free[i].byteLength < free[at].byteLength)) at = i;
      const b = at < 0 ? new ArrayBuffer(2 ** Math.ceil(Math.log2(n))) : free.splice(at, 1)[0], out = new Uint8Array(b, 0, n); ours.add(b); out.set(new Uint8Array(range)); return out;
    },
    back(bytes) { const b = bytes?.buffer; if (b && ours.delete(b) && free.length < KEPT) free.push(b); },
  };
}
