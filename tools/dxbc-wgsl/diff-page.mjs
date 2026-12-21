// SPDX-License-Identifier: GPL-2.0-or-later
// diff-page.mjs: one DXBC shader run twice on the same random inputs and the results compared, in a page with WebGPU
// (tools/dxbc-wgsl/diffcheck.mjs drives it in headless Chrome):
//   - its WGSL (web/gpu/dxbc2wgsl.js) on the GPU. A vertex shader's `main` is called from a compute shader that reads
//     its inputs from a buffer and writes its outputs to one. A pixel shader's `main` is called from a fragment shader
//     that writes, for its pixel, the inputs it got and the outputs `main` gave (nothing when it discarded), drawn
//     twice: one triangle over 8 x 8 pixels whose inputs are planes (so derivatives have something to measure), and
//     64 points of one pixel, each with inputs of its own (NaN, infinities, denormals and zeros among them). A compute
//     shader's `main` is called from one group of threads;
//   - its bytecode in the reference interpreter (dxbc-ref.mjs), from the inputs the GPU recorded (a compute shader's
//     first, which tells of a loop that would not end).
// Every output component (a compute shader's: every word of its unordered access views) the reference knows is compared:
// bit for bit where it is exact (integers, moves), within twice its error bound where it is a float the GPU may round
// differently (dxbc-ref.mjs says how the bound is kept).
// The inputs: constant buffers filled by how the shader reads each component (as a float: values between -2 and 2,
// some larger, some exactly 0 or 1; as an integer: -1 to 7 mostly, any 32 bits sometimes, but always -1 to 7 where a
// loop compares it, which keeps loop counts small), textures of
// half floats sampled with nearest filtering and random address modes (one level when the shader samples with an
// implicit level of detail, three otherwise), comparison samplers with a random function, depth textures of 16-bit
// unorm values.
import { translate } from '../../web/gpu/dxbc2wgsl.js';
import { load, run, UNKNOWN, EVENTS, asF, asU, unf16 } from './dxbc-ref.mjs';

const W = 8, H = 8, NPIX = W * H, NVERT = 64;
// a small PRNG (xorshift32)
function rng(seed) { let s = (seed >>> 0) || 0x9e3779b9; return () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; }; }
const SPECIAL = [0, -0, 1, -1, 0.5, 2, Infinity, -Infinity, NaN, 1e30, -1e30, 1e-30, 1e-40, -1e-40, 65504, 3e38];
const SMALL = [0, 1, -1, 0.5, 2, 0.25, 4, 10, -10, 100, -0.5, 3];
function floatOf(r, special) {
  const x = r();
  if (special && x < 0.12) return SPECIAL[Math.floor(r() * SPECIAL.length)];
  if (x < 0.22) return SMALL[Math.floor(r() * SMALL.length)];
  if (x < 0.32) return (r() * 2 - 1) * 100;
  return r() * 4 - 2;
}
const intOf = (r) => (r() < 0.92 ? Math.floor(r() * 9) - 1 : Math.floor(r() * 4294967296) | 0);
// (a component compared as an integer in a loop, 'l', is a small integer whatever else it is read as)
const word = (r, ty, special) => (ty.includes('l') ? (Math.floor(r() * 9) - 1) >>> 0 : ty.includes('f') || !ty ? asU(floatOf(r, special)) : intOf(r) >>> 0);

// ---- the translated WGSL, taken apart: its structs' fields ----
const fields = (code, name) => { const m = new RegExp(`struct ${name} \\{\\n([^}]*)\\}`).exec(code); return m ? m[1].split('\n').map((l) => l.trim().replace(/,$/, '')).filter(Boolean) : null; };
const field = (l) => { const m = /^(@\S+(?:\s+@\S+\([^)]*\))*)\s+(\w+): (.+)$/.exec(l.replace(/@interpolate\(([^)]*)\)/, (x, a) => `@interpolate(${a.replace(/ /g, '')})`)); return { attrs: m[1], name: m[2], type: m[3], words: /^vec4/.test(m[3]) ? 4 : /^array<f32, (\d+)>/.test(m[3]) ? +/^array<f32, (\d+)>/.exec(m[3])[1] : 1, scalar: (/<(\w+)>/.exec(m[3]) || [0, m[3].replace(/array<(\w+),.*/, '$1')])[1] }; };
const asWords = (expr, f) => f.type === 'bool' ? [`select(0u, 1u, ${expr})`] : /^array/.test(f.type) ? Array.from({ length: f.words }, (_, k) => `bitcast<u32>(${expr}[${k}])`) : f.words === 1 ? [f.scalar === 'u32' ? expr : `bitcast<u32>(${expr})`] : [0, 1, 2, 3].map((c) => `${f.scalar === 'u32' ? '' : 'bitcast<u32>'}(${expr}.${'xyzw'[c]})`);
const fromWords = (ws, f) => f.words === 1 ? (f.scalar === 'u32' ? ws[0] : `bitcast<${f.scalar}>(${ws[0]})`) : `bitcast<${f.type}>(vec4<u32>(${ws.join(', ')}))`;

