// SPDX-License-Identifier: GPL-2.0-or-later
// Pipelines before the draws that need them (docs/rendering.md#pipelines): what a frame does when a draw's pipeline
// is not made yet, the record of the pipelines a run made, and the warm-up that makes a record's pipelines when the
// next run starts. Pure: the page's back end (backend.js) and Node's null back end (null.js) use it, and
// tests/pipelines.mjs checks it without a GPU.
//
// A pipeline's key is its WebGPU descriptor as JSON, each stage's module given by its name: the shader's digest, then
// what was changed of its translation for this pipeline (`|s`: its bindings moved up by 500, the pixel stage's own;
// `|a=17=8,...`: registers that read another's view). The same key is the same pipeline, so a key from a record is
// made into the pipeline a draw asks for, whatever its pipeline state's number in this run. A compute pipeline's is its
// descriptor too, with `compute` where a draw's has `vertex`.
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
// ones drawn with), of them compute, and failed; asked: made at a draw's request, or not made yet when their draw
// came (explicit.js); scouted: asked for ahead of their draws, from the rest of a list, and made by then; waits and waited: the times the ring waited for pipelines (or their shaders) and
// the milliseconds in all, longest the longest; skipped: draws not drawn as their pipeline was not made (a policy but
// wait), skippedSeen of them inside an occlusion query, which counts them as seen; modules: shader modules made, modulesAgain of them made
// again after they were let go (KeptModules), modulesCollected: those the browser then freed, collections: the times one was
// asked for; translated: shaders translated here (no translation in the image or the
// page's store); stored: shaders read from the page's store. warm: the warm-up's: the pipelines in the records (records), asked for, made,
// asked for by a draw before the warm-up came to them (before), failed, without their shaders in the image (noShader),
// made once the app had made their shaders (late: LateShaders),
// made by it and then used by a draw (hit), and how long it took (ms)
// foresight: the shaders the app made (GPU_R_SHADER_MADE: vertex, pixel), the pipelines guessed for the pixel ones
// (asked, made, failed), those passed over (made again, drawn with, in a record before their turn and not translated
// in this run, without a translation, or with too many textures), those then drawn with (hit), and the milliseconds
// from the first asked to the last made
export const pipelineStats = (policy = 'wait') => ({ policy, made: 0, compute: 0, failed: 0, asked: 0, scouted: 0, waits: 0, waited: 0, longest: 0, skipped: 0, skippedSeen: 0, modules: 0, modulesAgain: 0, modulesCollected: 0, collections: 0, translated: 0, stored: 0,
  warm: { records: 0, asked: 0, made: 0, before: 0, failed: 0, noShader: 0, late: 0, hit: 0, ms: 0 },
  foresight: { vertex: 0, pixel: 0, asked: 0, made: 0, failed: 0, passed: 0, hit: 0, ms: 0 } });
export const statsLine = (s) => `${s.made} made (${s.asked} at a draw, ${s.scouted} ahead of their draws, ${s.compute} compute${s.failed ? `, ${s.failed} failed` : ''}), `
  + `${s.waits} waits of ${Math.round(s.waited)} ms in all (the longest ${Math.round(s.longest)} ms), ${s.skipped} draws skipped (${s.policy}), ${s.modules} shader modules (${s.modulesAgain} once more, ${s.modulesCollected} let go and freed, ${s.translated} shaders translated here, ${s.stored} from the page's store); `
  + `warm-up: ${s.warm.made} of ${s.warm.records} recorded made (${s.warm.hit} then used by a draw), ${s.warm.before} drawn with before${s.warm.failed ? `, ${s.warm.failed} failed` : ''}${s.warm.noShader ? `, ${s.warm.noShader} without their shaders` : ''}${s.warm.late ? `, ${s.warm.late} once the app had made their shaders` : ''}`
  + (s.foresight.pixel + s.foresight.vertex ? `; foresight: ${s.foresight.made} of ${s.foresight.pixel} pixel shaders compiled ahead (${s.foresight.hit} then drawn with), ${s.foresight.passed} passed over${s.foresight.failed ? `, ${s.foresight.failed} failed` : ''}` : '');

