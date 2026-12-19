// SPDX-License-Identifier: GPL-2.0-or-later
// Pipelines before the draws that need them (docs/rendering.md#pipelines): what a frame does when a draw's pipeline
// is not made yet, the record of the pipelines a run made, and the warm-up that makes a record's pipelines when the
// next run starts. Pure: the page's back end (backend.js) and Node's null back end (null.js) use it, and
// tests/pipelines.mjs checks it without a GPU.
//
// A pipeline's key is its WebGPU descriptor as JSON, each stage's module given by its name: the shader's digest, then
// what was changed of its translation for this pipeline (`|s`: its bindings moved up by 500, the pixel stage's own;
// `|a=17=8,...`: registers that read another's view). The same key is the same pipeline, so a key from a record is
// made into the pipeline a draw asks for, whatever its pipeline state's number in this run.
//
// The record ("pisco pipelines 1"): a line a pipeline, `<frames> <first> <key>`: the frames it was drawn in, the
// first of them, and its key. Shader digests and the state words of a descriptor only: no shader, no name of the app.

export const RECORD = 'pisco pipelines 1';

// The policy (the page's &pipelines=): what a draw whose pipeline is not made does.
//   wait   (default) the frame waits for it, and for every other pipeline its list will need, asked for together
//   skip   the draw is not drawn; the pipeline is made meanwhile and drawn with when it is there (the picture changes)
//   <ms>   the frame waits for pipelines only until that many milliseconds after the last frame was shown (its own
//          work counts too), then skips as `skip` does. A recipe's `[shaders] pipeline_wait` is the image's default
export function pipelinePolicy(v) {
  const s = String(v ?? '').trim().toLowerCase();
  if (s === '' || s === 'wait') return { name: 'wait', budget: Infinity };
  if (s === 'skip') return { name: 'skip', budget: 0 };
  const ms = Number(s);
  if (Number.isFinite(ms) && ms >= 0) return { name: `${ms} ms`, budget: ms };
  return { name: 'wait', budget: Infinity, unknown: s };
}

// The counters, in both back ends' stats (stats.pipes). made: pipelines asked of the device (in Node: the different
// ones drawn with), of them compute, and failed; asked: made at a draw's request; scouted: asked for ahead of their
// draws, from the rest of a list; waits and waited: the times the ring waited for pipelines (or their shaders) and
// the milliseconds in all, longest the longest; skipped: draws not drawn as their pipeline was not made (a policy but
// wait); modules: shader modules made; translated: shaders translated here (no translation in the image or the
// page's store); stored: shaders read from the page's store. warm: the warm-up's: the pipelines in the records (records), asked for, made,
// asked for by a draw before the warm-up came to them (before), failed, without their shaders in the image (noShader),
// made by it and then used by a draw (hit), and how long it took (ms)
export const pipelineStats = (policy = 'wait') => ({ policy, made: 0, compute: 0, failed: 0, asked: 0, scouted: 0, waits: 0, waited: 0, longest: 0, skipped: 0, modules: 0, translated: 0, stored: 0,
  warm: { records: 0, asked: 0, made: 0, before: 0, failed: 0, noShader: 0, hit: 0, ms: 0 } });
export const statsLine = (s) => `${s.made} made (${s.asked} at a draw, ${s.scouted} ahead of their draws, ${s.compute} compute${s.failed ? `, ${s.failed} failed` : ''}), `
  + `${s.waits} waits of ${Math.round(s.waited)} ms in all (the longest ${Math.round(s.longest)} ms), ${s.skipped} draws skipped (${s.policy}), ${s.modules} shader modules (${s.translated} shaders translated here, ${s.stored} from the page's store); `
  + `warm-up: ${s.warm.made} of ${s.warm.records} recorded made (${s.warm.hit} then used by a draw), ${s.warm.before} drawn with before${s.warm.failed ? `, ${s.warm.failed} failed` : ''}${s.warm.noShader ? `, ${s.warm.noShader} without their shaders` : ''}`;