// ---- resources: what the WGSL declares, made and filled; the same for the reference ----
const TEXDIM = { '1d': 'tex1d', '2d': 'tex2d', '2d_array': 'tex2darray', '3d': 'tex3d', cube: 'cube' };
const GUARD = 64, GUARDED = 0xa5a5a5a5;   // (64 words: 256 bytes, what WebGPU binds a buffer from)
function resources(dev, code, prog, r, views, opts) {
  const bind = { 0: [], 1: [], 2: [], 3: [] }, ref = { cb: {}, tex: {}, samp: {}, mem: {} }, made = [], bufs = {};
  // a buffer view's words, and how the shader's declaration says it is addressed
  // (an unordered access view is a part of its buffer, with GUARD words before and after it that must stay as they are)
  const buffer = (g, reg, name, d, usage) => {
    const how = d.stride ? { stride: d.stride } : d.raw ? {} : views[name], words = new Uint32Array(d.stride ? (g === 3 ? 512 : 32) * (d.stride >>> 2) : g === 3 ? 4096 : 256);
    for (let i = 0; i < words.length; i++) words[i] = r() < 0.6 ? asU(floatOf(r, false)) : Math.floor(r() * 9) - 1 >>> 0;
    const guard = g === 3 ? GUARD : 0, buf = dev.createBuffer({ size: words.byteLength + 8 * guard, usage: usage | GPUBufferUsage.COPY_DST | GPUBufferUsage.COPY_SRC }); made.push(buf);
    if (guard) dev.queue.writeBuffer(buf, 0, new Uint32Array(words.length + 2 * guard).fill(GUARDED));
    dev.queue.writeBuffer(buf, 4 * guard, words);
    bind[g].push({ binding: reg, resource: { buffer: buf, offset: 4 * guard, size: words.byteLength } }); ref.mem[name] = { words, guard, ...how }; bufs[name] = buf;
  };
  for (const m of code.matchAll(/^@group\((\d)\) @binding\((\d+)\) var(<[^>]*>)? (\w+): ([^;]+);$/gm)) {
    const [, g, b, space, name, type] = m, reg = +b;
    if (+g === 0) { // a constant buffer: by how each component is read
      const n = +/, (\d+)>/.exec(type)[1], words = new Uint32Array(n * 4), use = prog.uses.cb[reg] || {}, dyn = use['*'] || ['', '', '', ''];
      for (let e = 0; e < n; e++) for (let c = 0; c < 4; c++) words[e * 4 + c] = word(r, (use[e] || dyn)[c] || dyn[c], false);
      const buf = dev.createBuffer({ size: words.byteLength, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }); dev.queue.writeBuffer(buf, 0, words); made.push(buf);
      bind[0].push({ binding: reg, resource: { buffer: buf } }); ref.cb[reg] = words;
    } else if (+g === 2) {
      // (Chrome on Metal ignores a texel offset when the address mode repeats: measured, see docs/spec/shaders.md; there
      // a sampler used with offsets clamps)
      const cmp = type === 'sampler_comparison', modes = ['clamp-to-edge', 'repeat', 'mirror-repeat'], clampOnly = opts.offsetsClamp && withOffsets(prog).has(reg), pick = () => modes[clampOnly ? 0 : Math.floor(r() * 3)];
      const d = { magFilter: 'nearest', minFilter: 'nearest', mipmapFilter: 'nearest', addressModeU: pick(), addressModeV: pick(), addressModeW: pick() };
      const fns = ['never', 'less', 'equal', 'less-equal', 'greater', 'not-equal', 'greater-equal', 'always'];
      if (cmp) d.compare = fns[1 + Math.floor(r() * 6)];
      bind[2].push({ binding: reg, resource: dev.createSampler(d) });
      ref.samp[reg] = { address: [d.addressModeU, d.addressModeV, d.addressModeW].map((a) => ({ 'clamp-to-edge': 'clamp', repeat: 'wrap', 'mirror-repeat': 'mirror' }[a])), compare: d.compare || null };
    } else if (+g === 1 && type === 'array<u32>') buffer(1, reg, name, prog.srv[reg] || {}, GPUBufferUsage.STORAGE);
    else if (+g === 1) {
      const t = /^texture_(depth_)?(multisampled_)?(1d|2d_array|2d|3d|cube_array|cube)(?:<(\w+)>)?/.exec(type);
      if (t && t[2] && !t[1]) { const m = multisampled(dev, t[4], r, made); bind[1].push({ binding: reg, resource: m.tex.createView() }); ref.tex[reg] = m.ref; continue; }
      if (!t || t[2] || t[3] === 'cube_array' || (t[1] && t[3] !== '2d' && t[3] !== 'cube' && t[3] !== '2d_array')) throw new Error(`t${reg}: ${type} is not made by the check`);
      const depth = !!t[1], dim = t[3], kind = depth ? 'depth' : { f32: 'float', u32: 'uint', i32: 'sint' }[t[4]];
      const levels = prog.implicit.has(reg) ? 1 : 3, w0 = dim === 'cube' ? 4 : 7, h0 = dim === '1d' ? 1 : dim === 'cube' ? 4 : 5, layers = dim === 'cube' ? 6 : dim === '2d_array' ? 3 : 1, d0 = dim === '3d' ? 3 : 1;
      const format = depth ? 'depth16unorm' : { float: 'rgba16float', uint: 'rgba32uint', sint: 'rgba32sint' }[kind];
      const tex = dev.createTexture({ size: [w0, h0, Math.max(layers, d0)], mipLevelCount: dim === '1d' ? 1 : levels, format, dimension: dim === '1d' ? '1d' : dim === '3d' ? '3d' : '2d', usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
      made.push(tex);
      const rl = [];
      for (let m = 0; m < (dim === '1d' ? 1 : levels); m++) {
        const w = Math.max(1, w0 >> m), h = Math.max(1, h0 >> m), d = dim === '3d' ? Math.max(1, d0 >> m) : layers, n = w * h * d;
        const data = new Uint32Array(n * (depth ? 1 : 4));
        let bytes;
        if (depth) { const u = new Uint16Array(n); for (let i = 0; i < n; i++) { u[i] = 1 + Math.floor(r() * 65534); data[i] = asU(u[i] / 65535); } bytes = u; }
        else if (kind === 'float') { const u = new Uint16Array(n * 4); for (let i = 0; i < n * 4; i++) { u[i] = half(r); data[i] = asU(unf16(u[i])); } bytes = u; }
        else { for (let i = 0; i < n * 4; i++) data[i] = intOf(r) >>> 0; bytes = data; }
        const texel = depth ? 2 : kind === 'float' ? 8 : 16;
        // (rows padded to 256 bytes, as a copy from a buffer needs)
        const row = Math.ceil(w * texel / 256) * 256, padded = new Uint8Array(row * h * d), src = new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.byteLength);
        for (let j = 0; j < h * d; j++) padded.set(src.subarray(j * w * texel, (j + 1) * w * texel), j * row);
        dev.queue.writeTexture({ texture: tex, mipLevel: m, aspect: depth ? 'depth-only' : 'all' }, padded, { bytesPerRow: row, rowsPerImage: h }, [w, h, d]);
        rl.push({ w, h, d: dim === '3d' ? d : 1, data });
      }
      bind[1].push({ binding: reg, resource: tex.createView({ dimension: { '2d_array': '2d-array', cube: 'cube' }[dim] || dim }) });
      ref.tex[reg] = { dim: TEXDIM[dim], kind, layers, levels: rl };
    } else if (+g === 3) { // unordered access views: buffers, storage textures, and textures with atomics (a buffer of texels)
      if (name.endsWith('_size')) continue;   // (made with its texels)
      const st = /^texture_storage_(1d|2d|2d_array|3d)<(\w+), (\w+)>$/.exec(type), dim = st ? st[1] : { 2: '1d', 3: '2d', 5: '3d', 8: '2d_array' }[prog.uav[reg]?.dim];
      if (!st && !dim) { buffer(3, reg, name, prog.uav[reg] || {}, GPUBufferUsage.STORAGE); continue; }
      const w0 = 16, h0 = dim === '1d' ? 1 : 12, d0 = dim === '3d' || dim === '2d_array' ? 4 : 1, comps = st && st[2].startsWith('rgba') ? 4 : 1, words = new Uint32Array(w0 * h0 * d0 * comps);
      ref.mem[name] = { words, image: dim, w0, h0, d0, comps, format: st?.[2], one: st?.[2].endsWith('float') ? 0x3f800000 : 1 };
      if (st) {
        const tex = dev.createTexture({ size: [w0, h0, d0], format: st[2], dimension: dim.slice(0, 2), usage: GPUTextureUsage.STORAGE_BINDING | GPUTextureUsage.COPY_SRC }); made.push(tex); bufs[name] = tex;
        bind[3].push({ binding: reg, resource: tex.createView({ dimension: dim.replace('_', '-') }) });
      } else {
        const buf = storage(dev, words, made), size = dev.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }); made.push(size); dev.queue.writeBuffer(size, 0, new Uint32Array([w0, h0, d0, 0]));
        bufs[name] = buf; bind[3].push({ binding: reg, resource: { buffer: buf } }, { binding: 64 + reg, resource: { buffer: size } });
      }
    }
  }
  return { bind, ref, made, bufs };
}
// a texture of 4 samples (WebGPU's only other count): drawn a sample at a time from a buffer, as nothing copies into one
function multisampled(dev, scalar, r, made) {
  const w = 7, h = 5, samples = 4, n = w * h * samples, words = new Uint32Array(n * 4), kind = { f32: 'float', u32: 'uint', i32: 'sint' }[scalar];
  for (let i = 0; i < n * 4; i++) words[i] = kind === 'float' ? asU(unf16(0x2000 + Math.floor(r() * 0x2000) | (r() < 0.5 ? 0x8000 : 0))) : (Math.floor(r() * 9) - (kind === 'sint' ? 1 : 0)) >>> 0;
  const format = { float: 'rgba16float', uint: 'rgba16uint', sint: 'rgba16sint' }[kind];
  const tex = dev.createTexture({ size: [w, h], format, sampleCount: samples, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT }); made.push(tex);
  const module = dev.createShaderModule({ code: `@group(0) @binding(0) var<storage, read> h_w: array<vec4<u32>>;
@vertex fn vs(@builtin(vertex_index) n: u32) -> @builtin(position) vec4<f32> { return vec4<f32>(f32(n & 1u) * 4.0 - 1.0, f32(n >> 1u) * 4.0 - 1.0, 0.0, 1.0); }
@fragment fn fs(@builtin(position) p: vec4<f32>, @builtin(sample_index) s: u32) -> @location(0) vec4<${scalar}> { return bitcast<vec4<${scalar}>>(h_w[(s * ${h}u + u32(p.y)) * ${w}u + u32(p.x)]); }` });
  const pl = dev.createRenderPipeline({ layout: 'auto', vertex: { module }, fragment: { module, targets: [{ format }] }, multisample: { count: samples } });
  const enc = dev.createCommandEncoder(), pass = enc.beginRenderPass({ colorAttachments: [{ view: tex.createView(), loadOp: 'clear', storeOp: 'store' }] });
  pass.setPipeline(pl); pass.setBindGroup(0, dev.createBindGroup({ layout: pl.getBindGroupLayout(0), entries: [{ binding: 0, resource: { buffer: storage(dev, words, made) } }] }));
  pass.draw(3); pass.end(); dev.queue.submit([enc.finish()]);
  return { tex, ref: { dim: 'tex2dms', kind, layers: 1, samples, levels: [{ w, h, d: 1, data: words }] } };
}
// the samplers used with texel offsets
const withOffsets = (prog) => { // (gather4_po's: a constant from -8 to 7 is one too)
  const po = (i) => (i.op === 0x7f || i.op === 0x80) && i.ops[2].type === 4, ext = (i) => ((i.op >= 0x45 && i.op <= 0x4a) || i.op === 0x6d || i.op === 0x7e) && i.ext.some((e) => (e & 63) === 1 && (e >>> 9) & 0xfff);
  return new Set(prog.insts.filter((i) => po(i) || ext(i)).map((i) => i.ops[po(i) ? 4 : 3].idx[0].imm));
};
// a half float: mostly between -2 and 2, some exact small values, rarely an infinity or a NaN
function half(r) {
  const x = r();
  if (x < 0.01) return [0x7c00, 0xfc00, 0x7e00, 0x8000][Math.floor(r() * 4)];
  if (x < 0.15) return [0, 0x3c00, 0xbc00, 0x3800, 0x4000, 0x4400][Math.floor(r() * 6)];
  return (r() < 0.5 ? 0x8000 : 0) | (0x2000 + Math.floor(r() * 0x2000));   // (exponents -7 to 1)
}