// The shader modules in use. The browser's GPU process keeps a module's whole translation as long as the page has the
// module, and a pipeline does not need it once it is made (docs/rendering.md#pipelines, Memory). So a module is let go
// when no pipeline is being made of it, but for the KEEP_MODULES used last: one vertex shader has many pipelines.
// hold(stages): a pipeline is asked of the device; release(stages): it is made, or failed. A stage: { letGo() }, which
// gives the module, or without letGo one whose module stays.
// Chrome also counts a module as 100 times its WGSL against the page's own heap (Tint's memory, guessed: gpu_shader_module.cc). The 1,000 compute
// shaders of Gothic 1 Remake on Direct3D 12 were 2 GB so, and the page collected garbage twice a second: 17 frames a second, not 20.
// WebGPU has no destroy() for a module: its memory comes back when JavaScript's collector finds it, and with a large
// heap that may take minutes. So when MANY_MODULES let go are still there, collect() asks for a collection: a promise,
// one at a time (collection below; null: the browser has no way to ask)
export const KEEP_MODULES = 128, MANY_MODULES = 256;
export class KeptModules {
  constructor({ keep = KEEP_MODULES, many = MANY_MODULES, collect = null, stats = null } = {}) {
    Object.assign(this, { keep, many, collect, stats, held: new Map(), recent: new Set(), waiting: 0, asking: false });   // (held: stage -> pipelines being made of it; waiting: let go and not collected)
    this.registry = new FinalizationRegistry(() => { this.waiting--; if (stats) stats.modulesCollected++; });
  }
  hold(stages) { for (const s of stages) if (s.letGo) { this.held.set(s, (this.held.get(s) ?? 0) + 1); this.recent.delete(s); } }
  release(stages) {
    for (const s of stages) if (s.letGo) { const n = this.held.get(s) - 1; if (n) this.held.set(s, n); else { this.held.delete(s); this.recent.add(s); } }
    for (const s of this.recent) { if (this.recent.size <= this.keep) break; this.recent.delete(s); this.registry.register(s.letGo()); this.waiting++; }
    if (this.waiting < this.many || this.asking || !this.collect) return;
    this.asking = true; if (this.stats) this.stats.collections++;
    this.collect().catch(() => { this.collect = null; }).finally(() => { this.asking = false; });
  }
}
// A collection asked of the browser, by the one standard way there is: to measure the page's memory. Chrome answers
// after the next collection it does by itself, and does one if none came for a while (60 s where it was tried)
export const collection = () => { const p = globalThis.performance; return p?.measureUserAgentSpecificMemory && globalThis.crossOriginIsolated ? () => p.measureUserAgentSpecificMemory() : null; };

// a key from a descriptor whose stages' modules are names (strings); the descriptor with the modules put back
export const keyOf = (desc) => JSON.stringify(desc);
// (the names, without parsing the key: a module's name is the only string of a key's that follows "module")
export const stageNames = (key) => Array.from(key.matchAll(/"module":"([^"]*)"/g), (m) => m[1]);
export function fromKey(key, modules) {
  const d = JSON.parse(key);
  for (const st of [d.vertex, d.fragment]) if (st) { const m = modules.get(st.module); if (!m) return null; st.module = m; }
  return d;
}
// a module's name: the digest and what was done to its translation, as [digest, {shift, alias, formats, early, kinds, lacks, read, stored, anywhere, layered, strip, views, fetch, primitiveId, small}] (all but the first two only where the name has them; layered: true, or for a pass of several layers what `l=` says; views: how many layers its pass draws into at once; strip: what `t=` says, '' for `t`)
export function parseName(name) {
  const [digest, ...parts] = String(name).split('|'), out = { shift: false, alias: '' };
  for (const p of parts) { if (p === 's') out.shift = true; else if (p === 'b') out.anywhere = true; else if (p === 'l') out.layered = true; else if (p.startsWith('l=')) out.layered = p.slice(2); else if (p.startsWith('v=')) out.views = +p.slice(2); else if (p === 't') out.strip = ''; else if (p.startsWith('t=')) out.strip = p.slice(2); else if (p.startsWith('a=')) out.alias = p.slice(2); else if (p.startsWith('f=')) out.formats = p.slice(2); else if (p.startsWith('e=')) out.early = p.slice(2); else if (p.startsWith('o=')) out.kinds = p.slice(2); else if (p.startsWith('i=')) out.lacks = p.slice(2); else if (p.startsWith('m=')) out.read = p.slice(2); else if (p.startsWith('p=')) out.primitiveId = p.slice(2); else if (p.startsWith('g=')) out.fetch = p.slice(2); else if (p.startsWith('c=')) out.stored = p.slice(2); else if (p.startsWith('n=')) out.small = p.slice(2); }
  return [digest, out];
}

