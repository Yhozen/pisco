// SPDX-License-Identifier: GPL-2.0-or-later
// The null GPU back end (Node): consumes the ring, completes fences and presents at once, checks that every
// pipeline's shaders were translated (shaders/<digest>.wgsl beside the app; a DXBC shader without them is translated
// here, from the bytes its pipeline state carries, as the page's back end does), and can write a text trace.
// A SPIR-V pipeline's trailer (its stages' entry points and specialization constants) is checked against the
// translations' JSON: an entry point the translation lacks is an error (counted as the explicit records' are); a
// constant frozen at build time to another value is said once.
// Work that only moves bytes of guest memory runs for real (buffer copies between buffers with backing, the
// console's memory operations); nothing is drawn.
// The explicit records (Direct3D 9's) are checked for what WebGPU would refuse and counted: every shader a
// pipeline names exists and has its entry point, a pipeline's bind layout and vertex layout are what its shaders
// declare, every draw gives its pipeline's bindings and buffers, in a pass whose formats are the pipeline's, and
// writes stay inside what they write to. summary() says how many of each there were and how many were wrong.
//   SW_GPU_TRACE=<file>   one line per record and command;  SW_GPU_TRACE_FRAME=<n>: only between presents n and n+1
import fs from 'node:fs'; import path from 'node:path';
import { GPU } from './cmd.gen.js';
import { Ring, words } from './ring.js';
import { memWrite, memFill, memCopy, memWait } from './memops.js';
import { isExplicit, readShader, readSampler, readPipeline, readPass, readDraw, shaderInterface } from './records.js';
import { translate, isDxbc } from './dxbc2wgsl.js';
import { isSpirv, shaderDigest, psoTrailer } from './spirv.js';
import { nullPipelines } from './pipelines.js';

const R = Object.fromEntries(Object.entries(GPU).filter(([k]) => k.startsWith('R_')).map(([k, v]) => [v, k.slice(2)]));
const L = Object.fromEntries(Object.entries(GPU).filter(([k]) => k.startsWith('L_')).map(([k, v]) => [v, k.slice(2)]));
// a shader blob's digest: a DXBC container's bytes 4 to 20; a SPIR-V module's (size: its bytes) the SHA-256 of them (spirv.js)
export function digestOf(g, at, size) {
  const head = g.bytes(at, 4);
  if (size && head[0] === 0x03 && head[1] === 0x02 && head[2] === 0x23 && head[3] === 0x07) return shaderDigest(g.copy(at, size));
  return Buffer.from(g.bytes(at + 4, 16)).toString('hex');
}
// a DXGI format's texel block: its side (4 for the block-compressed formats BC1 to BC7) and its bytes. Before, every
// texel was taken as 4 bytes, so each write of BC1, BC4, an 8- or 16-bit format, and each level of a compressed
// texture smaller than 4 x 4, was counted as inconsistent (Testing Chambers counted 952 of its 1,526 while it loads)
export function dxgiBlock(f) {
  if ((f >= 70 && f <= 84) || (f >= 94 && f <= 99)) return [4, f <= 72 || (f >= 79 && f <= 81) ? 8 : 16];
  return [1, f >= 1 && f <= 4 ? 16 : f >= 5 && f <= 8 ? 12 : f >= 9 && f <= 22 ? 8 : (f >= 48 && f <= 59) || f === 85 || f === 86 || f === 115 ? 2 : f >= 60 && f <= 65 ? 1 : 4];
}

