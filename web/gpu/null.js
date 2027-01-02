// SPDX-License-Identifier: GPL-2.0-or-later
// The null GPU back end (Node): consumes the ring, completes fences and presents at once, checks that every
// pipeline's shaders were translated (shaders/<digest>.wgsl beside the app; a DXBC shader without them is translated
// here, from the bytes its pipeline state carries, as the page's back end does), and can write a text trace.
// A SPIR-V pipeline's trailer (its stages' entry points and specialization constants) is checked against the
// translations' JSON: an entry point the translation lacks is an error (counted as the explicit records' are); a
// constant frozen at build time to another value is said once.
// Work that only moves bytes of guest memory runs for real (buffer copies between buffers with backing, the
// console's memory operations); nothing is drawn.
// What the page's back end would send to the GPU is counted as it counts it (sent.js; a line at the end, and one in
// the trace at each present): each segment's vertex and index buffers, the constant buffers and buffer views in the
// tables its root signatures name (all rows of a range, as the root signature has them: a view past what the front
// end wrote may be counted), root views, indirect arguments and copies' sources. Not modelled: root constants and
// textures in guest memory (Direct3D 12's), which the page counts. SW_GPU_VERIFY=1 checks them as the page does.
// The explicit records (Direct3D 9's) are checked for what WebGPU would refuse and counted: every shader a
// pipeline names exists and has its entry point, a pipeline's bind layout and vertex layout are what its shaders
// declare, every draw gives its pipeline's bindings and buffers, in a pass whose formats are the pipeline's, and
// writes stay inside what they write to. summary() says how many of each there were and how many were wrong.
//   SW_GPU_TRACE=<file>   one line per record and command;  SW_GPU_TRACE_FRAME=<n>: only between presents n and n+1
//   SW_GPU_VERIFY=1       what is counted as on the GPU of a buffer is compared with guest memory at each use (sent.js)
//   SW_GPU_COUNTS=<ms>    an occlusion query is answered, with one sample a draw inside it, that long after its list ran
//                         (every third answer three times as long: they do not come in order); without it nothing is written (0).
//                         A late list is sent in parts as the page's, where its targets change after PART_DRAWS draws: a
//                         part's answers come that long after those of the part before, and the ring says how far (mark)
import fs from 'node:fs'; import path from 'node:path';
import { GPU } from './cmd.gen.js';
import { Ring, words } from './ring.js';
import { memWrite, memFill, memCopy, memWait } from './memops.js';
import { isExplicit, readShader, readSampler, readPipeline, readPass, readDraw, shaderInterface } from './records.js';
import { translate, isDxbc, elementBytes, bufferClear } from './dxbc2wgsl.js';
import { viewFrom } from './view-shape.js';
import { isSpirv, shaderDigest, psoTrailer } from './spirv.js';
import { nullPipelines, isPatches } from './pipelines.js';
import { Counts, EXECUTE_LATE, PART_DRAWS } from './counts.js';
import { sentBook, rangesWith, rangesWithout, word4, fillsInOrder, WRITE_ONLY, READ_LATE } from './sent.js';
import { parseRootSignature } from './backend.js';
import { dxgiBlock } from './capture.js';

const R = Object.fromEntries(Object.entries(GPU).filter(([k]) => k.startsWith('R_')).map(([k, v]) => [v, k.slice(2)]));
const L = Object.fromEntries(Object.entries(GPU).filter(([k]) => k.startsWith('L_')).map(([k, v]) => [v, k.slice(2)]));
// a shader blob's digest: a DXBC container's bytes 4 to 20; a SPIR-V module's (size: its bytes) the SHA-256 of them (spirv.js)
export function digestOf(g, at, size) {
  const head = g.bytes(at, 4);
  if (size && head[0] === 0x03 && head[1] === 0x02 && head[2] === 0x23 && head[3] === 0x07) return shaderDigest(g.copy(at, size));
  return Buffer.from(g.bytes(at + 4, 16)).toString('hex');
}
// a DXGI format's texel block (capture.js): its side (4 for the block-compressed formats BC1 to BC7) and its bytes.
// Before, every texel was taken as 4 bytes, so each write of BC1, BC4, an 8- or 16-bit format, and each level of a
// compressed texture smaller than 4 x 4, was counted as inconsistent (Testing Chambers counted 952 of its 1,526 while it loads)
export { dxgiBlock };