// ---- comparing one component ----
// 'ok', 'unknown' or 'bad'
export function compare(gpu, bits, err, flg, asFloat) {
  if (flg & UNKNOWN) return 'unknown';
  if (gpu === bits) return 'ok';
  // (a value no float operation rounded, and that met no NaN, denormal or the like on its way, is the same bits: as
  // floats, any two small integers are denormals and any two small negative ones NaNs. But for a zero's sign, and, of an
  // output that is an f32, a denormal that became 0)
  if (!err && !(flg & ~UNKNOWN)) return (gpu | bits) << 1 === 0 || (asFloat && gpu << 1 === 0 && (bits & 0x7f800000) === 0) ? 'ok' : 'bad';
  const g = asF(gpu), v = asF(bits), tiny = 2 ** -125;
  if (v !== v) return g !== g ? 'ok' : 'bad';
  if (g !== g) return err === Infinity ? 'unknown' : 'bad';
  if (Math.abs(v) <= tiny && Math.abs(g) <= tiny && (err > 0 || (flg & 8) || isDenormalOrZero(v) || isDenormalOrZero(g))) return 'ok';   // (a zero's sign, a flushed denormal)
  if (!err) return 'bad';
  if (err === Infinity) return 'ok';
  if (!isFinite(v) || !isFinite(g)) return g === v ? 'ok' : Math.abs(g - v) <= 2 * err ? 'ok' : 'bad';
  // (and two units in the last place of the value: a GPU's compiler may fuse and reorder float operations across
  // instructions, as a Direct3D driver may where the HLSL did not say precise; measured on Metal, 2 ulps)
  return Math.abs(g - v) <= 2 * err + 2 * ulpOf(v) + tiny ? 'ok' : 'bad';
}
const ulpOf = (x) => { const e = (asU(x) >>> 23) & 0xff; return e === 0 ? 2 ** -149 : 2 ** (e - 150); };
const isDenormalOrZero = (x) => Math.abs(x) < 1.1754943508222875e-38;
const events = (f) => Object.entries(EVENTS).filter(([b]) => f & +b).map(([, n]) => n).join(', ') || 'none';