// A key from a record of before a typed view's place was a uniform's (dxbc2wgsl.js PLACES), as a draw asks for the
// pipeline now: without the places in that stage's overrides (vertex or fragment; resources: its shader's)
export function withoutPlaces(key, stage, resources) {
  if (!key.includes('_view"')) return key;
  const d = JSON.parse(key), c = d[stage]?.constants; let changed = false; if (!c) return key;
  for (const b of resources) if (b.place !== undefined && c[b.texel] > 0xff) { changed = true; c[b.texel] &= 0xff; if (c[b.texel] === b.texelDefault) delete c[b.texel]; }
  if (changed && !Object.keys(c).length) delete d[stage].constants;
  return changed ? keyOf(d) : key;
}

// How many layers of its targets a pass may have at once, each layer's targets attachments of their own, for a pipeline
// whose vertex shader chooses the layer (docs/spec/shaders.md#a-layer-of-the-target): { layers, targets }, targets the
// attachments a layer. null: one. The pixel shader gives zeros to the layers a triangle does not go to, so each target
// must be left as it is by them: blended by adding to (or taking from) what is there, that taken once, or not written.
// limits: the device's
const NO_CHANGE = new Set(['one', 'one-minus-src', 'one-minus-src-alpha']), OF_SOURCE = new Set(['zero', 'one', 'src', 'one-minus-src', 'src-alpha', 'one-minus-src-alpha', 'constant', 'one-minus-constant']);
const targetBytes = (f) => (/^(rgba16|rg32)/.test(f) || /^(rgba8|bgra8|rgb10|rg11)/.test(f) ? 8 : f.startsWith('rgba32') ? 16 : 4);   // (at least what WebGPU counts for it)
export function layersAPass(desc, limits) {
  const all = desc.fragment?.targets ?? []; let targets = all.length, bytes = 0; while (targets && !all[targets - 1]) targets--;
  if (!targets || desc.depthStencil || desc.multisample.count > 1) return null;
  const leaves = (b) => (b.operation === 'add' || b.operation === 'reverse-subtract') && NO_CHANGE.has(b.dstFactor) && OF_SOURCE.has(b.srcFactor);
  for (const t of all.slice(0, targets)) if (t) {
    bytes += targetBytes(t.format);
    if (t.writeMask && !(t.blend && (!(t.writeMask & 7) || leaves(t.blend.color)) && (!(t.writeMask & 8) || leaves(t.blend.alpha)))) return null;
  }
  const layers = Math.min(Math.floor((limits.maxColorAttachments ?? 8) / targets), Math.floor((limits.maxColorAttachmentBytesPerSample ?? 32) / bytes));
  return layers > 1 ? { layers, targets } : null;
}
// Whether what a pass of n layers was given is drawn so: its last pipeline's `several` (layersAPass, with the pipeline's
// topology), null: a pass for each layer. ops: [what, arguments] of the pass's calls; size: the pixels of a layer.
// Each pixel is blended into the other layers' attachments too: on an M1 about 0.1 ns, and a pass saved is about 60 us. So
// the draws may cover at most FEW_PIXELS a layer, the mean of the layers, if each triangle covers the whole of its one. How many
// triangles an indirect draw has only the GPU knows
export const FEW_PIXELS = 1 << 19;
const trianglesOf = (topology, vertices) => (topology === 'triangle-list' ? Math.floor(vertices / 3) : topology === 'triangle-strip' ? Math.max(0, vertices - 2) : vertices);   // (a line or a point: as one)
export function severalNow(ops, n, size) {
  let how = null, triangles = 0;
  for (const [what, a] of ops) {
    if (what === 'setPipeline') { how = a[0].several; if (!how) return null; }
    else if (what === 'draw' || what === 'drawIndexed') triangles += trianglesOf(how?.topology, a[0]) * a[1]; else if (what === 'drawIndirect' || what === 'drawIndexedIndirect') return null;
  }
  return how && n >= how.layers && triangles * size <= n * FEW_PIXELS ? how : null;
}

