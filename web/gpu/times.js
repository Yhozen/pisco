// SPDX-License-Identifier: GPL-2.0-or-later
// The GPU's time at an app's timestamps (GPU_L_TIMESTAMP: Direct3D 11's timestamp queries), for backend.js.
// WebGPU writes times only where a pass begins and where it ends, and which passes must be known as they begin: from an
// app's first timestamp on every pass is timed, until QUIET presents have come without one. An app that has none costs
// nothing. A timestamp is the latest end of the passes before it, not the begin of the next: on Apple's GPUs a pass's
// vertices are worked on before the last pass's pixels are done. Only a timestamp with no pass before it in its submission
// is no earlier than the first pass after it began: the GPU may have had nothing to do in between, and an app that takes
// a frame's first time from its last wants the frame's work, not the wait before it. A submission with a timestamp and
// no pass gets one that clears a texel (a pass with nothing in it has no times on an M1). What is not timed: copies, and
// the page's own drawing of the frame.
// The times are in nanoseconds on one line, the page's clock (performance.now) as the first of them was read: they never
// go back, and with a device that is lost, or whose times are nothing, they are that clock's. Chrome rounds them to
// 0.1 ms or so unless it is started with --enable-webgpu-developer-features.
import { GPU } from './cmd.gen.js';

// PASSES: of a window, two entries of its query set each. windows: at once, those the ring may owe answers for and the
// open one. An M1 has room for 131,072 entries in all of Chrome's query sets, these are 17,408
const PASSES = 512, QUIET = 64, OFF = 60e9;
const now = () => performance.now() * 1e6;
export const timeOf = (mark) => BigInt(Math.round(mark.time ?? now()));

export class Times {
  // gone(): after a read back that failed, a promise that is there once the app is told if the device is lost (backend.js)
  constructor(device, windows = GPU.ANSWERS_DUE + 1, gone = async () => {}) {
    this.device = device; this.gone = gone; this.windows = windows; this.can = device.features.has('timestamp-query'); this.on = false; this.quiet = 0;
    // a window: the passes timed since the last read back, {set, resolved, staging, n: passes, from: the submission's first, marks}
    this.window = null; this.free = []; this.sent = []; this.from = 0;   // (sent: the promises of those being read)
    this.last = 0; this.shift = null;   // (the last time given; what is added to the GPU's)
    this.landed = Promise.resolve(); this.n = { times: 0, passes: 0, untimed: 0, reads: 0, windows: 0, waits: 0 };
  }
  line() { const n = this.n; return n.times ? `gpu timestamps: ${n.times} of the app's, by the times of ${n.passes} passes${n.untimed ? ` (${n.untimed} more not timed)` : ''} read back ${n.reads} times; ${n.windows} query sets, ${n.waits} waits for one` : ''; }
  // whether this timestamp is the first: the passes before it are not timed. Then start(): the ones after it are
  first() { this.quiet = 0; return this.can && !this.on; }
  async start() { await this.open.made; this.on = this.can; }
  presented() { if (this.on && ++this.quiet > QUIET) { this.on = false; if (this.window) { this.window.n = 0; this.free.push(this.window); this.window = null; } } }
  get open() {
    if (this.window) return this.window;
    let w = this.free.pop();
    if (!w) {
      this.n.windows++; const bytes = 16 * PASSES, d = this.device;
      for (const k of ['validation', 'out-of-memory', 'internal']) d.pushErrorScope(k);
      w = { set: d.createQuerySet({ type: 'timestamp', count: 2 * PASSES }), resolved: d.createBuffer({ size: bytes, usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC }),
        staging: d.createBuffer({ size: bytes, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ }), n: 0, from: 0, marks: [] };
      // (no room for it, other pages' may take it: the page's time from here on)
      w.made = Promise.all([0, 1, 2].map(() => d.popErrorScope())).then((e) => { if (e.some(Boolean)) { this.on = this.can = false; this.window = null; } }, () => {});
    }
    return this.window = w;
  }
  // a submission's encoder: its passes are timed while the app asks for times, whoever begins them
  encoder(enc) {
    this.from = this.window?.n ?? 0;
    if (this.on) for (const k of ['beginRenderPass', 'beginComputePass']) { const begin = enc[k]; enc[k] = (d) => begin.call(enc, this.timed(d)); }
    return enc;
  }
  timed(d) {
    const w = this.open; if (w.n === PASSES) { this.n.untimed++; return d; }
    const k = 2 * w.n++; return { ...d, timestampWrites: { querySet: w.set, beginningOfPassWriteIndex: k, endOfPassWriteIndex: k + 1 } };
  }
  // a timestamp here (no pass is open): its `time` is there when the submission's times are read
  mark() { this.n.times++; const m = { n: 0, time: undefined }; if (this.on) { m.n = this.open.n; this.open.marks.push(m); } else m.time = this.last = Math.max(this.last, now()); return m; }
  // The submission ends: the window whose times it reads back, if there is a timestamp in it (or the window is half full)
  take(enc) {
    const w = this.window; if (!w || (!w.marks.length && w.n < PASSES / 2)) return null;
    if (w.marks.length && w.n === this.from) enc.beginRenderPass({ label: 'a time', colorAttachments: [{ view: this.texel ??= this.device.createTexture({ size: [1, 1], format: 'r8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT }).createView(), loadOp: 'clear', storeOp: 'discard' }] }).end();
    this.window = null; w.from = this.from;
    enc.resolveQuerySet(w.set, 0, 2 * w.n, w.resolved, 0); enc.copyBufferToBuffer(w.resolved, 0, w.staging, 0, 16 * w.n);
    return w;
  }
  // ... and it is sent: a promise that its timestamps' times are known, after those of the submissions before it. Never rejected
  read(w) {
    const got = w.staging.mapAsync(GPUMapMode.READ, 0, 16 * w.n).then(() => { const t = new BigUint64Array(w.staging.getMappedRange(0, 16 * w.n).slice(0)); w.staging.unmap(); return t; }).catch(async () => { await this.gone(); return null; });
    const p = this.landed = Promise.all([got, this.landed]).then(([t]) => { this.land(w, t); w.n = 0; w.marks = []; this.free.push(w); this.sent.shift(); });
    this.sent.push(p); return p;
  }
  // before the next submission's passes: a window for them, waited for when all are on their way (a promise, or null)
  room() { if (this.free.length || this.n.windows < this.windows) return null; this.n.waits++; return this.sent[0]; }
  // t: a begin and an end a pass, in the order the passes were encoded; null: the device is lost. A time that is 0 was not written
  land(w, t) {
    const page = now(), raw = t ? Array.from(t, (v) => (v < 1n << 63n ? Number(v) : 0)) : [], top = raw.reduce((a, b) => Math.max(a, b), 0);
    this.n.reads++; this.n.passes += w.n;
    // (a GPU's clock that starts again, as after a sleep: the line goes on)
    if (top && (this.shift === null || Math.abs(top + this.shift - page) > OFF)) this.shift = Math.max(page, this.last + top - raw.reduce((a, b) => (b && b < a ? b : a), top)) - top;
    const at = (i) => (raw[i] ? raw[i] + this.shift : 0), to = (v) => { if (v > this.last) this.last = v; };
    let k = 0; const ended = (n) => { for (; k < n; k++) to(at(2 * k + 1) || at(2 * k)); };
    for (const m of w.marks) {
      ended(m.n);
      if (m.n === w.from) { let b = 0; for (let j = 2 * m.n; j < 2 * w.n && !b; j++) b = at(j); to(b); }
      if (!this.last || !top) to(page);
      m.time = this.last;
    }
    ended(w.n);
  }
}