// ---- one shader ----
// opts: { seed, clipDistances }. Returns { stage, checked, unknown, bad, mismatches: [...], classes: { key: n }, note }
export async function check(dev, bytes, opts = {}) {
  const seed = opts.seed ?? 1, r = rng(seed ^ 0x5bd1e995);
  const { wgsl: made0, info } = translate(bytes, { clipDistances: opts.clipDistances ?? dev.features.has('clip-distances') });
  const prog = load(bytes);
  // (a typed buffer's view: 1, 2 or 4 words an element, told by the translation's override; 1 for atomics)
  const views = {}; let wgsl = made0;
  for (const x of info.resources) if (x.texel) {
    const name = x.texel.replace('_view', ''), atomic = made0.includes(`var<storage, read_write> ${name}: array<atomic<u32>>`), n = atomic ? 1 : [1, 2, 4][Math.floor(r() * 3)];
    views[name] = { typed: n, one: x.texelClass === 'f' ? 0x3f800000 : 1 };
    wgsl = wgsl.replace(new RegExp(`^override ${x.texel}: u32 = .*$`, 'm'), `const ${x.texel}: u32 = ${{ f: { 1: 41, 2: 16, 4: 2 }, u: { 1: 42, 2: 17, 4: 3 }, i: { 1: 43, 2: 18, 4: 4 } }[x.texelClass][n]}u;`);
  }
  const res = { stage: info.stage, checked: 0, unknown: 0, bad: 0, mismatches: [], classes: {} };
  const made = [];
  dev.pushErrorScope('validation');
  try {
    const rs = resources(dev, wgsl, prog, r, views, opts); made.push(...rs.made);
    if (info.stage === 'vertex') await vertex(dev, wgsl, info, prog, rs, r, res, made, opts);
    else if (info.stage === 'pixel') await pixel(dev, wgsl, info, prog, rs, r, res, made, opts);
    else await compute(dev, wgsl, prog, rs, r, res, made);
  } finally {
    const e = await dev.popErrorScope();
    if (e) res.gpuError = e.message.slice(0, 300);
    for (const x of made) x.destroy();
  }
  return res;
}
// a GPU error scope around fn
async function scoped(dev, fn) {
  dev.pushErrorScope('validation'); dev.pushErrorScope('out-of-memory');
  let v, err;
  try { v = await fn(); } catch (e) { err = e; }
  const e1 = await dev.popErrorScope(), e2 = await dev.popErrorScope();
  if (err) throw err;
  if (e1 || e2) throw new Error((e1 || e2).message);
  return v;
}
const storage = (dev, words, made) => { const b = dev.createBuffer({ size: Math.max(16, words.byteLength), usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST | GPUBufferUsage.COPY_SRC }); dev.queue.writeBuffer(b, 0, words); made.push(b); return b; };
async function readBack(dev, buf, size, made) {
  const rb = dev.createBuffer({ size, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST }); made.push(rb);
  const enc = dev.createCommandEncoder(); enc.copyBufferToBuffer(buf, 0, rb, 0, size); dev.queue.submit([enc.finish()]);
  await rb.mapAsync(GPUMapMode.READ); const out = new Uint32Array(rb.getMappedRange().slice(0)); rb.unmap(); return out;
}
// a pipeline layout of every binding the code declares (an 'auto' one would leave out those it does not use)
function layoutOf(dev, code, compute) {
  const groups = [[], [], [], []], F = GPUShaderStage.FRAGMENT, V = GPUShaderStage.VERTEX, C = GPUShaderStage.COMPUTE, all = compute ? C : V | F;
  for (const m of code.matchAll(/^@group\((\d)\) @binding\((\d+)\) var(<[^>]*>)? \w+: ([^;]+);$/gm)) {
    const g = +m[1], binding = +m[2], space = m[3] || '', type = m[4];
    let e;
    const st = /^texture_storage_(\w+)<(\w+), (\w+)>$/.exec(type);
    if (st) e = { storageTexture: { access: { write: 'write-only', read_write: 'read-write', read: 'read-only' }[st[3]], format: st[2], viewDimension: st[1].replace('_', '-') } };
    else if (space.startsWith('<uniform')) e = { buffer: { type: 'uniform' } };
    else if (space.startsWith('<storage')) e = { buffer: { type: space.includes('read_write') ? 'storage' : 'read-only-storage' } };
    else if (type === 'sampler') e = { sampler: { type: 'non-filtering' } };   // (all nearest; also next to a depth texture)
    else if (type === 'sampler_comparison') e = { sampler: { type: 'comparison' } };
    else {
      const t = /^texture_(depth_)?(multisampled_)?(1d|2d_array|2d|3d|cube_array|cube)(?:<(\w+)>)?/.exec(type);
      e = { texture: { sampleType: t[1] ? 'depth' : { f32: t[2] ? 'unfilterable-float' : 'float', u32: 'uint', i32: 'sint' }[t[4]], viewDimension: t[3].replace('_', '-'), multisampled: !!t[2] } };
    }
    // (the check's own: its record is written by the fragment shader, its vertices read by the vertex one)
    const visibility = compute ? C : binding === 900 ? F : binding === 901 && g === 3 ? V : g === 3 ? F : all;
    groups[g].push({ binding, visibility, ...e });
  }
  const bgl = groups.map((entries) => dev.createBindGroupLayout({ entries }));
  return { bgl, layout: dev.createPipelineLayout({ bindGroupLayouts: bgl }) };
}
function bindGroups(dev, lay, rs, extra) {
  return [0, 1, 2, 3].map((g) => [g, dev.createBindGroup({ layout: lay.bgl[g], entries: [...rs.bind[g], ...(g === 3 ? extra : [])] })]);
}

