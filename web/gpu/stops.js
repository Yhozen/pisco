// SPDX-License-Identifier: GPL-2.0-or-later
// The page's log of long frames (&hitches=<ms>, docs/rendering.md#a-long-frame-named): each frame that took at least so
// long, with what it waited for. Pure: the clock and the timer are given (tests/stops.mjs checks it without a page).
//
// The GPU ring has one reader, which presents too. So its waits never overlap, and a frame, the time from one present to
// the next, is a sum:
//   the app        the ring was empty: the app had sent nothing yet
//   pipelines      a draw's pipeline, not made yet
//   shaders        a draw's or a dispatch's shader, on its way or being translated
//   compute        a dispatch's pipeline
//   answers        what the GPU gives back: counts, bytes copied for the app, a texture read back, a fence
//   the page       the rest: its own work, of which the calls that send to the GPU are timed (textures, buffers, submits)
//                  and the translations. A wait that nobody wraps (backend.js, answered) is in it
// Beside the sum: the requests for shader files that were under way (meanwhile), and the app's threads that were in a
// call for a file, as the workers tell it (read). These overlap the frame and each other, and are never added to it.
// Which of them held the frame up is not known: the app's part says only that the app was late.
//
// A known limit: work the page does while the ring is empty (foresight's translations, a collection) counts as the app's,
// as the reader wakes late.
const KEEP = 1000, MOST = 4;   // (frames kept for the console; calls for files named in a line)

// the time of [a, b) that spans cover, each once: those that overlap are not added up
export function covered(spans, a, b) {
  let n = 0, at = a;
  for (const [x, y] of spans.map((s) => [Math.max(a, s.from), Math.min(b, s.to)]).filter(([x, y]) => y > x).sort((p, q) => p[0] - q[0])) if (y > at) { n += y - Math.max(at, x); at = y; }
  return n;
}
const ms = (x) => `${Math.round(x)} ms`, mib = (n) => (n && n < 1048576 ? `${Math.ceil(n / 1024)} KiB` : `${(n / 1048576).toFixed(1)} MiB`);
const NAMES = { app: 'the app', page: 'the page' }, nameOf = (k) => NAMES[k] ?? k;
const COUNTS = { pipelines: 'pipelines asked for', compute: 'compute pipelines asked for', translated: 'shaders translated', stored: 'shaders from the page\'s store' };

export class Stops {
  // least: the shortest frame said, in ms; say(line); hold: how long a frame is held before it is said, as a worker's
  // message about a call may be handled after the present
  constructor({ least, say, now = () => performance.now(), later = (f, t) => setTimeout(f, t), hold = 500 }) {
    Object.assign(this, { least, say, now, later, hold, n: 0, waits: {}, own: {}, open: false, beside: [], calls: [], held: [], kept: [], last: null });
  }
  // the ring waits for `promise`: the same promise, to be awaited. Work of the page meanwhile is not the frame's own
  wait(kind, promise) {
    if (this.open || !promise?.finally) return promise;
    const from = this.now(); this.open = true;
    return promise.finally(() => { this.open = false; this.waits[kind] = (this.waits[kind] ?? 0) + this.now() - from; });
  }
  // the page's own time in a call that sends to the GPU, or in a translation
  spent(kind, t) { if (!this.open) this.own[kind] = (this.own[kind] ?? 0) + t; }
  // what goes on beside the ring until `promise` is there: the same promise
  during(kind, promise) {
    const s = { kind, from: this.now(), to: Infinity }, end = () => { s.to = this.now(); }; this.beside.push(s);
    promise.then(end, end); return promise;
  }
  // a call for a file by a guest thread, once it has returned: { thread, call, name, at, bytes, from, to } (the times by
  // this page's clock)
  read(c) { this.calls.push(c); }
  // a frame ends. from: the present before it (null: there was none); counts: the totals so far, of which the frame's
  // are said
  present(from, to, counts = {}) {
    const n = this.n++, waits = this.waits, own = this.own, was = this.last ?? {}; this.waits = {}; this.own = {}; this.last = { ...counts };
    if (from !== null && to - from >= this.least) {
      const page = Math.max(0, to - from - Object.values(waits).reduce((a, b) => a + b, 0));
      const f = { n, from, to, ms: to - from, waits: { ...waits, page }, own, counts: Object.fromEntries(Object.entries(counts).map(([k, v]) => [k, v - (was[k] ?? 0)]).filter(([, v]) => v)) };
      this.held.push(f); this.later(() => this.tell(f), this.hold);
    }
    // (what ended before every frame still to be said is let go)
    const since = this.held[0]?.from ?? to, there = (s) => s.to > since; this.beside = this.beside.filter(there); this.calls = this.calls.filter(there);
  }
  tell(f) {
    const at = this.held.indexOf(f); if (at < 0) return;
    this.held.splice(at, 1);
    const over = (s) => s.from < f.to && s.to > f.from, by = (l, key) => { const m = new Map(); for (const s of l) if (over(s)) m.set(key(s), [...(m.get(key(s)) ?? []), s]); return [...m]; };
    f.meanwhile = Object.fromEntries(by(this.beside, (s) => s.kind).map(([k, l]) => [k, covered(l, f.from, f.to)]));
    f.files = by(this.calls, (c) => c.thread).map(([thread, l]) => ({ thread, ms: covered(l, f.from, f.to), calls: l.length, longest: l.reduce((x, c) => (covered([c], f.from, f.to) > covered([x], f.from, f.to) ? c : x)) })).sort((x, y) => y.ms - x.ms);
    this.kept.push(f); if (this.kept.length > KEEP) this.kept.shift();
    this.say(lineOf(f));
  }
  // the run ends: what is still held is said
  end() { for (const f of [...this.held]) this.tell(f); }
  // the frames said so far, the last KEEP of them
  frames() { return this.kept; }
}

export function lineOf(f) {
  const parts = Object.entries(f.waits).sort((a, b) => b[1] - a[1]).filter(([k, t]) => t >= 0.5 || k === 'page')
    .map(([k, t]) => { const own = k === 'page' ? Object.entries(f.own).filter(([, x]) => x >= 0.5).sort((a, b) => b[1] - a[1]).map(([w, x]) => `${w} ${ms(x)}`) : []; return `${nameOf(k)} ${ms(t)}${own.length ? ` (${own.join(', ')})` : ''}`; });
  const counts = Object.entries(COUNTS).filter(([k]) => f.counts[k]).map(([k, what]) => `${f.counts[k]} ${what}`); if (f.counts.textures) counts.push(`${mib(f.counts.textures)} of textures sent`);
  const beside = Object.entries(f.meanwhile).filter(([, t]) => t >= 0.5).map(([k, t]) => `${k} ${ms(t)}`);
  const files = f.files.slice(0, MOST).map(({ thread, ms: t, calls, longest: c }) => `thread ${thread} ${ms(t)} (${calls > 1 ? `${calls} calls, the longest ` : ''}${c.call} ${c.name}${c.at === undefined ? '' : ` at ${mib(c.at)}, ${mib(c.bytes)}`})`);
  if (f.files.length > MOST) files.push(`and ${f.files.length - MOST} more threads`);
  return `gpu: a frame of ${ms(f.ms)} (number ${f.n}, at ${(f.to / 1000).toFixed(1)} s): ${parts.join(', ')}${counts.length ? `; in it ${counts.join(', ')}` : ''}${beside.length ? `; meanwhile ${beside.join(', ')}` : ''}${files.length ? `; files: ${files.join('; ')}` : ''}`;
}
