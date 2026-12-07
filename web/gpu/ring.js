// SPDX-License-Identifier: GPL-2.0-or-later
// Reads the front end's ring (rt/d3d12_cmd.h) in order, on a thread that must not block (the page's main
// thread, Node's supervisor): it waits with Atomics.waitAsync and hands each record to `handle`, which may be
// async; a record is consumed (its room given back) once `handle` resolves.
import { GPU } from './cmd.gen.js';

// Guest addresses are numbers (exact to 2^53). `wide`: a 64-bit memory (wasm64): an address is all its bits; in a 32-bit
// one only the low 32 name a byte, as the runtime's GP() reads it (the console's tags above them are dropped).
// Typed-array indices are numbers too, so a word's index is a / 4, never a >>> 2 (which wraps an address past 4 GiB).
export class Guest {
  constructor(memory, wide = false) { this.memory = memory; this.wide = wide; this.refresh(); }
  refresh() {
    if (this.buf === this.memory.buffer) return;
    this.buf = this.memory.buffer;
    this.u8 = new Uint8Array(this.buf); this.u32 = new Uint32Array(this.buf); this.i32 = new Int32Array(this.buf);
    this.f32 = new Float32Array(this.buf); this.dv = new DataView(this.buf);
  }
  // an address as the runtime's GP() reads it
  gp(a) { return this.wide ? a : a >>> 0; }
  // an address from its two words (rt/d3d12_cmd.h): lo, hi
  addr(lo, hi = 0) { return this.wide ? (hi >>> 0) * 4294967296 + (lo >>> 0) : lo >>> 0; }
  u64(a) { this.refresh(); return this.dv.getBigUint64(a, true); }
  bytes(a, n) { this.refresh(); return this.u8.subarray(a, a + n); }
  copy(a, n) { return this.bytes(a, n).slice(); }
  str(a) { this.refresh(); let e = a; while (this.u8[e]) e++; return new TextDecoder().decode(this.u8.slice(a, e)); }
}

export class Ring {
  constructor(memory, addr, wide = false) {
    this.g = new Guest(memory, wide); this.addr = addr; this.h = addr / 4;
    this.data = addr + 4 * GPU.H_WORDS; this.size = GPU.RING_BYTES;
  }
  word(i) { this.g.refresh(); return Atomics.load(this.g.i32, this.h + i) >>> 0; }
  set(i, v) { this.g.refresh(); Atomics.store(this.g.i32, this.h + i, v | 0); Atomics.notify(this.g.i32, this.h + i); }
  // the epoch wakes every thread that waits on a fence or a present
  bump() { this.g.refresh(); Atomics.add(this.g.i32, this.h + GPU.H_EPOCH, 1); Atomics.notify(this.g.i32, this.h + GPU.H_EPOCH); }
  async waitEpoch(ms = 50) { const e = Atomics.load(this.g.i32, this.h + GPU.H_EPOCH); const r = Atomics.waitAsync(this.g.i32, this.h + GPU.H_EPOCH, e, ms); if (r.async) await r.value; }
  async run(handle) {
    for (;;) {
      const head = this.word(GPU.H_HEAD); let tail = this.word(GPU.H_TAIL);
      if (head === tail) { const r = Atomics.waitAsync(this.g.i32, this.h + GPU.H_HEAD, head | 0, 1000); if (r.async) await r.value; continue; }
      const pos = tail % this.size, at = this.data + pos;
      this.g.refresh();
      const op = this.g.u32[at / 4], bytes = this.g.u32[at / 4 + 1];
      if (op !== GPU.R_WRAP) await handle(op, at + 8, bytes - 8);
      tail = (tail + bytes) >>> 0;
      this.set(GPU.H_TAIL, tail);
    }
  }
}

// a desc of guest bytes (copied: the ring's room is reused)
export function words(g, at, n) { g.refresh(); return g.u32.slice(at / 4, at / 4 + n); }