// ---- a vertex shader: its main called from a compute shader ----
async function vertex(dev, wgsl, info, prog, rs, r, res, made, opts) {
  const ins = (fields(wgsl, 'VsIn') || []).map(field), outs = (fields(wgsl, 'VsOut') || []).map(field);
  const temps = opts.trace ? [...wgsl.matchAll(/^var<private> (r\d+): vec4<u32>;$/gm)].map((m) => m[1]) : [];
  const inWords = 4 * Math.max(1, prog.maxIn + 1), outWords = outs.reduce((n, f) => n + f.words, 0) + 4 * temps.length, tempAt = outWords - 4 * temps.length;
  // inputs, by register: what the shader reads each component as
  const vin = new Uint32Array(NVERT * inWords);
  for (let n = 0; n < NVERT; n++) for (let reg = 0; reg <= prog.maxIn; reg++) for (let c = 0; c < 4; c++) vin[n * inWords + reg * 4 + c] = word(r, (prog.uses.v[reg] || ['', '', '', ''])[c], n >= NVERT / 2);
  // (SV_VertexID is the vertex's number, SV_InstanceID 0: what the compute shader gives main)
  for (const e of prog.isg) if (e.sysval === 6 || e.sysval === 8) for (let n = 0; n < NVERT; n++) vin[n * inWords + e.register * 4 + Math.log2(e.mask & -e.mask)] = e.sysval === 6 ? n : 0;
  const body = [], set = [];
  for (const f of ins) {
    if (f.attrs.includes('vertex_index')) set.push(`h_i.${f.name} = h_n;`);
    else if (f.attrs.includes('instance_index')) set.push(`h_i.${f.name} = 0u;`);
    else { const reg = +/@location\((\d+)\)/.exec(f.attrs)[1]; set.push(`h_i.${f.name} = ${fromWords([0, 1, 2, 3].map((c) => `h_vin[h_n * ${inWords}u + ${reg * 4 + c}u]`), f)};`); }
  }
  let at = 0;
  for (const f of outs) { for (const e of asWords(`h_o.${f.name}`, f)) body.push(`h_rec[h_n * ${outWords}u + ${at++}u] = ${e};`); }
  temps.forEach((t, k) => { for (let c = 0; c < 4; c++) body.push(`h_rec[h_n * ${outWords}u + ${tempAt + 4 * k + c}u] = ${t}.${'xyzw'[c]};`); });
  const code = wgsl.replace(/^@vertex\nfn main\(/m, 'fn main(') + `
@group(3) @binding(900) var<storage, read_write> h_rec: array<u32>;
@group(3) @binding(901) var<storage, read> h_vin: array<u32>;
@compute @workgroup_size(64) fn h_main(@builtin(global_invocation_id) h_id: vec3<u32>) {
  let h_n = h_id.x;
  if (h_n >= ${NVERT}u) { return; }
${ins.length ? '  var h_i: VsIn;\n' + set.map((s) => '  ' + s).join('\n') + '\n' : ''}  ${outs.length ? 'let h_o = ' : ''}main(${ins.length ? 'h_i' : ''});
${body.map((s) => '  ' + s).join('\n')}
}
`;
  const rec = storage(dev, new Uint32Array(NVERT * Math.max(1, outWords)), made), vbuf = storage(dev, vin, made);
  self.phase = 'vertex: pipeline';
  const pl = await scoped(dev, async () => {
    const module = dev.createShaderModule({ code });
    const msgs = (await module.getCompilationInfo()).messages.filter((m) => m.type === 'error');
    if (msgs.length) throw new Error(`WGSL: ${msgs.map((m) => `${m.lineNum}: ${m.message}`).join(' | ')}`);
    const lay = layoutOf(dev, code, true);
    return Object.assign(await dev.createComputePipelineAsync({ layout: lay.layout, compute: { module, entryPoint: 'h_main' } }), { lay });
  });
  const enc = dev.createCommandEncoder(), pass = enc.beginComputePass(); pass.setPipeline(pl);
  for (const [g, bg] of bindGroups(dev, pl.lay, rs, [{ binding: 900, resource: { buffer: rec } }, { binding: 901, resource: { buffer: vbuf } }])) pass.setBindGroup(g, bg);
  pass.dispatchWorkgroups(Math.ceil(NVERT / 64)); pass.end(); dev.queue.submit([enc.finish()]);
  self.phase = 'vertex: run';
  const got = await readBack(dev, rec, NVERT * Math.max(1, outWords) * 4, made);
  self.phase = 'vertex: reference';
  // the reference, 32 vertices at a time
  const where = []; // each recorded word: [register, component] of the output it is, and whether that is an f32
  const posReg = prog.osg.find((e) => e.sysval === 1)?.register;
  const clipAt = []; for (const e of [...prog.osg].filter((e) => e.sysval === 2).sort((a, b) => a.index - b.index)) for (let c = 0; c < 4; c++) if (e.mask & (1 << c)) clipAt.push([e.register, c]);
  for (const f of outs) {
    if (f.name === 'pos') for (let c = 0; c < 4; c++) where.push([posReg, c, true]);
    else if (f.name === 'clip') for (let k = 0; k < f.words; k++) where.push([...clipAt[k], true]);
    else { const reg = +/@location\((\d+)\)/.exec(f.attrs)[1]; for (let c = 0; c < 4; c++) where.push([reg, c, f.scalar === 'f32']); }
  }
  const masks = {}; for (const e of prog.osg) if (e.register !== 0xffffffff) masks[e.register] = (masks[e.register] || 0) | e.mask;
  for (let n0 = 0; n0 < NVERT; n0 += 32) {
    const input = (l, reg) => (reg <= prog.maxIn ? Array.from(vin.subarray((n0 + l) * inWords + reg * 4, (n0 + l) * inWords + reg * 4 + 4)) : null);
    const tl = opts.trace && opts.trace.draw === 'vertex' && opts.trace.n >= n0 && opts.trace.n < n0 + 32 ? opts.trace.n - n0 : -1;
    let trace = null;
    if (tl >= 0) {
      res.trace = []; res.traceIn = Array.from({ length: prog.maxIn + 1 }, (_, reg) => input(tl, reg)?.map((u) => asF(u)));
      res.gpuTemps = temps.map((t, k) => Array.from(got.subarray(opts.trace.n * outWords + tempAt + 4 * k, opts.trace.n * outWords + tempAt + 4 * k + 4)).map((u) => +asF(u).toPrecision(6)));
      trace = { lane: tl, log: (i, src, dst) => res.trace.push([i.op.toString(16), src.map((u) => +asF(u).toPrecision(6)).join(' '), dst && dst.map((x) => +x.toPrecision(6)).join(' ')]) };
    }
    const out = run(prog, { lanes: 32, trace, input, cb: rs.ref.cb, tex: rs.ref.tex, samp: rs.ref.samp, mem: rs.ref.mem });
    if (trace) res.refTemps = Array.from({ length: trace.temps.length / 4 }, (_, k) => trace.temps.slice(4 * k, 4 * k + 4).map((u) => +asF(u).toPrecision(6)));
    if (out.runaway) { res.note = 'a loop did not end on these inputs'; return; }
    for (let l = 0; l < 32; l++) {
      const lane = out.lanes[l], n = n0 + l;
      where.forEach(([reg, c, isF], k) => {
        if (reg === undefined || !(masks[reg] & (1 << c))) return;
        const o = lane.o[reg]; if (!o) return;
        tally(res, 'vertex', n, reg, c, got[n * outWords + k], o.bits[c], o.err[c], lane.unknown ? UNKNOWN : o.flg[c] | lane.flow, isF);
      });
    }
  }
}
function tally(res, draw, n, reg, c, gpu, bits, err, flg, asFloat = false) {
  const v = compare(gpu, bits, err, flg, asFloat);
  if (v === 'unknown') { res.unknown++; return; }
  res.checked++;
  if (v === 'ok') return;
  res.bad++;
  const key = events(flg & ~UNKNOWN);
  if (!res.classes[key]) { res.classes[key] = 0; res.mismatches.push({ draw, n, reg, c, gpu: gpu >>> 0, ref: bits >>> 0, gpuF: asF(gpu), refF: asF(bits), err, events: key }); }
  res.classes[key]++;
}

// ---- a compute shader: one group of it, at a place of its own ----
// The reference runs first: a loop that does not end on these inputs would keep the GPU busy for minutes. What is
// compared is every word of every unordered access view after it.
async function compute(dev, wgsl, prog, rs, r, res, made) {
  const [gx, gy, gz] = prog.group, G = [0, 1, 2].map(() => Math.floor(r() * 2)), lanes = gx * gy * gz;
  const sys = (l, type) => { const at = [l % gx, Math.floor(l / gx) % gy, Math.floor(l / (gx * gy))]; return type === 36 ? [l, 0, 0, 0] : type === 33 ? [...G, 0] : type === 34 ? [...at, 0] : [at[0] + G[0] * gx, at[1] + G[1] * gy, at[2] + G[2] * gz, 0]; };
  self.phase = 'compute: reference';
  const reference = () => run(prog, { lanes, sys, cb: rs.ref.cb, tex: rs.ref.tex, samp: rs.ref.samp, mem: rs.ref.mem, maxIter: 1024, maxSteps: 4e6 / lanes });
  let out = reference();
  if (out.runaway) { // once more with small integers in every buffer
    for (const [k, m] of Object.entries(rs.ref.mem)) if (!m.image) { for (let i = 0; i < m.words.length; i++) m.words[i] = Math.floor(r() * 5); dev.queue.writeBuffer(rs.bufs[k], 4 * (m.guard || 0), m.words); }
    out = reference();
  }
  if (out.note) { res.note = out.note; return; }
  const params = /^fn main\(([^)]*(?:\([^)]*\)[^)]*)*)\) \{$/m.exec(wgsl)[1], names = [...params.matchAll(/b(\d\d): /g)].map((m) => +m[1]), size = `vec3<u32>(${gx}u, ${gy}u, ${gz}u)`, at = `vec3<u32>(${G.map((x) => `${x}u`).join(', ')})`;
  const args = names.map((n) => ({ 32: `h_l + ${at} * ${size}`, 33: at, 34: 'h_l', 36: 'h_x' }[n]));
  const code = wgsl.replace(/^@compute @workgroup_size\([^)]*\)\nfn main\(.*\) \{$/m, () => `fn main(${params.replace(/@builtin\(\w+\) /g, '')}) {`) + `
@compute @workgroup_size(${gx}, ${gy}, ${gz}) fn h_main(@builtin(local_invocation_id) h_l: vec3<u32>, @builtin(local_invocation_index) h_x: u32) { main(${args.join(', ')}); }
`;
  self.phase = 'compute: pipeline';
  const pl = await scoped(dev, async () => {
    const module = dev.createShaderModule({ code });
    const msgs = (await module.getCompilationInfo()).messages.filter((m) => m.type === 'error');
    if (msgs.length) throw new Error(`WGSL: ${msgs.map((m) => `${m.lineNum}: ${m.message}`).join(' | ')}`);
    const lay = layoutOf(dev, code, true);
    return Object.assign(await dev.createComputePipelineAsync({ layout: lay.layout, compute: { module, entryPoint: 'h_main' } }), { lay });
  });
  const enc = dev.createCommandEncoder(), pass = enc.beginComputePass(); pass.setPipeline(pl);
  for (const [g, bg] of bindGroups(dev, pl.lay, rs, [])) pass.setBindGroup(g, bg);
  pass.dispatchWorkgroups(1); pass.end();
  // (a storage texture to a buffer first: rows of 256 bytes)
  const back = [];
  for (const [k, m] of Object.entries(rs.ref.mem)) if (k[0] === 'u') {
    if (!m.format) { back.push([k, m, rs.bufs[k], m.words.byteLength + 8 * (m.guard || 0)]); continue; }
    const tb = dev.createBuffer({ size: 256 * m.h0 * m.d0, usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST }); made.push(tb);
    enc.copyTextureToBuffer({ texture: rs.bufs[k] }, { buffer: tb, bytesPerRow: 256, rowsPerImage: m.h0 }, [m.w0, m.h0, m.d0]); back.push([k, m, tb, 256 * m.h0 * m.d0]);
  }
  dev.queue.submit([enc.finish()]);
  self.phase = 'compute: run';
  for (const [k, m, buf, bytes] of back) {
    const all = await readBack(dev, buf, bytes, made), g = m.guard || 0, got = all.subarray(g, all.length - g), o = out.mem[k], raw = new DataView(all.buffer);
    for (let i = 0; i < g; i++) for (const at of [i, all.length - g + i]) if (all[at] !== GUARDED) tally(res, 'past the view', at - g, k, 0, all[at], GUARDED, 0, 0);
    // (words that depend on the order the threads came in, as a list each appends to: the reference took one order, and
    // how many words are not among its own is said apart, in the JSON's `sets`: no proof, but a list lost or doubled shows)
    if (!m.format && o.f.some((f) => f & UNKNOWN)) { const n = new Map(); for (let i = 0; i < o.b.length; i++) { n.set(got[i], (n.get(got[i]) || 0) + 1); n.set(o.b[i], (n.get(o.b[i]) || 0) - 1); } (res.sets ??= {})[k] = [...n.values()].reduce((t, x) => t + Math.max(0, x), 0); }
    for (let i = 0; i < o.b.length; i++) {
      if (!m.format) { tally(res, 'group', i, k, 0, got[i], o.b[i], o.e[i], o.f[i]); continue; }
      const t = Math.floor(i / m.comps), c = i % m.comps, row = Math.floor(t / m.w0) * 256, x = t % m.w0, v = asF(o.b[i]);
      if (m.format.includes('32')) { tally(res, 'group', t, k, c, raw.getUint32(row + (x * m.comps + c) * 4, true), o.b[i], o.e[i], o.f[i]); continue; }
      // (what the format keeps of the value)
      const [g, want, err] = m.format === 'rgba8unorm' ? [raw.getUint8(row + x * 4 + c) / 255, Math.max(0, Math.min(1, v)), 1 / 255] : [unf16(raw.getUint16(row + (x * 4 + c) * 2, true)), v, Math.abs(v) * 2 ** -10 + 2 ** -24];
      tally(res, 'group', t, k, c, asU(g), asU(want), o.e[i] + err, o.f[i] | (v !== v || Math.abs(v) > 65000 ? UNKNOWN : 0));
    }
  }
}

