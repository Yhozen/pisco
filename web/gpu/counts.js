// SPDX-License-Identifier: GPL-2.0-or-later
// The samples of occlusion queries, for the page's back end and the null one: what a segment of a list asks of them
// (L_QUERY_BEGIN, the draws inside, L_QUERY_RESOLVE), in order, and the answers written to guest memory once the GPU's
// counts are read back. A query may count across submissions, be begun again in the list that asked for its answer, and
// its buffer be gone by then.

export class Counts {
  // g: guest memory (ring.js); find(id): a resource; wrote(r, offset, bytes)
  constructor(g, find, wrote) {
    Object.assign(this, { g, find, wrote }); this.sums = new Map();   // query -> samples since its begin
    this.ops = [];
  }
  // what the list asks, in its order. A draw's count is the k-th of its segment; -1: a draw that was skipped, which
  // counts as one sample seen (a count of 0 tells an app that the thing is hidden)
  begin(heap, index, goOn) { if (!goOn) this.ops.push([0, `${heap}/${index}`]); }
  draw(k, active) { this.ops.push([1, k, [...active]]); }
  resolve(heap, type, first, count, dst, offset) { this.ops.push([2, heap, type, first, count, dst, this.find(dst), offset]); }
  // the segment's, which is about to be sent
  take() { const ops = this.ops; this.ops = []; return ops; }
  // seen: the segment's counts (BigUint64Array); null: there are none to be had (the device was lost), each draw counts as seen
  write(ops, seen) {
    this.g.refresh();
    for (const o of ops) {
      if (o[0] === 0) this.sums.delete(o[1]);
      else if (o[0] === 1) { const n = o[1] < 0 || !seen ? 1n : seen[o[1]]; for (const q of o[2]) this.sums.set(q, (this.sums.get(q) ?? 0n) + n); }
      else {
        const [, heap, type, first, count, dst, r, offset] = o;
        // (a buffer that has ended since: its memory may be another's by now)
        if (!r?.backing || this.find(dst) !== r) continue;
        for (let i = 0; i < count; i++) { const n = this.sums.get(`${heap}/${first + i}`) ?? 0n; this.g.dv.setBigUint64(r.backing + offset + 8 * i, type === 1 && n ? 1n : n, true); }
        this.wrote(r, offset, 8 * count);
      }
    }
  }
}