// Depth alone into several layers, over a strip of them in one pass (docs/spec/shaders.md#a-layer-of-the-target; the
// back end's overStrip). Whether a pipeline (its descriptor) may be drawn so: no target, no stencil, one sample, triangles,
// and no test for equal depth, as the strip's depths differ a little from a layer's own
export const depthAlone = (desc) => !!desc.depthStencil && !desc.depthStencil.stencilFront && !['equal', 'not-equal'].includes(desc.depthStencil.depthCompare) && desc.multisample.count === 1
  && !desc.fragment?.targets.some(Boolean) && desc.primitive.topology.startsWith('triangle');
// ... and whether what a pass of n layers of w x h was given is: { lacks }, its pipelines that do not have their other form
// yet (strip: undefined), or { why } not. A pass a layer has the GPU work each vertex out n times, a strip once. For that each
// of its texels is cleared, stored and copied: about what a vertex costs an M1. How many vertices an indirect draw has only
// the GPU knows: it counts as OF_INDIRECT, a guess. Under LEAST_SAVED the passes more than eat it up
export const LEAST_SAVED = 1 << 20, OF_INDIRECT = 1 << 18;
export function stripNow(ops, n, w, h) {
  const lacks = new Set(); let vertices = 0;
  for (const [what, a] of ops) {
    if (what === 'setPipeline') { if (a[0].strip === null) return { why: 'a pipeline that cannot be drawn so' }; if (!a[0].strip) lacks.add(a[0]); }
    else if ((what === 'setViewport' || what === 'setScissorRect') && !(a[0] === 0 && a[1] === 0 && a[2] === w && a[3] === h)) return { why: 'a viewport or scissor other than the whole layer' };
    else if (what === 'draw' || what === 'drawIndexed') vertices += a[0] * a[1]; else if (what === 'drawIndirect' || what === 'drawIndexedIndirect') vertices += OF_INDIRECT;
  }
  return (n - 1) * vertices >= Math.max(LEAST_SAVED, n * w * h) ? { lacks: [...lacks] } : { why: 'too little is drawn' };
}

// The record of a run: key -> { frames, first }. use(key, frame): a pipeline drawn with in that frame
export class PipelineRecord {
  constructor() { this.map = new Map(); this.changed = false; this.fresh = 0; }   // (fresh: keys new since the owner last reset it)
  use(key, frame) {
    let e = this.map.get(key);
    if (!e) { this.map.set(key, e = { frames: 0, first: frame, last: -1 }); this.changed = true; this.fresh++; }
    if (e.last !== frame) { e.last = frame; e.frames++; }
    return e;
  }
  add(other) { for (const [k, v] of other.map) { const e = this.map.get(k); if (e) { e.frames += v.frames; e.first = Math.min(e.first, v.first); } else this.map.set(k, { frames: v.frames, first: v.first, last: -1 }); } return this; }
  // a key goes by another name now: what it was drawn with counts for that one
  rename(key, now) { const e = this.map.get(key); if (e) { this.map.delete(key); this.add({ map: new Map([[now, e]]) }); } }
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
      const e = r.map.get(m[3]); if (e) { e.frames += +m[1]; e.first = Math.min(e.first, +m[2]); } else r.map.set(m[3], { frames: +m[1], first: +m[2], last: -1 });
    }
    return r;
  }
}