export function startNull(memory, addr, { dir, log, wide = false }) {
  const ring = new Ring(memory, addr, wide), g = ring.g;
  const tracePath = process.env.SW_GPU_TRACE, onlyFrame = process.env.SW_GPU_TRACE_FRAME;
  const out = tracePath ? fs.openSync(tracePath, 'w') : -1;
  let presents = 0, missing = 0;
  const atRunTime = new Map();   // digest -> translated at run time (true) or not translatable (false)
  const said = new Set();       // what is logged once
  const trace = (s) => { if (out >= 0 && (onlyFrame === undefined || +onlyFrame === presents)) fs.writeSync(out, s + '\n'); };
  const fences = new Map(), res = new Map();
  const u64 = (lo, hi) => hi * 4294967296 + lo;
  const copy = (d, doff, s, soff, n) => { if (!d?.backing || !s?.backing) return; g.refresh(); g.u8.copyWithin(d.backing + doff, s.backing + soff, s.backing + soff + n); };
  const pipes = nullPipelines(GPU);   // (the pipelines the page's back end would make for the lists' draws, pipelines.js)
  async function execute(w) {
    let replay = 0; pipes.begin();
    for (let i = 1; i < w.length;) {
      const op = w[i] & 0xFFFF, len = w[i] >>> 16, a = w.subarray(i + 1, i + 1 + len), work = replay <= 0;
      pipes.word(op, a, work);
      trace(`  ${L[op] || op} ${Array.from(a.subarray(0, Math.min(len, 12))).join(' ')}${len > 12 ? ' …' : ''}`);
      replay -= 1 + len; i += 1 + len;
      if (op === GPU.L_REPLAY) { replay = a[0]; continue; }
      if (!work) continue;
      switch (op) {
      case GPU.L_COPY_BUFFER: copy(res.get(a[0]), u64(a[1], a[2]), res.get(a[3]), u64(a[4], a[5]), u64(a[6], a[7])); break;
      case GPU.L_COPY_RESOURCE: { const d = res.get(a[0]), s = res.get(a[1]); if (d?.dim === 0 && s?.dim === 0) copy(d, 0, s, 0, Math.min(d.size, s.size)); break; }
      case GPU.L_MEM_WRITE: memWrite(g, a); break;
      case GPU.L_MEM_FILL: memFill(g, a); break;
      case GPU.L_MEM_COPY: memCopy(g, a); break;
      case GPU.L_MEM_WAIT: await memWait(g, a, log); break;
      default: break;
      }
    }
  }
  const writeFence = (fence, v) => { g.refresh(); g.dv.setBigUint64(fence + GPU.FENCE_VALUE, v, true); ring.bump(); };
  // ---- the explicit records ----
  const shaders = new Map(), samplers = new Set(), pipelines = new Map(), count = { records: 0, shaders: 0, samplers: 0, pipelines: 0, passes: 0, draws: 0, indices: 0, bufferWrites: 0, textureWrites: 0, bytes: 0, errors: 0 };
  let target = null;
  const wrong = (s) => { if (count.errors++ < 10) log(`gpu: ${s}`); };
  const VERTEX_BYTES = { 2: 16, 6: 12, 16: 8, 41: 4, 28: 4, 30: 4 };   // DXGI formats of vertex attributes: their sizes
  function explicit(op, at, w) {
    count.records++;
    switch (op) {
    case GPU.R_SHADER: {
      const s = readShader(g, at), face = shaderInterface(s.code); count.shaders++;
      if (shaders.has(s.id)) wrong(`shader ${s.id} is made twice`);
      if (!s.code.trim() || (!face.vertex && !face.fragment)) wrong(`shader ${s.id} is empty or has no entry point "main"`);
      shaders.set(s.id, face); trace(`shader ${s.id} (${s.code.length} bytes, ${face.vertex ? 'vertex' : 'fragment'})`); break;
    }
    case GPU.R_SAMPLER: { const s = readSampler(g, at); samplers.add(s.id); count.samplers++; trace(`sampler ${s.id} address ${s.u} ${s.v} ${s.w} filters ${s.mag} ${s.min} ${s.mip} anisotropy ${s.anisotropy}`); break; }
    case GPU.R_PIPELINE: {
      const p = readPipeline(g, at), vs = shaders.get(p.vs), fs = shaders.get(p.fs); count.pipelines++; pipelines.set(p.id, p);
      trace(`pipeline ${p.id} vs ${p.vs} fs ${p.fs} topology ${p.topology} cull ${p.cull} colour ${p.colorFormat} depth ${p.depthFormat} bindings ${p.bindings.map((b) => `${b.binding}:${b.kind}`).join(' ')} attributes ${p.attributes.map((a) => `${a.location}@${a.buffer}+${a.offset}`).join(' ')}`);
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
      if (p.topology < 1 || p.topology > 5 || (!p.colorFormat && !p.depthFormat)) wrong(`pipeline ${p.id}: topology ${p.topology}, no target`);
      break;
    }
    case GPU.R_WRITE_BUFFER: {
      const r = res.get(w[0]); count.bufferWrites++; count.bytes += w[2]; trace(`write buffer ${w[0]} +${w[1]} ${w[2]} bytes mode ${w[3]}`);
      if (!r || r.dim !== 0) wrong(`a write to buffer ${w[0]}, which does not exist`);
      else if (w[1] % 4 || w[2] % 4 || w[1] + w[2] > Math.max(16, Math.ceil(r.size / 4) * 4)) wrong(`a write of ${w[2]} bytes at ${w[1]} to buffer ${w[0]} of ${r.size}`);
      break;
    }
    case GPU.R_WRITE_TEXTURE: {
      // (rows of a block-compressed format are rows of 4 x 4 blocks; a level smaller than a block is written as one
      // whole block, which WebGPU's writeTexture takes: its copy may fill the level's last blocks)
      const r = res.get(w[0]), mip = w[1], [block, bytes] = dxgiBlock(r?.format); count.textureWrites++; count.bytes += w[8] * Math.ceil(w[6] / block) * w[7]; trace(`write texture ${w[0]} level ${mip} ${w[2]},${w[3]},${w[4]} ${w[5]}x${w[6]}x${w[7]}`);
      if (!r || r.dim === 0) { wrong(`a write to texture ${w[0]}, which does not exist`); break; }
      const side = (v) => Math.max(1, v >> mip), blocks = (v) => Math.ceil(side(v) / block) * block;
      if (mip >= r.mips || w[2] % block || w[3] % block || w[2] + w[5] > blocks(r.width) || w[3] + w[6] > blocks(r.height) || w[4] + w[7] > (r.dim === 3 ? side(r.depth) : r.depth || 1)) wrong(`a write to texture ${w[0]} level ${mip} outside it`);
      else if (w[8] < Math.ceil(w[5] / block) * bytes) wrong(`a write to texture ${w[0]} level ${mip} with rows of ${w[8]} bytes, shorter than ${w[5]} texels of format ${r.format}`);
      break;
    }
    case GPU.R_READ_TEXTURE: {   // no pixels here: the guest's bytes stay as they are
      const r = res.get(w[0]), mip = w[1], side = (v) => Math.max(1, v >> mip); count.readbacks = (count.readbacks || 0) + 1; trace(`read texture ${w[0]} level ${mip} layer ${w[2]} ${w[3]}x${w[4]}`);
      if (!r || r.dim !== 2) { wrong(`a read of texture ${w[0]}, which is no 2D texture`); break; }
      if (mip >= r.mips || w[2] >= (r.depth || 1) || w[3] !== side(r.width) || w[4] !== side(r.height) || w[5] < w[3]) wrong(`a read of texture ${w[0]} that is not one whole level of it`);
      break;
    }
    case GPU.R_PASS: {
      const p = readPass(g, at), c = res.get(p.color), d = p.depth ? res.get(p.depth) : null; count.passes++; target = null;
      trace(`pass colour ${p.color} level ${p.mip} depth ${p.depth}${p.clearColor ? ' clear colour' : ''}${p.clearDepth != null ? ' clear depth' : ''}`);
      if (!c || c.dim === 0 || !(c.flags & 1)) { wrong(`a pass on ${p.color}, which is no render target`); break; }
      // (the depth buffer has the size of the level drawn into: level 1 of a 32x32 texture takes a 16x16 one)
      if (p.depth && (!d || !(d.flags & 2) || d.width !== Math.max(1, c.width >> p.mip) || d.height !== Math.max(1, c.height >> p.mip))) { wrong(`a pass with depth buffer ${p.depth}, which is none or of another size`); break; }
      target = { color: c, depth: d, colorId: p.color }; break;
    }
    case GPU.R_VIEWPORT: trace(`viewport ${Array.from(g.f32.subarray(at / 4, at / 4 + 6)).join(' ')}`); break;
    case GPU.R_DRAW: {
      const d = readDraw(g, at), p = pipelines.get(d.pipeline); count.draws++; count.indices += d.count * d.instances;
      trace(`draw pipeline ${d.pipeline} ${d.indexed ? 'indexed ' : ''}${d.count} x${d.instances} first ${d.first} base ${d.baseVertex} buffers ${d.vertexBuffers.map((b) => b.join('+')).join(' ')} bindings ${d.bindings.join(' ')} uniforms ${d.uniformBytes}`);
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
      break;
    }
    default: break;
    }
  }
  // (SW_GPU_DRAWS=before: the ring read as before, ring.js runBefore; docs/rendering.md#the-switch)
  ring.run(async (op, at, n) => {
    const w = words(g, at, isExplicit(op) ? Math.min(n >> 2, 16) : n >> 2);   // an explicit record's first words: its bytes (a texture's) are not copied
    switch (op) {
    case GPU.R_RESOURCE: pipes.resource(w[0], w[2], w[8]); res.set(w[0], { dim: w[1], format: w[2], size: u64(w[3], w[4]), width: w[3], height: w[5], depth: w[6], mips: w[7], flags: w[9], backing: g.addr(w[11], w[14] ?? 0) }); trace(`resource ${w[0]} dim ${w[1]} format ${w[2]} ${w[3]}x${w[5]}x${w[6]} mips ${w[7]} flags ${w[9]} heap ${w[10]}${res.get(w[0]).backing ? ` backing 0x${res.get(w[0]).backing.toString(16)}` : ''}`); break;
    case GPU.R_DESTROY: res.delete(w[0]); trace(`destroy ${w[0]}`); break;
    case GPU.R_ROOTSIG: trace(`root signature ${w[0]} (${w[1]} bytes)`); break;
    case GPU.R_PSO: {
      const kind = w[2], base = at + 16, shaders = [];
      pipes.pso(w[0], Array.from({ length: kind === 1 ? 0 : w[3] }, (_, i) => g.u32[(at + 16 + 656 + 32 * i + 16) / 4]), kind);
      const stages = kind === 1 ? [[8, 'cs']] : [[8, 'vs'], [24, 'ps'], [40, 'ds'], [56, 'hs'], [72, 'gs']];
      let trailer;
      for (const [o, name] of stages) {
        const off = Number(g.u64(base + o)), size = Number(g.u64(base + o + 8));
        if (!off || !size) continue;
        const d = digestOf(g, at + off, size); shaders.push(`${name} ${d}`);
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
      trace(`pipeline ${w[0]} ${kind ? 'compute' : 'graphics'} root ${w[1]}: ${shaders.join(', ')}`); break;
    }
    case GPU.R_EXECUTE: {
      trace(`execute queue ${w[0]}`);
      await execute(w);
      break;
    }
    case GPU.R_SIGNAL: { const f = g.addr(w[0], w[3]), v = BigInt(w[1]) | BigInt(w[2]) << 32n; trace(`signal fence ${f.toString(16)} ${v}`); writeFence(f, v); fences.set(f, v); break; }
    case GPU.R_WAIT: { const f = g.addr(w[0], w[3]), v = BigInt(w[1]) | BigInt(w[2]) << 32n; trace(`wait fence ${f.toString(16)} ${v}`); while (g.u64(f + GPU.FENCE_VALUE) < v) await ring.waitEpoch(); break; }
    case GPU.R_PRESENT: trace(`present ${w[0]} token ${w[1]}`); presents++; ring.set(GPU.H_PRESENTS, presents); ring.bump(); break;
    default: if (isExplicit(op)) explicit(op, at, w); else trace(`record ${R[op] || op} (${n} bytes)`);
    }
  }, process.env.SW_GPU_DRAWS === 'before');
  return { get presents() { return presents; }, get missing() { return missing; }, get errors() { return count.errors; }, pipes: pipes.stats,
    // one line about the explicit records, or '' if there were none
    summary: () => (count.records ? `gpu (null back end): ${count.shaders} shaders, ${count.pipelines} pipelines, ${count.samplers} samplers, ${count.passes} passes, ${count.draws} draws (${count.indices} vertices), `
      + `${count.bufferWrites} buffer and ${count.textureWrites} texture writes (${count.bytes} bytes), ${presents} presents; ${count.errors} of the records were inconsistent` : ''),
    // one line about the pipelines the lists' draws need (pipelines.js nullPipelines), or '' if there were none
    pipelinesLine: () => (pipes.stats.made ? `gpu pipelines (null back end): ${pipes.stats.made} different pipelines drawn with` : '') };
}