// capture: a GPU capture (capture.js) that sees each record before it is handled
export function startNull(memory, addr, { dir, log, wide = false, capture = null }) {
  const ring = new Ring(memory, addr, wide), g = ring.g;
  const tracePath = process.env.SW_GPU_TRACE, onlyFrame = process.env.SW_GPU_TRACE_FRAME;
  const out = tracePath ? fs.openSync(tracePath, 'w') : -1;
  let presents = 0, missing = 0, psos = 0, listDraws = 0;
  const atRunTime = new Map();   // digest -> translated at run time (true) or not translatable (false)
  const said = new Set();       // what is logged once
  // a trace line is made only when it is written: tracing() first. (Each line was made for every record, the trace off
  // too: a third of this thread's time in Narbacular Drop's level, and half of V8's helper threads'; docs/speed.md)
  const tracing = () => out >= 0 && (onlyFrame === undefined || +onlyFrame === presents);
  const trace = (s) => fs.writeSync(out, s + '\n');
  const fences = new Map(), res = new Map();
  const u64 = (lo, hi) => hi * 4294967296 + lo;
  const copy = (d, doff, s, soff, n) => { if (!d?.backing || !s?.backing) return; g.refresh(); g.u8.copyWithin(d.backing + doff, s.backing + soff, s.backing + soff + n); };
  // ---- what the page's back end would send (sent.js) ----
  const book = sentBook({ memory, wide, g, log, verify: !!process.env.SW_GPU_VERIFY && process.env.SW_GPU_VERIFY !== '0', place: { head: () => ring.far + ((ring.word(GPU.H_HEAD) - ring.at) >>> 0), at: () => ring.far } });
  // buffers by their GPU address, sorted: [va, end, r]. Only those that have one: Direct3D 9's and OpenGL's have none
  // (their records name a buffer by its id); they were kept here too, and each buffer made or destroyed was a walk
  // over the list (Narbacular Drop makes and destroys six a frame)
  const vas = [], rootsigs = new Map();
  const vasPast = (va) => { let lo = 0, hi = vas.length; while (lo < hi) { const m = (lo + hi) >> 1; if (vas[m][0] <= va) lo = m + 1; else hi = m; } return lo; };   // (the first entry that starts past va)
  const countsAfter = process.env.SW_GPU_COUNTS === undefined ? -1 : +process.env.SW_GPU_COUNTS; let asks = 0;
  const counts = new Counts(ring, (id) => res.get(id), (r, offset, n) => book.stale(r, offset, n));
  const findVA = (va) => { const e = vas[vasPast(va) - 1]; return e && va < e[1] ? { r: e[2], offset: va - e[0] } : null; };
  // (a draw or dispatch with no pipeline state said before it in its list: the page's back end skips it; one of patches
  // needs none, and is counted: that back end leaves it out)
  let patches = 0;
  const DRAWS = new Set([GPU.L_DRAW, GPU.L_DRAW_INDEXED, GPU.L_DRAW_INDEXED_X, GPU.L_DRAW_INDIRECT, GPU.L_DRAW_INDEXED_INDIRECT, GPU.L_DISPATCH, GPU.L_DISPATCH_INDIRECT]);
  const pipes = nullPipelines(GPU);   // (the pipelines the page's back end would make for the lists' draws, pipelines.js)
  async function execute(w) {
    let replay = 0, pso = false, topology = 4; pipes.begin();
    const active = new Set(); let counted = 0;   // (SW_GPU_COUNTS)
    // (SW_GPU_COUNTS too) what the list copies into a GPU_RESOURCE_READ_LATE buffer: [r, offset, bytes], put into guest
    // memory with the counts. The page keeps such bytes on the GPU until then; here they are in guest memory only, so
    // work that reads the buffer waits for them (landed)
    const homes = [], late = w[0] >= EXECUTE_LATE && countsAfter >= 0;
    let partAt = listDraws, before = null;   // (the draws at the last part; the read of the part before, in this list)
    const landed = async (r) => {
      const mine = homes.some(([d]) => d === r);
      if (r?.owed || mine) await counts.last;   // (what was asked first is there first)
      if (mine) { for (const [d, off, b] of homes) g.bytes(d.backing + off, b.length).set(b); homes.length = 0; }
    };
    const copyLate = (d, doff, s, soff, n) => { if (late && d?.backing && s?.backing && d.flags & READ_LATE) homes.push([d, doff, g.copy(s.backing + soff, n)]); else copy(d, doff, s, soff, n); };
    // a segment's reads of buffers and the GPU's writes of those the app cannot read (held from then on), as the page's
    const uploads = new Map(), holding = new Map();
    const use = (r, off = 0, size) => { if (!r?.backing || r.dim !== 0 || off >= r.size) return; const l = uploads.get(r) || []; l.push([off, size ?? r.size - off]); uploads.set(r, l); };
    const useVA = (va, size) => { const f = va && findVA(va); if (f) use(f.r, f.offset, size); };
    const wrote = (r, off = 0, size) => { if (!r?.backing || r.dim !== 0) return; r.cmpAt = 0; if (!(r.flags & WRITE_ONLY)) { if (r.shadow) { const [a, e] = word4(r, off, size ?? r.size - off); g.refresh(); book.copies.keep(r.shadow, g.gp(r.backing), a, e); } return; } book.gpuWrote(r); const l = holding.get(r) || []; l.push([off, size ?? r.size - off]); holding.set(r, l); };
    const flush = () => {
      for (const [r, list] of uploads) sendUses(r, list);
      for (const [r, list] of holding) for (const [o, n] of list) { const [a, e] = word4(r, o, n); if (e > a) r.held = rangesWith(r.held || [], a, e); }
      uploads.clear(); holding.clear();
    };
    const sendUses = (r, list) => {
      const end = Math.ceil(r.size / 4) * 4, spans = [];
      for (const [o, n] of list) { const a = Math.floor(o / 4) * 4, e = Math.min(end, Math.ceil((o + n) / 4) * 4); if (e > a) spans.push([a, e]); }
      spans.sort((x, y) => x[0] - y[0]);
      const gap = book.compares(r) ? 4096 : 0; let cur = null;
      for (const sp of spans) { if (cur && sp[0] <= cur[1] + gap) cur[1] = Math.max(cur[1], sp[1]); else { if (cur) book.upload(r, cur[0], cur[1]); cur = sp; } }
      if (cur) book.upload(r, cur[0], cur[1]);
    };
    // (a fill nothing waits for, as the page's fillInOrder)
    const fillInOrder = (r, off, n, a) => { const l = uploads.get(r); if (l) { sendUses(r, l); uploads.delete(r); } memFill(g, a); wrote(r, off, n); r.held = rangesWith(r.held || [], off, off + n); };
    const home = (r, off, n) => {
      if (holding.has(r)) flush();
      book.reported(r, off, n);
      if (r.held?.length) { const [a, e] = word4(r, off, n); r.held = rangesWithout(r.held, a, e); }
    };
    const homeAt = (va, n) => { const f = findVA(va); if (f) home(f.r, f.offset, n); };
    // what a draw or dispatch reads: the tables' constant buffers and buffer views, root views, vertex and index buffers
    const rs = [null, null], args = [[], []]; let vbs = [], ib = null;
    const reads = (bp, draw) => {
      const sig = rs[bp];
      if (sig) sig.params.forEach((p, k) => {
        const arg = args[bp][k]; if (!arg) return;
        if (p.type === 0 && arg.table) for (const rg of p.ranges) {
          if (rg.type > 2) continue;
          const kind = [GPU.D_SRV, GPU.D_UAV, GPU.D_CBV][rg.type], n = rg.count === 0xFFFFFFFF ? 128 : Math.min(rg.count, 128);
          g.refresh();
          for (let row = 0; row < n; row++) {
            const at = g.gp(arg.table + 32 * (rg.offset + row)); if (at + 32 > g.u8.length) break;
            const d = g.u32.subarray(at / 4, at / 4 + 8); if (d[0] !== kind) continue;
            if (kind === GPU.D_CBV) useVA(u64(d[2], d[3]), d[4] || 65536);
            else if (d[3] === 1 || d[3] === 11) { const r = res.get(d[1]), e = elementBytes(d); if (r?.dim === 0) { const from = viewFrom(d, e); use(r, from, d[5] * e || undefined); if (kind === GPU.D_UAV) wrote(r, from, d[5] * e || undefined); } }
          }
        } else if (arg.va) useVA(arg.va, p.type === 2 ? 65536 : undefined);
      });
      if (draw) { for (const v of vbs) if (v) useVA(v.va, v.size); if (draw === 2 && ib) useVA(ib.va, ib.size); }
    };
    // What the list has asked so far, a part of it or all: the counts and the bytes of the buffers the app reads. A late
    // list's are owed (counts.js later), any other's are written before the next record is read
    const answer = async () => {
      flush();
      const asked = counts.take(), mine = homes.splice(0);
      if (!asked.length && !mine.length) return;
      const ms = countsAfter * (asks++ % 3 ? 1 : 3), seen = new BigUint64Array(counted).fill(1n), after = before; counted = 0;
      const read = before = (after ?? Promise.resolve()).then(() => new Promise((r) => { setTimeout(r, ms, seen); }));
      if (w[0] >= EXECUTE_LATE) {
        // (a buffer destroyed since is not written: its memory may be another's by now)
        const land = mine.length ? [mine.map(([r]) => r), () => { for (const [r, off, b] of mine) if (res.get(r.id) === r) g.bytes(r.backing + off, b.length).set(b); }] : undefined;
        const full = counts.later(asked, read, land); if (full) await full;
      }
      else { if (counts.due) await counts.last; counts.write(asked, await read); }
    };
    for (let i = 1; i < w.length;) {
      const op = w[i] & 0xFFFF, len = w[i] >>> 16, a = w.subarray(i + 1, i + 1 + len), work = replay <= 0, begun = i;
      pipes.word(op, a, work);
      if (tracing()) trace(`  ${L[op] || op} ${Array.from(a.subarray(0, Math.min(len, 12))).join(' ')}${len > 12 ? ' …' : ''}`);
      replay -= 1 + len; i += 1 + len;
      if (op === GPU.L_REPLAY) { replay = a[0]; continue; }
      switch (op) {   // (state, which a replay sets too)
      case GPU.L_PSO: pso = true; continue;
      case GPU.L_TOPOLOGY: topology = a[0]; continue;
      case GPU.L_ROOTSIG: rs[a[0]] = rootsigs.get(a[1]) ?? null; args[a[0]] = []; continue;
      case GPU.L_TABLE: args[a[0]][a[1]] = { table: u64(a[2], a[3]) }; continue;
      case GPU.L_ROOT_VIEW: args[a[0]][a[1]] = { va: u64(a[3], a[4]) }; continue;
      case GPU.L_VB: for (let k = 0; k < a[1]; k++) { const o = 2 + 4 * k; vbs[a[0] + k] = a[o + 2] ? { va: u64(a[o], a[o + 1]), size: a[o + 2] } : null; } continue;
      case GPU.L_IB: ib = a[2] ? { va: u64(a[0], a[1]), size: a[2] } : null; continue;
      default: break;
      }
      if (!work) continue;
      if (countsAfter >= 0) {
        if (op === GPU.L_QUERY_BEGIN && a[1] <= 1) { active.add(`${a[0]}/${a[2]}`); counts.begin(a[0], a[2], len >= 4 && a[3] === 1); }
        else if (op === GPU.L_QUERY_END) active.delete(`${a[0]}/${a[2]}`);
        else if (op === GPU.L_QUERY_RESOLVE) counts.resolve(a[0], a[1], a[2], a[3], a[4], u64(a[5], a[6]));
        else if (active.size && DRAWS.has(op) && op !== GPU.L_DISPATCH && op !== GPU.L_DISPATCH_INDIRECT) counts.draw(counted++, active);
      }
      if (isPatches(topology) && DRAWS.has(op) && op !== GPU.L_DISPATCH && op !== GPU.L_DISPATCH_INDIRECT) { patches++; continue; }
      if (!pso && DRAWS.has(op)) wrong(`a ${L[op]} with no pipeline state before it in its command list`);
      switch (op) {
      // (a part, as the page sends one: what the words before asked is owed, and the ring told how far that is)
      case GPU.L_SET_RTS: if (late && listDraws - partAt >= PART_DRAWS) { await answer(); ring.mark(8 + 4 * begun); partAt = listDraws; } break;
      case GPU.L_DRAW: listDraws++; reads(0, 1); break;
      case GPU.L_DRAW_INDEXED: listDraws++; reads(0, 2); break;
      case GPU.L_DRAW_INDEXED_X: { listDraws++; reads(0, 1); const n = a[3] * (a[2] === 57 ? 2 : 4); useVA(u64(a[0], a[1]), n); break; }
      case GPU.L_DRAW_INDIRECT: case GPU.L_DRAW_INDEXED_INDIRECT: listDraws++; reads(0, op === GPU.L_DRAW_INDIRECT ? 1 : 2); use(res.get(a[0]), u64(a[1], a[2]), op === GPU.L_DRAW_INDIRECT ? 16 : 20); break;
      case GPU.L_DISPATCH: reads(1, 0); break;
      case GPU.L_DISPATCH_INDIRECT: reads(1, 0); use(res.get(a[0]), u64(a[1], a[2]), 12); break;
      case GPU.L_COPY_BUFFER: { const d = res.get(a[0]), s = res.get(a[3]), n = u64(a[6], a[7]); use(s, u64(a[4], a[5]), n); if (s?.owed || homes.length) await landed(s); copyLate(d, u64(a[1], a[2]), s, u64(a[4], a[5]), n); wrote(d, u64(a[1], a[2]), n); break; }
      case GPU.L_COPY_RESOURCE: { const d = res.get(a[0]), s = res.get(a[1]); if (d?.dim === 0 && s?.dim === 0) { const n = Math.min(d.size, s.size); use(s, 0, n); if (s?.owed || homes.length) await landed(s); copyLate(d, 0, s, 0, n); wrote(d, 0, n); } break; }
      case GPU.L_CLEAR_UAV: {   // (a buffer's: written in guest memory where it has some, as a copy's bytes are)
        const r = res.get(a[1]); if (r?.dim !== 0) break;
        const c = bufferClear(a, a.slice(8, 12), a[12] === 1, r.size); if (!c) { sayOnce('a clear of a buffer view whose format is not read here: left out'); break; }
        const { off, n, words: v } = c; if (c.edges) sayOnce('a clear of a buffer view: its ends that are not whole words are left out'); if (!n) break;
        if (r.backing) { g.refresh(); const at = (r.backing + off) / 4; for (let k = 0; k < n / 4; k++) g.u32[at + k] = v[k % v.length]; }
        wrote(r, off, n); break;
      }
      case GPU.L_MEM_WRITE: flush(); memWrite(g, a); homeAt(u64(a[0], a[1]), a[4]); break;
      case GPU.L_MEM_FILL: { const f = findVA(u64(a[0], a[1])), n = u64(a[2], a[3]); if (f && fillsInOrder(f.r, f.offset, n)) { fillInOrder(f.r, f.offset, n, a); break; } } flush(); memFill(g, a); homeAt(u64(a[0], a[1]), u64(a[2], a[3])); break;
      case GPU.L_MEM_COPY: flush(); memCopy(g, a); homeAt(u64(a[0], a[1]), u64(a[4], a[5])); break;
      case GPU.L_MEM_WAIT: flush(); await memWait(g, a, log); break;
      case GPU.L_BUFFER_HOME: { const r = res.get(a[0]); if (r) home(r, u64(a[1], a[2]), u64(a[3], a[4])); break; }
      default: break;
      }
    }
    await answer();   // (no mark at the list's end: the tail says that)
  }
  const writeFence = (fence, v) => { g.refresh(); g.dv.setBigUint64(fence + GPU.FENCE_VALUE, v, true); ring.bump(); };
  // ---- the explicit records ----
  const shaders = new Map(), samplers = new Set(), pipelines = new Map(), count = { records: 0, shaders: 0, samplers: 0, pipelines: 0, passes: 0, draws: 0, indices: 0, bufferWrites: 0, textureWrites: 0, bytes: 0, errors: 0 };
  let target = null;
  const wrong = (s) => { if (count.errors++ < 10) log(`gpu: ${s}`); };
  const STENCIL = new Set([19, 20, 44, 45]);   // the DXGI formats the page draws with a stencil (backend.js FORMATS)
  const sayOnce = (s, key = s) => { if (!said.has(key)) { said.add(key); log(`gpu: ${s}`); } };   // (what the page counts as skipped)
  const VERTEX_BYTES = { 2: 16, 6: 12, 10: 8, 11: 8, 13: 8, 14: 8, 16: 8, 28: 4, 30: 4, 34: 4, 35: 4, 37: 4, 38: 4, 41: 4 };   // DXGI formats of vertex attributes: their sizes
  function explicit(op, at, w) {
    count.records++;
    switch (op) {
    case GPU.R_SHADER: {
      const s = readShader(g, at), face = shaderInterface(s.code); count.shaders++;
      if (shaders.has(s.id)) wrong(`shader ${s.id} is made twice`);
      if (!s.code.trim() || (!face.vertex && !face.fragment)) wrong(`shader ${s.id} is empty or has no entry point "main"`);
      shaders.set(s.id, face); if (tracing()) trace(`shader ${s.id} (${s.code.length} bytes, ${face.vertex ? 'vertex' : 'fragment'})`); break;
    }
    case GPU.R_SAMPLER: { const s = readSampler(g, at); samplers.add(s.id); count.samplers++; if (tracing()) trace(`sampler ${s.id} address ${s.u} ${s.v} ${s.w} filters ${s.mag} ${s.min} ${s.mip} anisotropy ${s.anisotropy}`); break; }
    case GPU.R_PIPELINE: {
      const p = readPipeline(g, at), vs = shaders.get(p.vs), fs = shaders.get(p.fs); count.pipelines++; pipelines.set(p.id, p);
      if (tracing()) trace(`pipeline ${p.id} vs ${p.vs} fs ${p.fs} topology ${p.topology}${p.strip32 ? ' (32-bit indices)' : ''} cull ${p.cull} colour ${p.colorFormat} depth ${p.depthFormat} bindings ${p.bindings.map((b) => `${b.binding}:${b.kind}`).join(' ')} attributes ${p.attributes.map((a) => `${a.location}@${a.buffer}+${a.offset}`).join(' ')}`);
      if (!vs?.vertex || !fs?.fragment) { wrong(`pipeline ${p.id}: shader ${!vs?.vertex ? p.vs : p.fs} does not exist or is of the other stage`); break; }
      // the bind layout is what the two shaders declare, kind for kind
      const layout = new Map(p.bindings.map((b) => [b.binding, b.kind]));
      for (const face of [vs, fs]) for (const [binding, kind] of face.bindings) if (layout.get(binding) !== kind) wrong(`pipeline ${p.id}: a shader declares binding ${binding} of kind ${kind}, the layout has ${layout.get(binding) ?? 'none'}`);
      for (const b of p.bindings) if (b.kind !== GPU.BIND_UNIFORM && !vs.bindings.has(b.binding) && !fs.bindings.has(b.binding)) wrong(`pipeline ${p.id}: binding ${b.binding} of the layout is in neither shader`);
      // the vertex layout gives every input of the vertex shader, inside its buffer's stride
      const given = new Set(p.attributes.map((a) => a.location));
      for (const loc of vs.inputs) if (!given.has(loc)) wrong(`pipeline ${p.id}: the vertex shader reads location ${loc}, which no attribute gives`);
      for (const a of p.attributes) {
        if (!vs.inputs.has(a.location)) wrong(`pipeline ${p.id}: attribute at location ${a.location} is not an input of the vertex shader`);
        const b = p.buffers[a.buffer], size = VERTEX_BYTES[a.format];
        if (!b || !size || (b.stride && a.offset + size > b.stride)) wrong(`pipeline ${p.id}: attribute at location ${a.location} (format ${a.format}, offset ${a.offset}) does not fit its buffer`);
      }
      const s = p.stencil, faces = s ? [s.front, s.back] : [];
      if (faces.some((f) => [f.fail, f.depthFail, f.pass, f.func].some((x) => x < 1 || x > 8))) wrong(`pipeline ${p.id}: a stencil operation or comparison that does not exist`);
      if (s && !STENCIL.has(p.depthFormat)) wrong(`pipeline ${p.id}: a stencil test with depth format ${p.depthFormat}, which has no stencil`);
      if (p.topology < 1 || p.topology > 5 || (!p.colorFormat && !p.depthFormat)) wrong(`pipeline ${p.id}: topology ${p.topology}, no target`);
      break;
    }
    case GPU.R_WRITE_BUFFER: {
      const r = res.get(w[0]); count.bufferWrites++; count.bytes += w[2]; book.count('records', w[2]); if (tracing()) trace(`write buffer ${w[0]} +${w[1]} ${w[2]} bytes mode ${w[3]}`);
      if (!r || r.dim !== 0) wrong(`a write to buffer ${w[0]}, which does not exist`);
      else if (w[1] % 4 || w[2] % 4 || w[1] + w[2] > Math.max(16, Math.ceil(r.size / 4) * 4)) wrong(`a write of ${w[2]} bytes at ${w[1]} to buffer ${w[0]} of ${r.size}`);
      break;
    }
    case GPU.R_WRITE_TEXTURE: {
      // (rows of a block-compressed format are rows of 4 x 4 blocks; a level smaller than a block is written as one
      // whole block, which WebGPU's writeTexture takes: its copy may fill the level's last blocks)
      const r = res.get(w[0]), mip = w[1], [block, bytes] = dxgiBlock(r?.format); count.textureWrites++; count.bytes += w[8] * Math.ceil(w[6] / block) * w[7]; book.count('textures', w[8] * Math.ceil(w[6] / block) * w[7]); if (tracing()) trace(`write texture ${w[0]} level ${mip} ${w[2]},${w[3]},${w[4]} ${w[5]}x${w[6]}x${w[7]}`);
      if (!r || r.dim === 0) { wrong(`a write to texture ${w[0]}, which does not exist`); break; }
      const side = (v) => Math.max(1, v >> mip), blocks = (v) => Math.ceil(side(v) / block) * block;
      if (mip >= r.mips || w[2] % block || w[3] % block || w[2] + w[5] > blocks(r.width) || w[3] + w[6] > blocks(r.height) || w[4] + w[7] > (r.dim === 3 ? side(r.depth) : r.depth || 1)) wrong(`a write to texture ${w[0]} level ${mip} outside it`);
      else if (w[8] < Math.ceil(w[5] / block) * bytes) wrong(`a write to texture ${w[0]} level ${mip} with rows of ${w[8]} bytes, shorter than ${w[5]} texels of format ${r.format}`);
      break;
    }
    case GPU.R_READ_TEXTURE: {   // no pixels here: the guest's bytes stay as they are
      const r = res.get(w[0]), mip = w[1], side = (v) => Math.max(1, v >> mip); count.readbacks = (count.readbacks || 0) + 1; if (tracing()) trace(`read texture ${w[0]} level ${mip} layer ${w[2]} ${w[3]}x${w[4]}`);
      if (!r || r.dim !== 2) { wrong(`a read of texture ${w[0]}, which is no 2D texture`); break; }
      if (mip >= r.mips || w[2] >= (r.depth || 1) || w[3] !== side(r.width) || w[4] !== side(r.height) || w[5] < w[3]) wrong(`a read of texture ${w[0]} that is not one whole level of it`);
      break;
    }
    case GPU.R_PASS: {
      const p = readPass(g, at), c = res.get(p.color), d = p.depth ? res.get(p.depth) : null; count.passes++; target = null;
      if (tracing()) trace(`pass colour ${p.color} level ${p.mip} depth ${p.depth}${p.clearColor ? ' clear colour' : ''}${p.clearDepth != null ? ' clear depth' : ''}${p.clearStencil != null ? ' clear stencil' : ''}`);
      if (!c || c.dim === 0 || !(c.flags & 1)) { wrong(`a pass on ${p.color}, which is no render target`); break; }
      // (the depth buffer has the size of the level drawn into: level 1 of a 32x32 texture takes a 16x16 one)
      if (p.depth && (!d || !(d.flags & 2) || d.width !== Math.max(1, c.width >> p.mip) || d.height !== Math.max(1, c.height >> p.mip))) { wrong(`a pass with depth buffer ${p.depth}, which is none or of another size`); break; }
      target = { color: c, depth: d, colorId: p.color }; break;
    }
    case GPU.R_VIEWPORT: if (tracing()) trace(`viewport ${Array.from(g.f32.subarray(at / 4, at / 4 + 6)).join(' ')}`); break;
    case GPU.R_DRAW: {
      const d = readDraw(g, at), p = pipelines.get(d.pipeline); count.draws++; count.indices += d.count * d.instances;
      if (tracing()) trace(`draw pipeline ${d.pipeline} ${d.indexed ? 'indexed ' : ''}${d.count} x${d.instances} first ${d.first} base ${d.baseVertex} buffers ${d.vertexBuffers.map((b) => b.join('+')).join(' ')} bindings ${d.bindings.join(' ')} uniforms ${d.uniformBytes}`);
      if (!p) { wrong(`a draw with pipeline ${d.pipeline}, which does not exist`); break; }
      if (!target) { wrong('a draw outside a pass'); break; }
      if (p.colorFormat !== target.color.format || p.depthFormat !== (target.depth?.format ?? 0)) wrong(`a draw with pipeline ${d.pipeline} (formats ${p.colorFormat}, ${p.depthFormat}) in a pass of formats ${target.color.format}, ${target.depth?.format ?? 0}`);
      if (d.bindings.length !== p.bindings.length) { wrong(`a draw gives ${d.bindings.length} bindings, pipeline ${d.pipeline} has ${p.bindings.length}`); break; }
      p.bindings.forEach((b, k) => {
        const id = d.bindings[k], r = res.get(id);
        if (b.kind === GPU.BIND_UNIFORM) { if (d.uniformBytes < b.size) wrong(`a draw brings ${d.uniformBytes} bytes of uniforms, pipeline ${d.pipeline} needs ${b.size}`); }
        else if (b.kind === GPU.BIND_SAMPLER) { if (!samplers.has(id)) wrong(`a draw binds sampler ${id}, which does not exist`); }
        else if (!r || r.dim !== (b.kind === GPU.BIND_TEXTURE_3D ? 3 : 2) || (b.kind === GPU.BIND_TEXTURE_CUBE && r.depth !== 6)) wrong(`a draw binds texture ${id} to a binding of kind ${b.kind}`);
        else if (id === target.colorId) wrong(`a draw samples texture ${id}, the pass's own target`);
      });
      if (d.vertexBuffers.length !== p.buffers.length || d.vertexBuffers.some(([id]) => res.get(id)?.dim !== 0)) wrong(`a draw gives ${d.vertexBuffers.length} vertex buffers, pipeline ${d.pipeline} reads ${p.buffers.length}`);
      if (d.indexed && res.get(d.indexBuffer)?.dim !== 0) wrong(`a draw with index buffer ${d.indexBuffer}, which does not exist`);
      // (a strip's pipeline is made for one width of indices: WebGPU refuses a draw with the other, and its pass)
      if (d.indexed && (p.topology === 3 || p.topology === 5) && d.index32 !== p.strip32) wrong(`a draw with ${d.index32 ? 32 : 16}-bit indices and pipeline ${d.pipeline}, a strip made for ${p.strip32 ? 32 : 16}-bit ones`);
      break;
    }
    default: break;
    }
  }
  // (SW_GPU_DRAWS=before: the ring read as before, ring.js runBefore; docs/rendering.md#the-switch)
  // a promise only for a record that must finish before the next (ring.js run): the others cost none, and the writer
  // is not woken for each. (It was async, so every record gave one.)
  const handle = (op, at, n) => {
    const w = words(g, at, isExplicit(op) ? Math.min(n >> 2, 16) : n >> 2);   // an explicit record's first words: its bytes (a texture's) are not copied
    switch (op) {
    case GPU.R_RESOURCE: {
      const r = { id: w[0], dim: w[1], format: w[2], size: u64(w[3], w[4]), width: w[3], height: w[5], depth: w[6], mips: w[7], flags: w[9], backing: g.addr(w[11], w[14] ?? 0), va: u64(w[12], w[13]) };
      res.set(w[0], r); pipes.resource(w[0], w[2], w[8]);
      if (r.dim === 0) { if (r.va) vas.splice(vasPast(r.va), 0, [r.va, r.va + r.size, r]); book.created(r); }
      if (tracing()) trace(`resource ${w[0]} dim ${w[1]} format ${w[2]} ${w[3]}x${w[5]}x${w[6]} mips ${w[7]} flags ${w[9]} heap ${w[10]}${res.get(w[0]).backing ? ` backing 0x${res.get(w[0]).backing.toString(16)}` : ''}`); break;
    }
    case GPU.R_DESTROY: { const r = res.get(w[0]); res.delete(w[0]); if (r) { book.destroyed(r); pipes.destroyed(r.id); if (r.va) for (let k = vasPast(r.va) - 1; k >= 0 && vas[k][0] === r.va; k--) if (vas[k][2] === r) { vas.splice(k, 1); break; } } if (tracing()) trace(`destroy ${w[0]}`); break; }
    case GPU.R_ROOTSIG: rootsigs.set(w[0], parseRootSignature(g.copy(at + 8, w[1]))); if (tracing()) trace(`root signature ${w[0]} (${w[1]} bytes)`); break;
    case GPU.R_SUBMIT: book.submit(); if (tracing()) trace(`record SUBMIT (${n} bytes)`); break;
    case GPU.R_SHADER_MADE: pipes.stats.foresight[w[0] === 1 ? 'pixel' : 'vertex']++; if (tracing()) trace(`shader made: ${w[0] === 1 ? 'pixel' : 'vertex'} ${digestOf(g, at + 12, w[2])}`); break;
    case GPU.R_PSO: {
      const kind = w[2], base = at + 16, shaders = []; psos++;
      pipes.pso(w[0], Array.from({ length: kind === 1 ? 0 : w[3] }, (_, i) => g.u32[(at + 16 + 656 + 32 * i + 16) / 4]), kind);
      const stages = kind === 1 ? [[8, 'cs']] : [[8, 'vs'], [24, 'ps'], [40, 'ds'], [56, 'hs'], [72, 'gs']];
      let trailer, vertex = null;
      for (const [o, name] of stages) {
        const off = Number(g.u64(base + o)), size = Number(g.u64(base + o + 8));
        if (!off || !size) continue;
        const d = digestOf(g, at + off, size); shaders.push(`${name} ${d}`);
        if (name === 'vs') vertex = { d, bytes: () => g.copy(at + off, size) };
        if (name === 'gs' && vertex) {   // (one module with its vertex shader, as backend.js makes it)
          const pair = `${vertex.d}+${d}`; if (atRunTime.has(pair)) continue;
          try { translate(vertex.bytes(), { geometry: g.copy(at + off, size) }); atRunTime.set(pair, true); log(`gpu: shader ${pair} translated at run time`); }
          catch (e) { atRunTime.set(pair, false); missing++; sayOnce(`shader ${pair} has no translation, and translating it at run time failed: ${e.message}`, d + e.message); }   // (a reason once, whichever vertex shader it is with)
          continue;
        }
        if (isSpirv(g.bytes(at + off, 20))) {
          // (the trailer: each stage's entry point and specialization constants, checked against the translation's JSON)
          trailer ??= psoTrailer(g, at, n, base + (kind === 1 ? GPU.PSO_TRAILER_COMPUTE : GPU.PSO_TRAILER_GRAPHICS)) || {};
          const t = trailer[(o - 8) / 16], stage = { cs: 'compute', vs: 'vertex', ps: 'pixel' }[name];
          if (t) shaders.push(`(${t.entry ?? 'its entry'}${t.spec.length ? ` ${t.spec.map(([i, v]) => `${i}=${v}`).join(' ')}` : ''})`);
          const j = dir && path.join(dir, 'shaders', `${d}.json`);
          if (j && fs.existsSync(j)) {
            const info = JSON.parse(fs.readFileSync(j, 'utf8'));
            if (t?.entry && !info.entries?.some((e) => e.name === t.entry && e.stage === stage)) wrong(`pipeline ${w[0]}: ${name} shader ${d} has no ${stage} entry point "${t.entry}"`);
            for (const [id, v] of t?.spec || []) if (info.frozen?.some((f) => f.id === id && f.bits !== v) && !said.has(`${d}|${id}|${v}`)) { said.add(`${d}|${id}|${v}`); log(`gpu: pipeline ${w[0]}: ${name} shader ${d}: specialization constant ${id} is ${v} here, frozen at its default when it was translated`); }
          }
        }
        if (!dir || fs.existsSync(path.join(dir, 'shaders', `${d}.wgsl`))) continue;
        if (!atRunTime.has(d)) {
          const bytes = g.copy(at + off, size), t0 = performance.now();
          if (isDxbc(bytes)) {
            try { translate(bytes); atRunTime.set(d, true); log(`gpu: shader ${d} translated at run time (${(performance.now() - t0).toFixed(1)} ms)`); }
            catch (e) { atRunTime.set(d, false); log(`gpu: ${name} shader ${d} of pipeline ${w[0]} has no translation, and translating it at run time failed: ${e.message}`); }
          } else atRunTime.set(d, false);
        }
        if (!atRunTime.get(d)) { missing++; log(`gpu: ${name} shader ${d} of pipeline ${w[0]} has no translation (run tools/shader-prep.mjs)`); }
      }
      if (tracing()) trace(`pipeline ${w[0]} ${kind ? 'compute' : 'graphics'} root ${w[1]}: ${shaders.join(', ')}`); break;
    }
    case GPU.R_EXECUTE: {
      if (tracing()) trace(`execute queue ${w[0] % EXECUTE_LATE}`);
      return execute(w);
    }
    case GPU.R_SIGNAL: { const f = g.addr(w[0], w[3]), v = BigInt(w[1]) | BigInt(w[2]) << 32n; if (tracing()) trace(`signal fence ${f.toString(16)} ${v}`); writeFence(f, v); fences.set(f, v); break; }
    case GPU.R_WAIT: { const f = g.addr(w[0], w[3]), v = BigInt(w[1]) | BigInt(w[2]) << 32n; if (tracing()) trace(`wait fence ${f.toString(16)} ${v}`); if (!(fences.get(f) >= v)) book.waited(); return g.u64(f + GPU.FENCE_VALUE) < v ? (async () => { while (g.u64(f + GPU.FENCE_VALUE) < v) await ring.waitEpoch(); })() : undefined; }
    case GPU.R_PRESENT: {
      if (tracing()) trace(`present ${w[0]} token ${w[1]}`); presents++; book.present();
      if (tracing()) { const f = book.stats.last; trace(`sent ${f.bytes} bytes in ${f.writes} writes: ${Object.entries(f).filter(([k, v]) => v && k !== 'bytes' && k !== 'writes').map(([k, v]) => `${k} ${v}`).join(', ')}`); }
      ring.set(GPU.H_PRESENTS, presents); ring.bump(); break;
    }
    default: if (isExplicit(op)) explicit(op, at, w); else if (tracing()) trace(`record ${R[op] || op} (${n} bytes)`);
    }
  };
  ring.run(capture ? capture.wrap(handle) : handle, process.env.SW_GPU_DRAWS === 'before');
  return { get presents() { return presents; }, get missing() { return missing; }, get errors() { return count.errors; }, pipes: pipes.stats,
    // (for a replay, tools/gpu-replay.mjs: what was sent, frame by frame; the pipelines made, as the page counts them: a
    // pipeline state or an explicit pipeline each; the draws)
    sentStats: book.stats, get pipelines() { return psos + count.pipelines; }, get draws() { return count.draws + listDraws; },
    // what the page's back end would have sent, in a line (sent.js), once a frame was presented
    sent: () => (book.stats.frames ? book.line() : ''), get verifyMissed() { return book.stats.verify?.missed ?? 0; },
    // one line about the explicit records, or '' if there were none
    summary: () => (count.records ? `gpu (null back end): ${count.shaders} shaders, ${count.pipelines} pipelines, ${count.samplers} samplers, ${count.passes} passes, ${count.draws} draws (${count.indices} vertices), `
      + `${count.bufferWrites} buffer and ${count.textureWrites} texture writes (${count.bytes} bytes), ${presents} presents; ${count.errors} of the records were inconsistent` : ''),
    // one line about the pipelines the lists' draws need (pipelines.js nullPipelines), or '' if there were none
    queriesLine: () => counts.line(),   // (with SW_GPU_COUNTS)
    pipelinesLine: () => (pipes.stats.made ? `gpu pipelines (null back end): ${pipes.stats.made} different pipelines drawn with${pipes.stats.foresight.pixel + pipes.stats.foresight.vertex ? `; ${pipes.stats.foresight.vertex} vertex and ${pipes.stats.foresight.pixel} pixel shaders made before their pipelines` : ''}${patches ? `; ${patches} draws of patches left out` : ''}` : '') };
}