// A frame's wait: whether the ring may still wait for pipelines in this frame, and for how long: until the policy's
// milliseconds after the last present (begun: the back end's start). And the counters of the waits
export class FrameBudget {
  constructor(policy, stats, now = () => performance.now()) { this.policy = policy; this.stats = stats; this.now = now; this.start = now(); this.around = null; }   // (around(kind, promise): told each wait, stops.js; the promise to wait for)
  present() { this.start = this.now(); }
  // how long the frame may still wait (Infinity: wait)
  left() { return Number.isFinite(this.policy.budget) ? this.policy.budget - (this.now() - this.start) : Infinity; }
  // whether a draw whose pipeline is not ready waits for it (or is skipped)
  waits() { return this.left() > 0; }
  // the ring waits for `promise`, at most what is left of the frame; true when it came in time. kind: what it is of
  async wait(promise, kind = 'pipelines') {
    const t0 = this.now(), left = this.left();
    let timer = null, late = false;
    const capped = Number.isFinite(left) ? Promise.race([promise, new Promise((r) => { timer = setTimeout(() => { late = true; r(); }, Math.max(0, left)); })]) : promise;
    try { await (this.around ? this.around(kind, capped) : capped); } finally { if (timer) clearTimeout(timer); }
    const ms = this.now() - t0;
    this.stats.waits++; this.stats.waited += ms; if (ms > this.stats.longest) this.stats.longest = ms;
    return !late;
  }
}