// a key from a descriptor whose stages' modules are names (strings); the descriptor with the modules put back
export const keyOf = (desc) => JSON.stringify(desc);
// (the names, without parsing the key: a module's name is the only string of a key's that follows "module")
export const stageNames = (key) => Array.from(key.matchAll(/"module":"([^"]*)"/g), (m) => m[1]);
export function fromKey(key, modules) {
  const d = JSON.parse(key);
  for (const st of [d.vertex, d.fragment]) if (st) { const m = modules.get(st.module); if (!m) return null; st.module = m; }
  return d;
}
// a module's name: the digest and what was done to its translation, as [digest, {shift, alias}]
export function parseName(name) {
  const [digest, ...parts] = String(name).split('|'), out = { shift: false, alias: '' };
  for (const p of parts) { if (p === 's') out.shift = true; else if (p.startsWith('a=')) out.alias = p.slice(2); }
  return [digest, out];
}

// The record of a run: key -> { frames, first }. use(key, frame): a pipeline drawn with in that frame
export class PipelineRecord {
  constructor() { this.map = new Map(); this.changed = false; }
  use(key, frame) {
    let e = this.map.get(key);
    if (!e) { this.map.set(key, e = { frames: 0, first: frame, last: -1 }); this.changed = true; }
    if (e.last !== frame) { e.last = frame; e.frames++; }
    return e;
  }
  add(other) { for (const [k, v] of other.map) { const e = this.map.get(k); if (e) { e.frames += v.frames; e.first = Math.min(e.first, v.first); } else this.map.set(k, { frames: v.frames, first: v.first, last: -1 }); } return this; }
  get size() { return this.map.size; }
  // most used first, then the first met first; at most `max` lines
  sorted(max = Infinity) { return [...this.map].sort((a, b) => b[1].frames - a[1].frames || a[1].first - b[1].first || (a[0] < b[0] ? -1 : 1)).slice(0, max); }
  text(max = 16384) { return [RECORD, ...this.sorted(max).map(([k, v]) => `${v.frames} ${v.first} ${k}`)].join('\n') + '\n'; }
  static parse(text) {
    const r = new PipelineRecord(); if (!text) return r;
    const lines = String(text).split('\n');
    if (lines[0].trim() !== RECORD) return r;
    for (const l of lines.slice(1)) {
      const m = /^(\d+) (\d+) (\{.*\})\s*$/.exec(l); if (!m) continue;   // (a key that is not JSON fails when it is made)
      const e = r.map.get(m[3]); if (e) e.frames += +m[1]; else r.map.set(m[3], { frames: +m[1], first: +m[2], last: -1 });
    }
    return r;
  }
}

// A frame's wait: whether the ring may still wait for pipelines in this frame, and for how long: until the policy's
// milliseconds after the last present (begun: the back end's start). And the counters of the waits
export class FrameBudget {
  constructor(policy, stats, now = () => performance.now()) { this.policy = policy; this.stats = stats; this.now = now; this.start = now(); }
  present() { this.start = this.now(); }
  // how long the frame may still wait (Infinity: wait)
  left() { return Number.isFinite(this.policy.budget) ? this.policy.budget - (this.now() - this.start) : Infinity; }
  // whether a draw whose pipeline is not ready waits for it (or is skipped)
  waits() { return this.left() > 0; }
  // the ring waits for `promise`, at most what is left of the frame; true when it came in time
  async wait(promise) {
    const t0 = this.now(), left = this.left();
    let timer = null, late = false;
    const capped = Number.isFinite(left) ? Promise.race([promise, new Promise((r) => { timer = setTimeout(() => { late = true; r(); }, Math.max(0, left)); })]) : promise;
    try { await capped; } finally { if (timer) clearTimeout(timer); }
    const ms = this.now() - t0;
    this.stats.waits++; this.stats.waited += ms; if (ms > this.stats.longest) this.stats.longest = ms;
    return !late;
  }
}

