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
  // features: GPU_H_FEATURES, by default those of a back end without a device (null.js), which takes every format
  constructor(memory, addr, wide = false, features = GPU.FEATURE_BC) {
    this.g = new Guest(memory, wide); this.addr = addr; this.h = addr / 4;
    this.data = addr + 4 * GPU.H_WORDS; this.size = GPU.RING_BYTES;
    this.far = 0; this.at = this.word(GPU.H_TAIL); this.looked = this.at; this.owed = [];   // at: where the record being run begins; owed: [a place, a promise] for what is still to be written
    this.around = null;   // (around(kind, promise): told each time the reader waits, stops.js; the promise to wait for)
    this.failed = null;   // (failed(error): a promise of whether to read on after what a record threw, a lost device)
    this.sent = this.at;   // the place up to which the record being run is sent (mark): its beginning, in a record that is not sent in parts
    this.set(GPU.H_SETTLED, this.at); this.set(GPU.H_SETTLES, 1); this.set(GPU.H_FEATURES, features);
  }
  word(i) { this.g.refresh(); return Atomics.load(this.g.i32, this.h + i) >>> 0; }
  set(i, v) { this.g.refresh(); Atomics.store(this.g.i32, this.h + i, v | 0); Atomics.notify(this.g.i32, this.h + i); }
  // the epoch wakes every thread that waits on a fence or a present
  bump() { this.g.refresh(); Atomics.add(this.g.i32, this.h + GPU.H_EPOCH, 1); Atomics.notify(this.g.i32, this.h + GPU.H_EPOCH); }
  async waitEpoch(ms = 50) { const e = Atomics.load(this.g.i32, this.h + GPU.H_EPOCH); const r = Atomics.waitAsync(this.g.i32, this.h + GPU.H_EPOCH, e, ms); if (r.async) await r.value; }
  // The record being run owes guest memory something that is written later, when `p` resolves (counts.js): what is asked
  // first must be written first. Until then the app is told that memory is written only up to the part of the record
  // that asks for it: the record's beginning, unless parts before it were sent (mark).
  owe(p) {
    const o = [this.sent, p]; this.owed.push(o);
    const done = () => { this.owed.splice(this.owed.indexOf(o), 1); this.settle(); };
    p.then(done, (e) => { done(); throw e; });   // (the app does not wait for ever)
  }
  // (far: the bytes of all records before it. It does not begin again at 4 GiB as a place does, so it can be kept for as long as one likes)
  // published(): the same of all records the app has published
  published() { return this.far + ((this.word(GPU.H_HEAD) - this.at) >>> 0); }
  // The reader is at the record at `tail`. What the last look ahead ended at goes with it: a place is 32 bits, and one
  // left behind is a place between the reader and the writer again 4 GiB of the ring later, in the middle of a record
  here(tail) { this.far += (tail - this.at) >>> 0; this.at = tail; this.sent = tail; if (((this.looked - tail) | 0) < 0) this.looked = tail; }
  // The record being run is sent to the GPU up to its byte `bytes`: a list sent in parts (backend.js). All that the
  // bytes before asked of guest memory is written by now or owed, so what is owed from here on is owed from this place,
  // and with nothing owed the app is told at once that memory is written up to it: an answer asked early in a long list
  // is there when its part's is, not when the list's last is. Never backwards
  mark(bytes) { const to = (this.at + bytes) >>> 0; if (((to - this.sent) | 0) <= 0) return; this.sent = to; if (!this.owed.length) this.settle(); }
  // (with nothing owed: up to the last mark in the record being run, or to the tail, which has passed a mark of a record before)
  settle() { const tail = this.word(GPU.H_TAIL); this.set(GPU.H_SETTLED, this.owed.length ? this.owed[0][0] : ((this.sent - tail) | 0) > 0 ? this.sent : tail); }
  // the oldest of what is owed is written
  paid() { return this.owed[0]?.[1].then(() => {}, () => {}); }
  // before the record of `bytes` at `tail`: what is owed is at most the ring's size behind it
  behind(tail, bytes) { return this.owed.length && ((tail + bytes - this.owed[0][0]) >>> 0) > this.size; }
  // The records after the one being run, as far as the writer has published them, each given once to visit(op, at,
  // its place), for a back end that waits and can use the time (explicit.js). Places are 32-bit and wrap
  ahead(visit) {
    this.g.refresh();
    const u32 = this.g.u32, head = Atomics.load(this.g.i32, this.h + GPU.H_HEAD) >>> 0, step = (p) => (p + u32[(this.data + p % this.size) / 4 + 1]) >>> 0;
    const from = this.at === head ? head : step(this.at);
    let p = this.looked; if (((p - from) >>> 0) > ((head - from) >>> 0)) p = from;   // (not between the two: from the start)
    for (; p !== head; p = step(p)) { const at = this.data + p % this.size, op = u32[at / 4]; if (op !== GPU.R_WRAP) visit(op, at + 8, p); }
    this.looked = p;
  }
  // `handle` gives a promise only for a record that must finish before the next (a present, a read-back, a shader):
  // the others cost no promise. The tail moves after each record; the writer is woken (it waits on the tail for room,
  // or for the ring to be empty: rt/gpu_ring.c, 50 ms at most each time) when the ring is empty, when an eighth of it
  // was read since the last time, and before a record that takes its time: not once a record, which is a draw.
  // `before` (SW_GPU_DRAWS=before, docs/rendering.md#the-switch): the reader as it was, runBefore.
  async run(handle, before = false) {
    if (before) return this.runBefore(handle);
    const tailAt = this.h + GPU.H_TAIL, settledAt = this.h + GPU.H_SETTLED, headAt = this.h + GPU.H_HEAD, chunk = this.size >> 3;
    let quiet = 0;   // bytes read since the writer was last woken
    for (;;) {
      this.g.refresh();
      const i32 = this.g.i32, head = Atomics.load(i32, headAt) >>> 0; let tail = Atomics.load(i32, tailAt) >>> 0;
      if (head === tail) { const r = Atomics.waitAsync(i32, headAt, head | 0, 1000); if (r.async) await (this.around ? this.around('app', r.value) : r.value); continue; }
      const pos = tail % this.size, at = this.data + pos;
      const op = this.g.u32[at / 4], bytes = this.g.u32[at / 4 + 1];
      this.here(tail);
      while (this.behind(tail, bytes)) await (this.around ? this.around('answers', this.paid()) : this.paid());
      if (op !== GPU.R_WRAP) {
        try {
          const r = handle(op, at + 8, bytes - 8);
          if (r) { if (quiet) { Atomics.notify(i32, tailAt); Atomics.notify(i32, settledAt); quiet = 0; } await r; }
        } catch (e) { if (!await this.failed?.(e)) throw e; }
      }
      tail = (tail + bytes) >>> 0; quiet += bytes;
      this.g.refresh(); Atomics.store(this.g.i32, tailAt, tail | 0);
      if (!this.owed.length) Atomics.store(this.g.i32, settledAt, tail | 0);
      if (quiet >= chunk || (Atomics.load(this.g.i32, headAt) >>> 0) === tail) { Atomics.notify(this.g.i32, tailAt); Atomics.notify(this.g.i32, settledAt); quiet = 0; }
    }
  }
  // the reader before: it waits on every record's `handle` and wakes the writer after each one
  async runBefore(handle) {
    for (;;) {
      const head = this.word(GPU.H_HEAD); let tail = this.word(GPU.H_TAIL);
      if (head === tail) { const r = Atomics.waitAsync(this.g.i32, this.h + GPU.H_HEAD, head | 0, 1000); if (r.async) await (this.around ? this.around('app', r.value) : r.value); continue; }
      const pos = tail % this.size, at = this.data + pos;
      this.g.refresh();
      const op = this.g.u32[at / 4], bytes = this.g.u32[at / 4 + 1];
      this.here(tail);
      if (op !== GPU.R_WRAP) { try { await handle(op, at + 8, bytes - 8); } catch (e) { if (!await this.failed?.(e)) throw e; } while (this.owed.length) await (this.around ? this.around('answers', this.paid()) : this.paid()); }
      tail = (tail + bytes) >>> 0;
      this.set(GPU.H_TAIL, tail); this.settle();
    }
  }
}

// a desc of guest bytes (copied: the ring's room is reused)
export function words(g, at, n) { g.refresh(); return g.u32.slice(at / 4, at / 4 + n); }