// The warm-up: a record's pipelines made in the background, at most `concurrency` asked of the device at once (a draw's
// own request is not held behind many), until the `max` most used are made or stop() says so. In the order the app first
// met them (then most used first): what a menu draws is there before what a later place draws in more frames. `first` is
// the lowest frame number of all the runs in the record, so a run that began at a later place puts that place early too.
// make(key): a promise of the pipeline (or null when its shaders are not there)
export function warmUp(record, { make, concurrency = 6, max = 8192, stats, log = () => {}, stop = () => false }) {
  const list = record.sorted(max).sort((a, b) => a[1].first - b[1].first); stats.records = record.size;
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

// A record's pipelines whose shaders the image has no translation of, as those an app keeps in archives of its own: the
// app gives the shaders' bytes when it makes them (GPU_R_SHADER_MADE), and a pipeline can be made once all of its are
// there. wants(digest): a recorded pipeline has it, and it has not come; came(digest): it is there now -> the keys of
// the pipelines that waited for it last
export class LateShaders {
  constructor(record) {
    this.of = new Map(); this.left = new Map();
    for (const key of record.map.keys()) {
      const all = new Set(stageNames(key).map((n) => parseName(n)[0]).filter((d) => /^[0-9a-f]{16,}(\+[0-9a-f]{16,})?$/.test(d))); if (!all.size) continue;
      this.left.set(key, all.size); for (const d of all) { const l = this.of.get(d); if (l) l.push(key); else this.of.set(d, [key]); }
    }
  }
  wants(digest) { return this.of.has(digest); }
  came(digest) {
    const l = this.of.get(digest), out = []; if (!l) return out; this.of.delete(digest);
    for (const key of l) { const n = this.left.get(key) - 1; if (n) this.left.set(key, n); else { this.left.delete(key); out.push(key); } }
    return out;
  }
}

// A file's text (or what its JSON says), as { is }, or { why } when it cannot be had: there is none (absent), the server
// gave another answer, the request failed or was cut short, it is not JSON. get(name): the file's response, or { ok:
// false, why } when there is none, absent when that is because no such file is there
async function fileOf(get, name, json = false) {
  try {
    const r = await get(name); if (r.ok) return { is: json ? await r.json() : await r.text() };
    const absent = r.absent || r.status === 404 || r.status === 410;
    return { why: `${name}: ${r.why ?? (absent ? `no such file (${r.status})` : `the server's answer was ${r.status}`)}`, absent };
  } catch (e) { return { why: `${name}: ${e instanceof SyntaxError ? 'not JSON' : 'the request failed'}: ${e.message}` }; }
}
// A shader's translation from its two files: { code, info }, or { why }
export async function shaderFiles(get, digest) {
  const [w, j] = await Promise.all([fileOf(get, `shaders/${digest}.wgsl`), fileOf(get, `shaders/${digest}.json`, true)]);
  return w.why || j.why ? { why: w.why ?? j.why } : { code: w.is, info: j.is };
}
// The text of the record of pipelines an image ships, '' when it has none or it cannot be read (which is said)
export async function shippedRecord(get, log) {
  const f = await fileOf(get, 'shaders/pipelines.txt'); if (f.why && !f.absent) log(`gpu: the image's record of pipelines is not used: ${f.why}`);
  return f.is ?? '';
}
// Says a line about a shader once a shader, for the first `most` of them (a server that is gone fails for thousands)
export function sayFirst(log, most = 5) {
  const said = new Set();
  return (digest, line) => { if (said.has(digest) || said.size >= most) return; said.add(digest); log(`${line}${said.size === most ? ' (the next ones are not said)' : ''}`); };
}

// ---- foresight: a pipeline guessed for a shader as soon as the app makes it (GPU_R_SHADER_MADE) ----
// Most of a pipeline's first cost is its shaders' first compilation, whatever the rest of its state
// (docs/rendering.md#pipelines): one pipeline of a shader, made while the app loads, leaves its later pipelines a few
// milliseconds each. The guess for a pixel shader: a vertex shader made to give exactly what it takes, and the state
// most drawn with in the records. None for a vertex shader: Metal compiles how vertices are fetched into it, so a
// guess with other vertex buffers than its draws' leaves most of its cost.
//
// What a translation's pixel entry takes and gives (dxbc2wgsl.js's PsIn and PsOut): its inputs at locations (their
// interpolation and type), its outputs (location, type), whether it writes depth
export function pixelIo(wgsl) {
  const body = (name) => new RegExp(`struct ${name} \\{([^}]*)\\}`).exec(wgsl)?.[1] ?? '';
  const fields = (b) => Array.from(b.matchAll(/@location\((\d+)\)\s*(?:@interpolate\(([^)]*)\)\s*)?\w+\s*:\s*([\w<>]+)/g), (m) => ({ location: +m[1], interpolation: m[2] ?? '', type: m[3] }));
  const out = body('PsOut');
  return { inputs: fields(body('PsIn')), outputs: fields(out), depth: /@builtin\(frag_depth\)/.test(out) };
}
// a vertex shader's WGSL that gives those inputs (zeros) and a position: nothing is drawn with it
export const vertexFor = (io) => `struct VsOut {\n  @builtin(position) pos: vec4<f32>,\n${io.inputs.map((v) => `  @location(${v.location}) ${v.interpolation ? `@interpolate(${v.interpolation}) ` : ''}l${v.location}: ${v.type},\n`).join('')}}\n`
  + '@vertex\nfn main() -> VsOut {\n  var o: VsOut;\n  return o;\n}\n';
// the state most drawn with: of the record's pipelines with a pixel stage, the targets, depth, samples and primitive
// that most frames drew with (the record's `max` most used pipelines; null when none has a pixel stage)
export function commonState(record, max = 2048) {
  const count = new Map();
  for (const [key, v] of record.sorted(max)) {
    if (!key.includes('"fragment"')) continue;
    let d; try { d = JSON.parse(key); } catch { continue; }
    const st = JSON.stringify({ targets: d.fragment?.targets ?? [], depthStencil: d.depthStencil, multisample: d.multisample, primitive: d.primitive });
    count.set(st, (count.get(st) ?? 0) + v.frames);
  }
  let best = null, n = -1; for (const [st, c] of count) if (c > n) { best = st; n = c; }
  return best && JSON.parse(best);
}
const formatKind = (f) => (f.endsWith('uint') ? 'uint' : f.endsWith('sint') ? 'sint' : 'float');
const typeKind = (t) => (t.includes('u32') ? 'uint' : t.includes('i32') ? 'sint' : 'float');
// A guessed pipeline's descriptor for a pixel shader of these inputs and outputs, from the common state (null: a plain
// one). Each output gets a target: the common state's at its location when its kind fits (float, uint, sint), else
// a plain one of the output's kind; the state's depth, or a plain depth buffer where the shader writes depth or has no
// target. Modules are left for the caller: vertex.module, fragment.module
export function guessDescriptor(io, common) {
  const t = common ?? {}, n = io.outputs.reduce((m, o) => Math.max(m, o.location + 1), 0);
  let plain = false;
  const targets = Array.from({ length: n }, (_, i) => {
    const o = io.outputs.find((x) => x.location === i); if (!o) return null;
    const have = t.targets?.[i], kind = typeKind(o.type);
    if (have && formatKind(have.format) === kind) return { ...have, writeMask: 15 };   // (written: the whole shader compiled)
    plain = true;
    return { format: kind === 'uint' ? 'rgba32uint' : kind === 'sint' ? 'rgba32sint' : 'rgba16float', writeMask: 15 };
  });
  const desc = {
    layout: 'auto',
    vertex: { entryPoint: 'main', buffers: [] },
    primitive: { topology: 'triangle-list', cullMode: t.primitive?.cullMode ?? 'none', frontFace: t.primitive?.frontFace ?? 'ccw' },
    multisample: { count: plain ? 1 : t.multisample?.count ?? 1, mask: t.multisample?.mask ?? 0xFFFFFFFF, alphaToCoverageEnabled: false },
    fragment: { entryPoint: 'main', targets },
  };
  if (t.depthStencil) desc.depthStencil = t.depthStencil;
  else if (io.depth || !targets.some(Boolean)) desc.depthStencil = { format: 'depth32float', depthWriteEnabled: io.depth, depthCompare: 'always' };
  return desc;
}

// Direct3D's topologies 33 to 64: lists of patches of 1 to 32 control points, which a hull and a domain shader make
// triangles of. WebGPU has neither stage: such a draw is left out, but for one of triangles (PATCHES_OF_3) whose vertex
// shader does all its pixel shader needs (dxbc2wgsl.js drawnFlat): each patch is drawn as the triangle it is
export const isPatches = (topology) => topology >= 33 && topology <= 64, PATCHES_OF_3 = 35;

// The null back end's count (Node, null.js): the different pipelines the draws of Direct3D 11's and 12's lists need,
// as the page's back end keys them (a pipeline state, its topology, the strides of the vertex buffers its input layout
// reads, the index format of a strip, the targets' formats and samples, the depth bias), without shaders. The page's
// back end makes one WebGPU pipeline for each, so `made` is what it would make (more, where a pixel shader's textures
// are aliased per draw). records: the list's words one by one; pso: a pipeline state's id and the slots its
// input layout reads; resource: a texture's DXGI format and samples, destroyed: forgotten. (A draw replayed as state
// only is not drawn.)
export function nullPipelines(GPU) {
  const stats = pipelineStats('none'), seen = new Set(), psos = new Map(), formats = new Map();
  let st = null;
  return {
    stats,
    pso(id, slots, kind) { psos.set(id, { slots, kind }); },
    resource(id, format, samples) { formats.set(id, `${format}x${samples || 1}`); },
    destroyed(id) { formats.delete(id); },   // (kept, the map grew by every resource ever made: six a frame in Narbacular Drop)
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
        const p = psos.get(st.pso); if (!work || !p || p.kind !== 0 || isPatches(st.topo)) break;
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