// ---- a pixel shader: its main called from a fragment shader that records ----
async function pixel(dev, wgsl, info, prog, rs, r, res, made, opts) {
  for (const [k, m] of Object.entries(rs.ref.mem)) if (k[0] === 'u') m.unknown = true;   // (every pixel writes there: nothing read back is known)
  const ins = (fields(wgsl, 'PsIn') || []).map(field), outs = (fields(wgsl, 'PsOut') || []).map(field);
  const locs = ins.filter((f) => f.attrs.startsWith('@location'));
  const hasPos = ins.some((f) => f.name === 'pos');
  // what is recorded a pixel: a word (1 reached, 2 finished), the inputs, the outputs
  let at = 1; const inAt = {}, outAt = {};
  for (const f of ins) { inAt[f.name] = at; at += f.words; }
  for (const f of outs) { outAt[f.name] = at; at += f.words; }
  // (with --trace, the temporaries after main too)
  const temps = opts.trace ? [...wgsl.matchAll(/^var<private> (r\d+): vec4<u32>;$/gm)].map((m) => m[1]) : [], tempAt = at;
  at += 4 * temps.length;
  const S = at, P = hasPos ? 'h_i.pos' : 'h_p';
  // the vertices: position, then each location's 4 words
  const vw = 4 + 4 * locs.length;
  const verts = [];
  // A: one triangle over the 8 x 8 pixels (left part of the target), each input a plane a + b x + c y
  const planes = locs.map((f) => [0, 1, 2, 3].map(() => (f.scalar === 'f32' ? [floatOf(r, false), (r() * 2 - 1) * 0.25, (r() * 2 - 1) * 0.25] : [intOf(r), 0, 0])));
  for (const [x, y, nx, ny] of [[0, H, -1, -1], [2 * W, H, 3, -1], [0, -H, -1, 3]]) {
    const v = [asU(nx), asU(ny), asU(0.5), asU(1)];
    locs.forEach((f, k) => { for (let c = 0; c < 4; c++) { const [a, b, cc] = planes[k][c]; v.push(f.scalar === 'f32' ? asU(Math.fround(a + b * x + cc * y)) : a >>> 0); } });
    verts.push(...v);
  }
  // B: a point a pixel (right part), each with inputs of its own and a w of its own
  const pointW = [];
  for (let k = 0; k < NPIX; k++) {
    const px = k % W, py = Math.floor(k / W), w = [1, 0.5, 2, 3.5, 0.25][Math.floor(r() * 5)], z = 0.1 + 0.8 * r();
    pointW.push(w);
    const v = [asU(((px + 0.5) / W * 2 - 1) * w), asU((1 - (py + 0.5) / H * 2) * w), asU(z * w), asU(w)];
    locs.forEach((f) => { for (let c = 0; c < 4; c++) v.push(f.scalar === 'f32' ? asU(floatOf(r, k >= NPIX / 2)) : intOf(r) >>> 0); });
    verts.push(...v);
  }
  const vbuf = storage(dev, new Uint32Array(verts), made);
  const rec = storage(dev, new Uint32Array(2 * NPIX * S), made);
  const hv = locs.map((f) => `  ${f.attrs} ${f.name}: ${f.type},`).join('\n');
  const code = wgsl.replace(/^@fragment\nfn main\(/m, 'fn main(') + `
@group(3) @binding(900) var<storage, read_write> h_rec: array<u32>;
@group(3) @binding(901) var<storage, read> h_vin: array<u32>;
struct H_V {
  @builtin(position) h_pos: vec4<f32>,
${hv}
}
@vertex fn h_vs(@builtin(vertex_index) h_n: u32) -> H_V {
  var o: H_V;
  let b = h_n * ${vw}u;
  o.h_pos = bitcast<vec4<f32>>(vec4<u32>(h_vin[b], h_vin[b + 1u], h_vin[b + 2u], h_vin[b + 3u]));
${locs.map((f, k) => `  o.${f.name} = ${fromWords([0, 1, 2, 3].map((c) => `h_vin[b + ${4 + 4 * k + c}u]`), f)};`).join('\n')}
  return o;
}
@fragment fn h_fs(${hasPos ? '' : '@builtin(position) h_p: vec4<f32>'}${ins.length ? `${hasPos ? '' : ', '}h_i: PsIn` : ''}) -> @location(0) u32 {
  let h_b = (u32(${P}.x) + u32(${P}.y) * ${2 * W}u) * ${S}u;
  h_rec[h_b] = 1u;
${ins.flatMap((f) => asWords(`h_i.${f.name}`, f).map((e, k) => `  h_rec[h_b + ${inAt[f.name] + k}u] = ${e};`)).join('\n')}
  ${outs.length ? 'let h_o = ' : ''}main(${ins.length ? 'h_i' : ''});
${outs.flatMap((f) => asWords(`h_o.${f.name}`, f).map((e, k) => `  h_rec[h_b + ${outAt[f.name] + k}u] = ${e};`)).join('\n')}
${temps.map((t, k) => [0, 1, 2, 3].map((c) => `  h_rec[h_b + ${tempAt + 4 * k + c}u] = ${t}.${'xyzw'[c]};`).join('\n')).join('\n')}
  h_rec[h_b] = 2u;
  return 1u;
}
`;
  self.phase = 'pixel: pipelines';
  const [pl, plPoints, lay] = await scoped(dev, async () => {
    const module = dev.createShaderModule({ code });
    const msgs = (await module.getCompilationInfo()).messages.filter((m) => m.type === 'error');
    if (msgs.length) throw new Error(`WGSL: ${msgs.map((m) => `${m.lineNum}: ${m.message}`).join(' | ')}`);
    const lay = layoutOf(dev, code, false);
    const d = (topology) => ({ layout: lay.layout, vertex: { module, entryPoint: 'h_vs' }, fragment: { module, entryPoint: 'h_fs', targets: [{ format: 'r32uint' }] }, primitive: { topology, frontFace: 'ccw', cullMode: 'none' } });
    return [...await Promise.all([dev.createRenderPipelineAsync(d('triangle-list')), dev.createRenderPipelineAsync(d('point-list'))]), lay];
  });
  const target = dev.createTexture({ size: [2 * W, H], format: 'r32uint', usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC }); made.push(target);
  const enc = dev.createCommandEncoder();
  const pass = enc.beginRenderPass({ colorAttachments: [{ view: target.createView(), loadOp: 'clear', storeOp: 'store', clearValue: [0, 0, 0, 0] }] });
  const extra = [{ binding: 900, resource: { buffer: rec } }, { binding: 901, resource: { buffer: vbuf } }];
  pass.setPipeline(pl); for (const [g, bg] of bindGroups(dev, lay, rs, extra)) pass.setBindGroup(g, bg);
  pass.setViewport(0, 0, W, H, 0, 1); pass.draw(3, 1, 0, 0);
  pass.setPipeline(plPoints);
  pass.setViewport(W, 0, W, H, 0, 1); pass.draw(NPIX, 1, 3, 0);
  pass.end(); dev.queue.submit([enc.finish()]);
  self.phase = 'pixel: draws';
  const got = await readBack(dev, rec, 2 * NPIX * S * 4, made);
  // (the target: 2 where the fragment was kept. What a discard decides: SwiftShader lets a fragment that discarded in
  // a loop still write its storage, which WGSL's helper invocations must not)
  const tb = dev.createBuffer({ size: 256 * H, usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST | GPUBufferUsage.STORAGE }); made.push(tb);
  { const e = dev.createCommandEncoder(); e.copyTextureToBuffer({ texture: target }, { buffer: tb, bytesPerRow: 256 }, [2 * W, H]); dev.queue.submit([e.finish()]); }
  const kept = await readBack(dev, tb, 256 * H, made);
  self.phase = 'pixel: reference';

  // ---- the reference on what the GPU recorded ----
  const posReg = prog.isg.find((e) => e.sysval === 1)?.register, ffReg = prog.isg.find((e) => e.sysval === 9), siReg = prog.isg.find((e) => e.sysval === 10);
  const recOf = (px, py) => (py * 2 * W + px) * S;
  // D3D's inputs of a pixel from its record (and for a helper lane of a point, the point's record at another pixel)
  const inputsOf = (base, px, py, w) => (reg) => {
    if (reg === posReg) { const b = base + inAt.pos; return [asU(px + 0.5), asU(py + 0.5), got[b + 2], asU(w)]; }
    const f = ins.find((f2) => f2.name === `l${reg}`);
    const v = f ? Array.from(got.subarray(base + inAt[f.name], base + inAt[f.name] + 4)) : [0, 0, 0, 0];
    if (ffReg && reg === ffReg.register) v[Math.log2(ffReg.mask & -ffReg.mask)] = got[base + inAt.ff] ? 0xffffffff : 0;
    if (siReg && reg === siReg.register) v[Math.log2(siReg.mask & -siReg.mask)] = got[base + inAt.si];
    return f || reg === posReg || (ffReg && reg === ffReg.register) || (siReg && reg === siReg.register) ? v : null;
  };
  const outRegs = prog.osg.filter((e) => e.register !== 0xffffffff && (e.sysval === 0 || e.sysval === 64));
  const depthOut = outs.some((f) => f.name === 'depth');
  const compareLane = (lane, base, draw, n) => {
    const at = base / S, px = at % (2 * W), py = Math.floor(at / (2 * W)), st = got[base] && (kept[py * 64 + px] === 1 ? 2 : 1);
    if (st === 0) { res.bad++; if (!res.classes['not drawn']) { res.classes['not drawn'] = 0; res.mismatches.push({ draw, n, events: 'not drawn' }); } res.classes['not drawn']++; return; }
    if (lane.discard === UNKNOWN || lane.unknown) { res.unknown++; return; }
    if ((st === 1) !== lane.discard) { res.checked++; res.bad++; const key = (lane.discard ? 'discard: the GPU did not' : 'discard: the GPU did, the reference not') + (lane.flow ? ` (${events(lane.flow)})` : ''); if (!res.classes[key]) { res.classes[key] = 0; res.mismatches.push({ draw, n, discard: lane.discard, gpu: st, events: key }); } res.classes[key]++; return; }
    res.checked++;
    if (lane.discard) return;
    for (const e of outRegs) {
      const o = lane.o[e.register], f = outs.find((x) => x.name === `t${e.register}`); if (!o || !f) continue;
      for (let c = 0; c < 4; c++) if (e.mask & (1 << c)) tally(res, draw, n, e.register, c, got[base + outAt[f.name] + c], o.bits[c], o.err[c], o.flg[c] | lane.flow, f.scalar === 'f32');
    }
    if (depthOut) tally(res, draw, n, 'depth', 0, got[base + outAt.depth], lane.depth.bits, lane.depth.err, lane.depth.flg);
  };
  const quads = prog.deriv;
  // (a trace of the reference on one pixel, for diffcheck.mjs --trace)
  const traceOf = (lane, input, base) => {
    res.gpuTemps = temps.map((t, k) => Array.from(got.subarray(base + tempAt + 4 * k, base + tempAt + 4 * k + 4)).map((u) => +asF(u).toPrecision(6)));
    res.trace = []; res.traceIn = [0, 1, 2, 3, 4, 5, 6, 7].map((reg) => input(reg)?.map((u) => asF(u))); res.samplers = rs.ref.samp; res.textures = Object.fromEntries(Object.entries(rs.ref.tex).map(([k, t]) => [k, { dim: t.dim, kind: t.kind, w: t.levels[0].w, h: t.levels[0].h, data: Array.from(t.levels[0].data.slice(0, 64)).map((u) => +asF(u).toPrecision(6)) }]));
    return { lane, log: (i, src, dst) => res.trace.push([i.op.toString(16), src.map((u) => +asF(u).toPrecision(6)).join(' '), dst && dst.map((x) => +x.toPrecision(6)).join(' ')]) };
  };
  // A: the triangle's pixels, 8 quads (or 32 pixels) at a time
  for (let k0 = 0; k0 < NPIX; k0 += 32) {
    const pix = [];
    for (let l = 0; l < 32; l++) {
      const k = k0 + l;
      if (quads) { const q = k >> 2, qx = q % (W / 2), qy = Math.floor(q / (W / 2)); pix.push([2 * qx + (k & 1), 2 * qy + ((k >> 1) & 1)]); }
      else pix.push([k % W, Math.floor(k / W)]);
    }
    const tl = opts.trace && opts.trace.draw === 'triangle' ? pix.findIndex(([x, y]) => y * W + x === opts.trace.n) : -1;
    const trace = tl >= 0 ? traceOf(tl, (reg) => inputsOf(recOf(...pix[tl]), pix[tl][0], pix[tl][1], 1)(reg), recOf(...pix[tl])) : null;
    const out = run(prog, { lanes: 32, quads, trace, input: (l, reg) => inputsOf(recOf(...pix[l]), pix[l][0], pix[l][1], 1)(reg), cb: rs.ref.cb, tex: rs.ref.tex, samp: rs.ref.samp, mem: rs.ref.mem });
    if (out.runaway) { res.note = 'a loop did not end on these inputs'; return; }
    out.lanes.forEach((lane, l) => compareLane(lane, recOf(...pix[l]), 'triangle', pix[l][1] * W + pix[l][0]));
    if (trace) res.refTemps = Array.from({ length: trace.temps.length / 4 }, (_, k) => trace.temps.slice(4 * k, 4 * k + 4).map((u) => +asF(u).toPrecision(6)));
  }
  // B: the points; with derivatives, each point is a quad of its own (the other three lanes helpers with its inputs)
  const per = quads ? 8 : 32;
  for (let k0 = 0; k0 < NPIX; k0 += per) {
    const lanes = [];
    for (let j = 0; j < per; j++) {
      const k = k0 + j, px = k % W, py = Math.floor(k / W), base = recOf(W + px, py);
      if (!quads) { lanes.push({ base, px, py, k, real: true }); continue; }
      for (let q = 0; q < 4; q++) { const hx = (px & ~1) + (q & 1), hy = (py & ~1) + (q >> 1); lanes.push({ base, px: hx, py: hy, k, real: hx === px && hy === py }); }
    }
    const tl = opts.trace && opts.trace.draw === 'points' ? lanes.findIndex((x) => x.k === opts.trace.n && x.real) : -1;
    const trace = tl >= 0 ? traceOf(tl, (reg) => inputsOf(lanes[tl].base, W + lanes[tl].px, lanes[tl].py, pointW[lanes[tl].k])(reg), lanes[tl].base) : null;
    // (SV_Position.w: Direct3D's is the vertex's w, WebGPU gives 1 / w, the translation 1 / (1 / w): two roundings)
    const inputErr = (l, reg, c) => (reg === posReg && c === 3 ? 2 * 2 ** (Math.floor(Math.log2(pointW[lanes[l].k])) - 23) : 0);
    const out = run(prog, { lanes: lanes.length, quads, trace, inputErr, input: (l, reg) => inputsOf(lanes[l].base, W + lanes[l].px, lanes[l].py, pointW[lanes[l].k])(reg), cb: rs.ref.cb, tex: rs.ref.tex, samp: rs.ref.samp, mem: rs.ref.mem });
    if (out.runaway) { res.note = 'a loop did not end on these inputs'; return; }
    out.lanes.forEach((lane, l) => { if (lanes[l].real) compareLane(lane, lanes[l].base, 'points', lanes[l].k); });
    if (trace) res.refTemps = Array.from({ length: trace.temps.length / 4 }, (_, k) => trace.temps.slice(4 * k, 4 * k + 4).map((u) => +asF(u).toPrecision(6)));
  }
}