// The warm-up: a record's pipelines made in the background, most used first, at most `concurrency` asked of the
// device at once (a draw's own request is not held behind many), until `max` are made or stop() says so.
// make(key): a promise of the pipeline (or null when its shaders are not there)
export function warmUp(record, { make, concurrency = 6, max = 8192, stats, log = () => {}, stop = () => false }) {
  const list = record.sorted(max); stats.records = record.size;
  let next = 0; const t0 = performance.now();
  const one = async () => {
    while (next < list.length && !stop()) {
      const [key] = list[next++]; stats.asked++;
      try { const pl = await make(key); if (pl === true) stats.before++; else if (pl === null) stats.noShader++; else if (pl) stats.made++; else stats.failed++; }
      catch { stats.failed++; }
    }
  };
  const done = Promise.all(Array.from({ length: Math.min(concurrency, list.length) }, one)).then(() => {
    stats.ms = performance.now() - t0;
    if (list.length) log(`gpu: warm-up: ${stats.made} of the record's ${list.length} pipelines made in ${(stats.ms / 1000).toFixed(1)} s${stats.before ? `, ${stats.before} drawn with before` : ''}${stats.noShader ? `, ${stats.noShader} without their shaders` : ''}${stats.failed ? `, ${stats.failed} failed` : ''}`);
  });
  return done;
}

// The null back end's count (Node, null.js): the different pipelines the draws of Direct3D 11's and 12's lists need,
// as the page's back end keys them (a pipeline state, its topology, the strides of the vertex buffers its input layout
// reads, the index format of a strip, the targets' formats and samples, the depth bias), without shaders. The page's
// back end makes one WebGPU pipeline for each, so `made` is what it would make (more, where a pixel shader's textures
// are aliased per draw). records: the list's words one by one; pso: a pipeline state's id and the slots its
// input layout reads; resource: a texture's DXGI format and samples. (A draw replayed as state only is not drawn.)
export function nullPipelines(GPU) {
  const stats = pipelineStats('none'), seen = new Set(), psos = new Map(), formats = new Map();
  let st = null;
  return {
    stats,
    pso(id, slots, kind) { psos.set(id, { slots, kind }); },
    resource(id, format, samples) { formats.set(id, `${format}x${samples || 1}`); },
    begin() { st = { pso: 0, topo: 4, strides: [], ib: 0, targets: '', bias: '' }; },
    word(op, a, work = true) {
      switch (op) {
      case GPU.L_PSO: st.pso = a[0]; break;
      case GPU.L_TOPOLOGY: st.topo = a[0]; break;
      case GPU.L_VB: for (let k = 0; k < a[1]; k++) st.strides[a[0] + k] = a[2 + 4 * k + 2] ? a[2 + 4 * k + 3] : 0; break;
      case GPU.L_IB: st.ib = a[2] ? a[3] : 0; break;
      case GPU.L_DEPTH_BIAS: st.bias = `${a[0]},${a[1]},${a[2]}`; break;
      case GPU.L_SET_RTS: { const n = a[0], t = []; for (let k = 0; k <= n; k++) { const d = a.subarray(1 + 8 * k, 9 + 8 * k); t.push(d[0] ? formats.get(d[1]) ?? '?' : '-'); } st.targets = t.join(','); break; }
      case GPU.L_DRAW: case GPU.L_DRAW_INDEXED: case GPU.L_DRAW_INDIRECT: case GPU.L_DRAW_INDEXED_INDIRECT: case GPU.L_DRAW_INDEXED_X: {
        const p = psos.get(st.pso); if (!work || !p || p.kind !== 0) break;
        const strip = st.topo === 3 || st.topo === 5, indexed = op === GPU.L_DRAW_INDEXED || op === GPU.L_DRAW_INDEXED_INDIRECT || op === GPU.L_DRAW_INDEXED_X;
        const ib = strip && indexed ? (op === GPU.L_DRAW_INDEXED_X ? a[2] : st.ib) : 0;
        const key = `${st.pso}|${st.topo}|${p.slots.map((s) => st.strides[s] ?? 0).join(',')}|${ib}|${st.targets}|${st.bias}`;
        if (!seen.has(key)) { seen.add(key); stats.made++; stats.asked++; }
        break;
      }
      default: break;
      }
    },
  };
}
