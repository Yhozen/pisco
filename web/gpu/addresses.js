// SPDX-License-Identifier: GPL-2.0-or-later
// Buffers by their addresses: which one an address is in, asked for every root view, constant buffer, vertex buffer and
// index buffer of a list, thousands of times a frame. The first addresses are numbers beside each other in one array,
// in order, so a search reads one or two lines of the cache and no object until it has its entry; a buffer made or
// destroyed is found by the same search (a level holds thousands, and looking through them one after another was a
// quarter of the page's time where a frame made and destroyed 200).
export class Addresses {
  constructor() { this.starts = new Float64Array(1024); this.entries = []; }   // (entries: [the first address, the one past the last, the resource])
  // how many begin at `va` or before it
  past(va) {
    const s = this.starts; let lo = 0, hi = this.entries.length;
    while (lo < hi) { const m = (lo + hi) >> 1; if (s[m] <= va) lo = m + 1; else hi = m; }
    return lo;
  }
  // the entry an address is in: of two that begin at the same address, the one made last (null: none)
  at(va) { const k = this.past(va); if (k === 0) return null; const e = this.entries[k - 1]; return va < e[1] ? e : null; }
  add(va, size, r) {
    const n = this.entries.length, k = this.past(va);
    if (n === this.starts.length) { const s = new Float64Array(2 * n); s.set(this.starts); this.starts = s; }
    this.starts.copyWithin(k + 1, k, n); this.starts[k] = va; this.entries.splice(k, 0, [va, va + size, r]);
  }
  // (va: the address it was added with)
  remove(va, r) {
    const n = this.entries.length; let k = this.past(va) - 1; while (k >= 0 && this.starts[k] === va && this.entries[k][2] !== r) k--;
    if (k < 0 || this.starts[k] !== va) return false;
    this.starts.copyWithin(k, k + 1, n); this.entries.splice(k, 1); return true;
  }
}
