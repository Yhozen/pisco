// SPDX-License-Identifier: GPL-2.0-or-later
// The samples of occlusion queries, for the page's back end and the null one: what a segment of a list asks of them
// (L_QUERY_BEGIN, the draws inside, L_QUERY_RESOLVE; L_TIMESTAMP), in order, and the answers written to guest memory once the GPU's
// counts are read back. A query may count across submissions, be begun again before its answer, and its
// buffer be gone by then. What a list writes to a buffer the app reads (GPU_RESOURCE_READ_LATE) comes home the same way
// and in the same order: `land`.
import { GPU } from './cmd.gen.js';
import { READ_LATE } from './sent.js';
import { timeOf } from './times.js';

export const EXECUTE_LATE = 0x80000000;   // (GPU_EXECUTE_LATE, rt/d3d12_cmd.h)
export const PART_DRAWS = 200;   // a late list is sent in parts of that many draws and more, where its targets change (backend.js; null.js)

export class Counts {
  // ring: the reader (ring.js), which says how far guest memory is written; find(id): a resource; wrote(r, offset, bytes)
  constructor(ring, find, wrote, atMost = GPU.ANSWERS_DUE) {
    this.atMost = atMost;
    Object.assign(this, { ring, g: ring.g, find, wrote }); this.sums = new Map();   // query -> samples since its begin
    this.last = Promise.resolve();   // the answers are written one after another, as they were asked; never rejected
    this.due = 0; this.late = 0; this.most = 0;   // (owed now; how many came after the page had read on; the most owed at once)
    this.owing = new Set(); this.homes = 0; this.landed = 0;   // (lists that owe a buffer's bytes, now and in all)
    this.ops = [];
  }
  line() { return this.late ? `gpu queries: the answers of ${this.late} lists written after the ring was read on, ${this.most} owed at once at most${this.landed ? `, ${this.landed} of them with bytes of buffers` : ''}` : ''; }
  // what the list asks, in its order. A draw's count is the k-th of its segment; -1: a draw that was skipped, which
  // counts as one sample seen (a count of 0 tells an app that the thing is hidden)
  begin(heap, index, goOn) { if (!goOn) this.ops.push([0, `${heap}/${index}`]); }
  draw(k, active) { this.ops.push([1, k, [...active]]); }
  resolve(heap, type, first, count, dst, offset) { this.ops.push([2, heap, type, first, count, dst, this.find(dst), offset]); }
  // mark: the GPU's time there (times.js), written like a count
  time(mark, dst, offset) { this.ops.push([3, mark, dst, this.find(dst), offset]); }
  // whether bytes are owed to a buffer that has one of these places, [address, bytes]
  owes(places) { for (const r of this.owing) for (const at of [r.backing, r.va]) if (at && places.some(([a, n]) => a < at + r.size && at < a + n)) return true; return false; }
  // the segment's, which is about to be sent
  take() { const ops = this.ops; this.ops = []; return ops; }
  // seen: the segment's counts (BigUint64Array); null: there are none to be had (the device was lost), each draw counts as seen
  write(ops, seen) {
    this.g.refresh();
    for (const o of ops) {
      if (o[0] === 0) this.sums.delete(o[1]);
      else if (o[0] === 1) { const n = o[1] < 0 || !seen ? 1n : seen[o[1]]; for (const q of o[2]) this.sums.set(q, (this.sums.get(q) ?? 0n) + n); }
      else if (o[0] === 3) {
        const [, mark, dst, r, offset] = o; if (!r?.backing || this.find(dst) !== r) continue;
        this.g.dv.setBigUint64(r.backing + offset, timeOf(mark), true); this.wrote(r, offset, 8);
      } else {
        const [, heap, type, first, count, dst, r, offset] = o;
        // (a buffer that has ended since: its memory may be another's by now)
        if (!r?.backing || this.find(dst) !== r) continue;
        for (let i = 0; i < count; i++) { const n = this.sums.get(`${heap}/${first + i}`) ?? 0n; this.g.dv.setBigUint64(r.backing + offset + 8 * i, type === 1 && n ? 1n : n, true); }
        this.wrote(r, offset, 8 * count);
      }
    }
  }
  // Written when `read` (a promise of the counts, or null) is there and every answer before it is: the ring says meanwhile
  // that guest memory is not written past the part of the record being run that asked (GPU_H_SETTLED; ring.js owe,
  // mark). At most `atMost` at a time (a page's: GPU_ANSWERS_DUE): the promise returned is for the caller to wait for, if there is one. (An answer stops being due when the ring stops
  // owing it, not a step before: a reader that came between the two waited on the ring for an answer no longer counted,
  // and asked for a 17th; the null back end's did, once it read Direct3D 9's records with no promise)
  // land: [its buffers, write()]: the bytes the list wrote to buffers, put into guest memory in the same order, before
  // the counts. Until then a buffer's `owed` is above 0: what is in guest memory of it is old. When the device is lost
  // nothing lands: guest memory stays as it is, and the app is told that it is settled (it does not wait for ever).
  // A count that goes to such a buffer (Direct3D 12's of a read back heap) is owed to it as its bytes are: a list after
  // it may copy there, or send the buffer's bytes around what it copies
  later(ops, read, land) {
    const owers = land ? [...land[0]] : []; for (const o of ops) if (o[0] === 2 && o[6]?.flags & READ_LATE) owers.push(o[6]);
    if (land) this.landed++; if (owers.length) this.homes++; for (const r of owers) { r.owed = (r.owed ?? 0) + 1; this.owing.add(r); }
    const put = (seen, there) => {
      if (owers.length) this.homes--; for (const r of owers) if (!--r.owed) this.owing.delete(r);
      if (land && there) land[1]();
      this.write(ops, seen);
    };
    this.late++; this.due++; if (this.due > this.most) this.most = this.due;
    this.last = Promise.all([read, this.last]).then(([seen]) => put(seen, true), () => put(null, false));
    this.ring.owe(this.last); const paid = () => { this.due--; }; this.last.then(paid, paid);
    return this.due >= this.atMost ? this.ring.paid() : undefined;
  }
}
