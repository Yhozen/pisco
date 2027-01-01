// SPDX-License-Identifier: GPL-2.0-or-later
// dxbc2wgsl: one Direct3D shader of shader model 4.0 to 5.0 (a DXBC container with an SHDR or SHEX chunk) to WGSL.
//   import { translate } from './dxbc2wgsl.js'; const { wgsl, info } = translate(bytes);
// Plain JavaScript, no Node module: tools/shader-prep.mjs runs it when an image is built (its command line is
// tools/dxbc-wgsl/dxbc2wgsl.mjs), and the GPU back ends (backend.js in the page, null.js in Node) run it on a shader
// the app made at run time that has no translation in the image.
// The contract with the GPU back end (docs/spec/shaders.md) is dxil2spv's: one entry point `main`; constant buffer b<r>
// at @group(0) @binding(r), shader resource t<r> at group 1, sampler s<r> at group 2, unordered access u<r> at group 3;
// vertex inputs at their signature register as location, listed by semantic in the JSON; a vertex shader's outputs and
// a pixel shader's inputs at their signature register too, so the two link by location.
// Registers are kept as vec4<u32> and read as f32, i32 or u32 by bitcast, as the bytecode is typeless. Input or output
// registers addressed by a register (dcl_indexRange, v[r0.x + 1]) are one array, vreg or oreg. What WebGPU has no
// counterpart for is approximated and named in the JSON's `notes`; what cannot be approximated throws.
// A vertex shader's SV_ClipDistance is WebGPU's clip_distances (the device needs the feature 'clip-distances'): with
// { clipDistances: false }, or withoutClipDistances() on the WGSL, it is dropped instead.
// WebGPU has no geometry stage. A vertex shader with a geometry shader that makes one triangle strip of each point
// (`geometry`: its bytes) is one vertex shader, called once for each vertex of the strip (stripOfPoints and besideVertex, below).
// One that passes each triangle on is the vertex shader with its outputs named again (passedOn). Any other that makes
// triangle strips of points, lines or triangles is called once for each corner of each triangle it may make, and reads
// its vertices itself (trianglesOf, readingVertices). WebGPU has no output for
// the target's layer either: a vertex shader's SV_RenderTargetArrayIndex is marked for the host (layered, below).
const STAGES = ['pixel', 'vertex', 'geometry', 'hull', 'domain', 'compute'];
const SWZ = 'xyzw';
// DXIL's resource kinds (the numbers dxil2spv writes as `resourceKind`)
const KIND = { 1: 10, 2: 1, 3: 2, 4: 3, 5: 4, 6: 5, 7: 6, 8: 7, 9: 8, 10: 9, 11: 11, 12: 12 };
// The most storage buffers a stage may have before some are read through textures: what Chrome's adapters offer (10 on
// Metal), so that a translation is the same for every device
const SAT1 = 'fn _sat1(v: f32) -> f32 { return select(saturate(v), 0.0f, (bitcast<u32>(v) & 0x7fffffffu) > 0x7f800000u); }';   // (Direct3D's saturate of a NaN is 0)
export const CB_ROWS = 4096;   // (rows of 16 bytes: 64 KiB, the largest constant buffer of Direct3D and the least WebGPU binds)
const MAX_STORAGE = 10;
export const ROW_TEXELS = 4096;   // (a buffer read through a texture: rgba32uint texels, this many a row)
const f32 = new Float32Array(1), u32 = new Uint32Array(f32.buffer);
const hex = (v) => `0x${(v >>> 0).toString(16)}u`;

// ---- the container ----
export function chunks(b) {
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
  if (b.length < 32 || dv.getUint32(0, true) !== 0x43425844) throw new Error('not a DXBC container');
  const n = dv.getUint32(28, true), out = {};
  for (let i = 0; i < n; i++) {
    const o = dv.getUint32(32 + 4 * i, true), tag = String.fromCharCode(b[o], b[o + 1], b[o + 2], b[o + 3]), size = dv.getUint32(o + 4, true);
    out[tag] = b.subarray(o + 8, o + 8 + size);
  }
  return out;
}
export function signature(c, tag) {
  if (!c) return [];
  const dv = new DataView(c.buffer, c.byteOffset, c.byteLength), n = dv.getUint32(0, true), off = dv.getUint32(4, true);
  const wide = tag.endsWith('1'), five = tag === 'OSG5', size = wide ? 32 : five ? 28 : 24, out = [];
  const str = (o) => { let s = ''; while (c[o]) s += String.fromCharCode(c[o++]); return s; };
  for (let i = 0; i < n; i++) {
    let o = off + i * size; if (wide || five) o += 4; // the stream
    const name = str(dv.getUint32(o, true)), index = dv.getUint32(o + 4, true), sysval = dv.getUint32(o + 8, true);
    const type = dv.getUint32(o + 12, true), register = dv.getUint32(o + 16, true), mask = c[o + 20], rw = c[o + 21];
    out.push({ name, index, sysval, type: [null, 'u', 'i', 'f'][type] || 'f', register, mask, rw });
  }
  return out;
}
// Whether a pipeline with a hull and a domain shader can be drawn without them: its vertex shader makes a position, and
// everything its pixel shader reads, in the registers it reads it from (bytes: the two containers; no pixel shader: null)
export function drawnFlat(vs, ps) {
  const of = (b, a, b1, five) => { const c = chunks(b); return signature(c[a] || c[b1] || (five && c.OSG5), c[a] ? a : c[b1] ? b1 : 'OSG5'); };
  if (!isDxbc(vs) || (ps && !isDxbc(ps))) return false;
  const made = of(vs, 'OSGN', 'OSG1', true);
  if (!made.some((e) => e.sysval === 1)) return false;   // (SV_Position)
  return !ps || of(ps, 'ISGN', 'ISG1').every((e) => e.sysval || !e.rw || made.some((m) => m.register === e.register && m.index === e.index && m.name.toUpperCase() === e.name.toUpperCase() && !(e.rw & ~m.mask)));
}

// ---- the tokens ----
function operand(w, p) {
  const t = w[p++], op = { type: (t >> 12) & 0xff, comps: [0, 1, 4, 0][t & 3], mask: 0xf, swz: [0, 1, 2, 3], mod: 0, idx: [] };
  if (op.comps === 4) {
    const mode = (t >> 2) & 3;
    if (mode === 0) op.mask = (t >> 4) & 0xf;
    else if (mode === 1) op.swz = [0, 1, 2, 3].map((i) => (t >> (4 + 2 * i)) & 3);
    else { const s = (t >> 4) & 3; op.swz = [s, s, s, s]; op.select = true; }
  }
  let ext = t >>> 31;
  while (ext) { const e = w[p++]; if ((e & 0x3f) === 1) op.mod = (e >> 6) & 0xff; ext = e >>> 31; }
  if (op.type === 4 || op.type === 5) { op.imm = []; for (let i = 0; i < op.comps * (op.type === 5 ? 2 : 1); i++) op.imm.push(w[p++]); return [op, p]; }
  const dims = (t >> 20) & 3;
  for (let d = 0; d < dims; d++) {
    const rep = (t >> (22 + 3 * d)) & 7, ix = { imm: 0, rel: null };
    if (rep === 0 || rep === 3) ix.imm = w[p++];
    else if (rep === 1 || rep === 4) { ix.imm = w[p + 1]; p += 2; } // (64-bit: the low word)
    if (rep >= 2) [ix.rel, p] = operand(w, p);
    op.idx.push(ix);
  }
  return [op, p];
}
function decode(code) {
  const w = new Uint32Array(code.buffer.slice(code.byteOffset, code.byteOffset + (code.byteLength & ~3)));
  const version = w[0], len = Math.min(w[1], w.length), insts = [];
  for (let p = 2; p < len;) {
    const t = w[p], opc = t & 0x7ff;
    let n = (t >> 24) & 0x7f;
    if (opc === 0x35) n = w[p + 1];
    if (!n) throw new Error(`a zero-length instruction at ${p}`);
    const ins = { opc, t, at: p, w: w.subarray(p, p + n), ops: [], ext: [] };
    let q = p + 1, ext = t >>> 31;
    if (opc !== 0x35) while (ext) { const e = w[q++]; ins.ext.push(e); ext = e >>> 31; }
    ins.q = q - p;
    if ((opc < 0x58 && opc !== 0x35) || (opc >= 0x6c && opc <= 0x6f) || (opc >= 0x75 && opc <= 0x8e && opc !== 0x78) || (opc >= 0xa3 && opc <= 0xea && opc !== 0xce))
      while (q < p + n) { let o; [o, q] = operand(w, q); ins.ops.push(o); }
    insts.push(ins);
    p += n;
  }
  return { type: version >>> 16, major: (version >> 4) & 0xf, minor: version & 0xf, insts };
}

// ---- WGSL ----
const vt = (ty, n) => { const s = { f: 'f32', i: 'i32', u: 'u32' }[ty]; return n === 1 ? s : `vec${n}<${s}>`; };
function fmtF(bits, used) {
  u32[0] = bits; const f = f32[0], e = (bits >>> 23) & 0xff;
  if (e === 0xff || (e === 0 && (bits & 0x7fffff))) { used.bf = true; return `_bf(${hex(bits)})`; }
  if (f === 0) return bits ? '-0.0f' : '0.0f';
  for (let p = 1; p <= 9; p++) { const s = f.toPrecision(p); if (Math.fround(+s) === f) return `${s.includes('e') || s.includes('.') ? s : s + '.0'}f`.replace('e+', 'e'); }
  return `${f}f`;
}
// instructions whose result WGSL may refuse to compute from constants: float arithmetic that overflows or has no value,
// integer arithmetic that overflows, divides by zero or shifts too far, packing of floats out of half's range
const MAY_FAIL = new Set([0x00, 0x0e, 0x0f, 0x10, 0x11, 0x19, 0x2f, 0x32, 0x38, 0x44, 0x4b, 0x81, 0x1e, 0x23, 0x26, 0x28, 0x29, 0x2a, 0x55, 0x4e, 0x51, 0x52, 0x84, 0x85, 0x82, 0x4d, 0x1b, 0x1c]);
const TWO_DST = new Set([0x4d, 0x4e, 0x26, 0x51, 0x84, 0x85, 0x8e]);   // sincos, udiv, imul, umul, uaddc, usubb, swapc
const PER_COMPONENT = new Set([0x00, 0x38, 0x32, 0x36, 0x37]);   // add, mul, mad, mov, movc: a component from those of its place
const lit = (ty, bits, used) => ty === 'f' ? fmtF(bits, used) : ty === 'u' ? hex(bits) : `bitcast<i32>(${hex(bits)})`;

// ---- a texture's texels as words ----
// A texture a shader changes in a way WGSL has not (atomics; the bits of a 32-bit integer stored into a texture of
// another format): the declarations of its texels as a buffer of words, at `binding`, and of its size (x, y, layers or
// depth, and the words from a row to the next) at binding + 64, and where a texel is. One outside the texture is the
// buffer's last word, which is no texel.
export const texelWords = (name, binding, atomic) => [`@group(3) @binding(${binding}) var<storage, read_write> ${name}: array<${atomic ? 'atomic<u32>' : 'u32'}>;`, `@group(3) @binding(${64 + binding}) var<uniform> ${name}_size: vec4<u32>;`,
  `fn ${name}_at(p: vec3<u32>) -> u32 { return select((p.z * ${name}_size.y + p.y) * ${name}_size.w + p.x, arrayLength(&${name}) - 1u, any(p >= ${name}_size.xyz)); }`];
export const texelSize = (register) => ({ kind: 'uavsize', space: 0, register, count: 1, resourceKind: 0, group: 3, binding: 64 + register });

// The same texture as one, for a device with atomics on textures (the native host's: small, of 32 bits; large, of 64): no copies
// to and fro. Such an atomic gives nothing back there, so a shader that takes what one gives keeps its words, and a signed
// one's or an exchange has none. Returned: { code, info }, the given ones where nothing changes
export function texelsOnTexture(code, info, { small, large }) {
  const RK = { 2: '2d', 4: '3d', 7: '2d_array' }, AT = { '2d': 'p.xy', '3d': 'p', '2d_array': 'p.xy, p.z' }, OPS = { max: 'Max', min: 'Min', add: 'Add', and: 'And', or: 'Or', xor: 'Xor' }, done = new Set();
  for (const r of info.resources) {
    if (!r.texels || !(r.wide ? large : small) || !RK[r.resourceKind]) continue;
    const n = `u${r.binding}`, used = Array.from(code.matchAll(new RegExp(`^fn ${n}_(\\w+)\\(`, 'gm')), (m) => m[1]), ops = used.filter((w) => !['at', 'load', 'store', 'dims'].includes(w));
    if (ops.some((w) => !OPS[w] || (r.wide && w !== 'max' && w !== 'min'))) continue;
    // (each call: its result has a name nothing in the rest of the function says again. One of 64 bits, whose number is a pair, gives nothing where nothing
    // asks. long: of an image from before 2027, whose translations have numbers of 64 bits there, and always give one)
    const long = r.wide && new RegExp(`^fn ${n}_(?:load\\(p: vec3<u32>\\) -> vec4<u64>|\\w+\\(p: vec3<u32>, v: (?:vec4<)?u64)`, 'm').test(code), pair = r.wide && !long, [T, zero] = long ? ['u64', '0lu'] : ['u32', '0u'];
    if (pair && ops.some((w) => new RegExp(`^fn ${n}_${w}\\([^)]*\\) ->`, 'm').test(code))) continue;
    const calls = ops.length && !pair ? [...code.matchAll(new RegExp(`^(.*)\\b${n}_(?:${ops.join('|')})\\(`, 'gm'))].filter((m) => !m[1].startsWith('fn ')) : [];
    if (calls.some((m) => { const name = /^\s*let (\w+) = $/.exec(m[1])?.[1]; if (!name) return !/^\s*_ = $/.test(m[1]); const end = code.indexOf('\n}\n', m.index); return new RegExp(`\\b${name}\\b`).test(code.slice(m.index + m[0].length, end < 0 ? undefined : end)); })) continue;
    const dim = RK[r.resourceKind], at = AT[dim], both = '(u64(v.y) << 32u) | u64(v.x)';
    code = code.replace(new RegExp(`^@group\\(3\\) @binding\\(${r.binding}\\) var<storage, read_write> ${n}: .*$`, 'm'), `@group(3) @binding(${r.binding}) var ${n}: texture_storage_${dim}<${r.wide ? 'r64uint' : 'r32uint'}, atomic>;`)
      .replace(new RegExp(`^@group\\(3\\) @binding\\(${64 + r.binding}\\) var<uniform> ${n}_size: .*\\n`, 'm'), '').replace(new RegExp(`^fn ${n}_at\\(.*\\n`, 'm'), '')
      .replace(new RegExp(`^fn ${n}_(\\w+)\\(.*$`, 'gm'), (x, w) => ({ load: pair ? `fn ${n}_load(p: vec3<u32>) -> vec2<u32> { let w = textureLoad(${n}, ${at}).x; return vec2<u32>(u32(w), u32(w >> 32u)); }` : `fn ${n}_load(p: vec3<u32>) -> vec4<${T}> { return textureLoad(${n}, ${at}); }`,
        store: pair ? `fn ${n}_store(p: vec3<u32>, v: vec2<u32>) { textureStore(${n}, ${at}, vec4<u64>(${both}, 0lu, 0lu, 1lu)); }` : `fn ${n}_store(p: vec3<u32>, v: vec4<${T}>) { textureStore(${n}, ${at}, v); }`, dims: `fn ${n}_dims() -> vec3<u32> { return ${dim === '3d' ? `textureDimensions(${n})` : `vec3<u32>(textureDimensions(${n}), ${dim === '2d' ? '1u' : `textureNumLayers(${n})`})`}; }` }[w]
        ?? (pair ? `fn ${n}_${w}(p: vec3<u32>, v: vec2<u32>) { textureAtomic${OPS[w]}(${n}, ${at}, ${both}); }` : `fn ${n}_${w}(p: vec3<u32>, v: ${T}) -> ${T} { textureAtomic${OPS[w]}(${n}, ${at}, v); return ${zero}; }`)));
    done.add(r.binding);
  }
  if (!done.size) return { code, info };
  return { code, info: { ...info, resources: info.resources.flatMap((r) => (r.kind === 'uavsize' && done.has(r.binding - 64) ? [] : r.texels && done.has(r.binding) ? [{ ...r, texels: undefined, wide: undefined, atomic: true, ...(r.wide ? { words64: true } : {}) }] : [r])) } };
}

// ---- typed buffers ----
// What a typed buffer's view says, in the override tN_view or uN_view of the translation: its format (DXGI_FORMAT) in
// the low 8 bits, then its place: the bytes from the bound range's start to the view's first element (0 to 255: WebGPU
// binds at multiples of 256), then the bytes of the range past the view's end (0 to 3: a range is whole words).
// The place changes from draw to draw, and a value of an override is a pipeline of its own. So a shader with room for one
// more uniform buffer has the places there (PLACES: `_places`, a word a typed buffer, in the order of `place` in
// info.resources), and the override only says the format. Without room, and in one of a geometry shader's, it says both
// DXGI_FORMAT: [class, bits of each component, order of the components in the element (default x y z w)]
const TYPED = {
  2: ['float', [32, 32, 32, 32]], 6: ['float', [32, 32, 32]], 16: ['float', [32, 32]], 41: ['float', [32]], 10: ['half', [16, 16, 16, 16]], 34: ['half', [16, 16]], 54: ['half', [16]], 26: ['small', [11, 11, 10]],
  11: ['unorm', [16, 16, 16, 16]], 35: ['unorm', [16, 16]], 56: ['unorm', [16]], 28: ['unorm', [8, 8, 8, 8]], 87: ['unorm', [8, 8, 8, 8], 'zyxw'], 49: ['unorm', [8, 8]], 61: ['unorm', [8]], 24: ['unorm', [10, 10, 10, 2]],
  13: ['snorm', [16, 16, 16, 16]], 37: ['snorm', [16, 16]], 58: ['snorm', [16]], 31: ['snorm', [8, 8, 8, 8]], 51: ['snorm', [8, 8]], 63: ['snorm', [8]],
  3: ['uint', [32, 32, 32, 32]], 7: ['uint', [32, 32, 32]], 17: ['uint', [32, 32]], 42: ['uint', [32]], 12: ['uint', [16, 16, 16, 16]], 36: ['uint', [16, 16]], 57: ['uint', [16]], 30: ['uint', [8, 8, 8, 8]], 50: ['uint', [8, 8]], 62: ['uint', [8]], 25: ['uint', [10, 10, 10, 2]],
  4: ['sint', [32, 32, 32, 32]], 8: ['sint', [32, 32, 32]], 18: ['sint', [32, 32]], 43: ['sint', [32]], 14: ['sint', [16, 16, 16, 16]], 38: ['sint', [16, 16]], 59: ['sint', [16]], 32: ['sint', [8, 8, 8, 8]], 52: ['sint', [8, 8]], 64: ['sint', [8]],
};
const classOf = (c) => (c === 'uint' ? 'u' : c === 'sint' ? 'i' : 'f'), bitsOf = (f) => TYPED[f][1].reduce((a, b) => a + b, 0);
// (whether a shader's elements, f, u or i, are read and written by a format: both floats, or both integers, of either kind)
const fits = (format, cls) => (classOf(TYPED[format][0]) === 'f') === (cls === 'f');
// an element's bytes (0: a format not read here)
export const typedBytes = (format) => (TYPED[format] ? bitsOf(format) / 8 : 0);
// a buffer's view, from its descriptor's words (rt/d3d12_cmd.h): the bytes of one element
export const elementBytes = (d) => typedBytes(d[2]) || d[6] || 4;
// A structured or raw buffer's view may start at any element in Direct3D 12, and WebGPU binds a buffer from a multiple of
// 256 bytes. This form of a translation takes a range from the multiple below the view (web/gpu/backend.js binds such
// ranges, rangeFrom): {code, places}, null when the shader has no such buffer. places: "<group>/<binding>" -> how the
// shader knows where its view is:
// 'length': the words before the view's first are the range's length in words modulo 64. It costs no binding, and up to
//   63 words after the view are in the range. For what is only read.
// 'exact': a uniform beside the buffer (N_first, at its binding + FIRST_SHIFT) has those words, and the words after the
//   view; the range ends with the view. For what is written, so that no write past the view reaches what is beside it,
//   and for what is asked its size, as far as a stage has uniform buffers left.
// Typed buffers (their place is an override: typedView) and a texture's texels in words are left alone
export const FIRST_SHIFT = 330;
export function viewsAnywhere(code) {
  const found = Array.from(code.matchAll(/^@group\((\d)\) @binding\((\d+)\) var<storage, (\w+)> ((?:g_)?[tu]\d+): array<(?:u32|atomic<u32>|vec([24])<u32>)>;$/gm), ([line, group, binding, access, name, of]) => ({ words: +(of ?? 1), line, group, binding: +binding, name, written: access === 'read_write', sized: code.includes(`arrayLength(&${name})`) }))
    .filter((b) => !new RegExp(`\\b${b.name}_(?:view|size)\\b`).test(code));
  if (!found.length) return null;
  let room = MAX_UNIFORM - (code.match(/^@group\(\d\) @binding\(\d+\) var<uniform>/gm) || []).length;
  // (a compute shader's texture that is written may become words, which have a uniform for their size: texelWords)
  if (code.includes('@compute')) room -= (code.match(/ var u\d+: texture_storage_/g) || []).length;
  for (const b of [...found.filter((x) => x.written), ...found.filter((x) => !x.written && x.sized)]) if (room > 0 && b.binding < GEOMETRY_SHIFT) { b.exact = true; room--; }
  const by = new Map(found.map((b) => [b.name, b])), at = new RegExp(`\\b(${found.map((b) => b.name).join('|')})\\[`, 'g');
  // (a buffer of vectors, a DXIL shader's: its elements are of 2 or 4 words, and so are the words before the view)
  const firstOf = (n, c) => (by.get(n).words > 1 ? `${n}_first.${c} / ${by.get(n).words}u` : `${n}_first.${c}`);
  const placed = (text) => {
    let out = '', from = 0;
    for (let m; at.lastIndex = from, (m = at.exec(text));) {
      const open = at.lastIndex; let i = open, deep = 1; for (; deep; i++) deep += text[i] === '[' ? 1 : text[i] === ']' ? -1 : 0;
      const index = placed(text.slice(open, i - 1)), n = m[1];
      out += text.slice(from, open) + (by.get(n).exact ? `_within(${firstOf(n, 'x')}, ${index})]` : `(arrayLength(&${n}) & ${64 / by.get(n).words - 1}u) + (${index})]`); from = i;
    }
    return out + text.slice(from);
  };
  let out = code.replace(new RegExp(`arrayLength\\(&(${found.map((b) => b.name).join('|')})\\)`, 'g'), (x, n) => (by.get(n).exact ? `(arrayLength(&${n}) - ${firstOf(n, 'x')} - ${firstOf(n, 'y')})` : `(arrayLength(&${n}) & 0x${(0x100000000 - 64 / by.get(n).words).toString(16)}u)`));
  out = placed(out);
  const exact = found.filter((b) => b.exact);
  for (const b of exact) out = out.replace(b.line, () => `${b.line}\n@group(${b.group}) @binding(${b.binding + FIRST_SHIFT}) var<uniform> ${b.name}_first: vec4<u32>;`);
  // (an index so large that it wraps, -1, is not one of the words before the view: it stays past the range's end)
  if (exact.length) out += '\nfn _within(first: u32, i: u32) -> u32 { return select(first + i, 0xffffffffu, i > 0xffffffffu - first); }\n';
  return { code: out, places: new Map(found.map((b) => [`${b.group}/${b.binding}`, b.exact ? 'exact' : 'length'])) };
}
// The range such a shader is bound to for a view of `bytes` bytes from byte `from` of a buffer of `size` bytes: {offset,
// size} in bytes, with the words in it before the view (first) and after it (pad); null when the buffer has no room for
// it. A buffer of Direct3D 12's has 64 KiB behind its end, so the up to 63 words after the view are there
export function rangeFrom(size, from, bytes, exact) {
  const offset = from - from % 256, first = Math.floor((from - offset) / 4), room = Math.floor((size - offset) / 4), end = first + Math.max(1, Math.ceil(bytes / 4));
  let words = end;
  if (exact) words = Math.min(words, room);
  else { words += (first - words % 64 + 64) % 64; if (words > room) words -= Math.ceil((words - room) / 64) * 64; }
  return words > first ? { offset, size: words * 4, first, pad: Math.max(0, words - end) } : null;
}
// What GPU_L_CLEAR_UAV writes to a buffer's view, for both back ends and a capture: { off, n, words, edges }, the whole
// words inside the view (n: 0 for a view of no elements), the words they repeat (one element, or as many as make whole
// words), and whether 8- or 16-bit elements at its ends share a word with what is outside: WebGPU copies whole words, so
// those are left as they were. null: a typed view of a format that is not in TYPED. d: the view's descriptor; u: the four
// values, as u32, or a float's bits (isFloat); size: the buffer's. A raw view repeats the first value (a structured one
// too, which Direct3D 12 does not allow). A typed one has a value for each component: a whole number gives its low bits
// as they are, a float is converted by Direct3D's rules
export function bufferClear(d, u, isFloat, size) {
  const e = elementBytes(d), t = TYPED[d[2]], RAW = 39; if (!t && d[2] && d[2] !== RAW && !d[6]) return null;
  const from = d[4] * e, to = Math.min(from + d[5] * e, size), off = Math.ceil(from / 4) * 4, n = Math.max(0, Math.floor(to / 4) * 4 - off);
  const at = { off, n, edges: to > from && (off > from || off + n < to) };
  if (!t) return { ...at, words: [u[0]] };
  const f = new Float32Array(Uint32Array.from(u).buffer), clamp = (x, lo, hi) => (Number.isNaN(x) ? 0 : Math.max(lo, Math.min(x, hi)));
  const [cls, bits, order = 'xyzw'] = t, whole = bits.reduce((a, b) => a + b, 0), times = whole < 32 ? 32 / whole : 1;
  const one = bits.map((b, i) => {
    const k = 'xyzw'.indexOf(order[i]), x = f[k], most = 2 ** b;
    if (!isFloat) return BigInt(u[k]) & (BigInt(most) - 1n);
    if (cls === 'float') return BigInt(u[k]);
    if (cls === 'half') return BigInt(toHalf(x));
    if (cls === 'small') return BigInt((toHalf(Math.max(0, x)) & 0x7FFF) >>> (15 - b));   // (no sign; the exponent has 5 bits, as a half's)
    if (cls === 'unorm') return BigInt(Math.round(clamp(x, 0, 1) * (most - 1)));
    if (cls === 'uint') return BigInt(Math.trunc(clamp(x, 0, most - 1)));
    return BigInt.asUintN(b, BigInt(cls === 'snorm' ? Math.sign(x) * Math.round(Math.abs(clamp(x, -1, 1)) * (most / 2 - 1)) || 0 : Math.trunc(clamp(x, -most / 2, most / 2 - 1))));
  });
  let v = 0n, bit = 0n;
  for (let i = 0; i < times; i++) one.forEach((x, k) => { v |= x << bit; bit += BigInt(bits[k]); });
  return { ...at, words: Array.from({ length: Number(bit) / 32 }, (_, i) => Number(v >> BigInt(32 * i) & 0xFFFFFFFFn)) };
}
// a number as the bits of a 16-bit float, as Direct3D converts one: toward zero, and the largest finite value for a
// finite one past it
export function toHalf(x) {
  const s = x < 0 || Object.is(x, -0) ? 0x8000 : 0, a = Math.abs(x);
  if (Number.isNaN(x)) return 0x7E00;
  if (a >= 65504) return s | (a === Infinity ? 0x7C00 : 0x7BFF);
  if (a < 2 ** -14) return s | Math.floor(a * 2 ** 24);
  const e = Math.min(15, Math.floor(Math.log2(a))), k = a < 2 ** e ? e - 1 : a >= 2 ** (e + 1) ? e + 1 : e;
  return s | ((k + 15) << 10) + Math.floor((a / 2 ** k - 1) * 1024);
}
export const typedView = (format, first = 0, tail = 0) => (format & 0xff) | (first << 8) | (tail << 16);
// why a buffer of a translation (its entry in info.resources) cannot be read or written by a view's format ('': it can;
// made: by a compute or a pixel shader, which is made again to write small elements: smallStores)
export const typedFault = (b, format, made = false) => (!TYPED[format] ? 'a format that is not read here: its elements are zeros, and nothing is written'
  : !fits(format, b.texelClass) ? `a format of another type than the shader's (${{ f: 'float', u: 'uint', i: 'int' }[b.texelClass]}): its elements are zeros, and nothing is written`
  : b.written && bitsOf(format) < 32 && !made ? 'elements smaller than 4 bytes: they are read, and nothing is written' : '');
// Where the places are: at a binding of each stage's own, as the stages of a pipeline may share their groups
export const PLACES = { group: 1, vertex: 480, compute: 480, pixel: 481 }, MAX_PLACES = 12;
// a typed buffer's place in the shader: `& 0xffu` the first element's byte, `>> 8u` the bytes past the last
const placeIn = (name, place) => (place === undefined ? `(${name}_view >> 8u)` : `_places[${place >> 2}].${'xyzw'[place & 3]}`);
// The typed buffers of a compute or pixel shader that it writes and whose views have elements of less than 4 bytes, by the
// overrides of its pipeline (constants: name to value): their names, which smallStores takes
export const smallWritten = (info, constants) => info.resources.filter((b) => b.texel && b.written && TYPED[constants[b.texel] & 0xff] && bitsOf(constants[b.texel] & 0xff) < 32).map((b) => b.texel.replace('_view', ''));
// A translation that writes them too. Two threads may write halves of one word, so the buffer is one of atomics here,
// and a store puts its bits into the word as it is then (a loop, until no other thread wrote in between)
export function smallStores(code, info, names) {
  for (const name of names) {
    const { texelClass: cls, place } = info.resources.find((b) => b.texel === `${name}_view`), old = (f) => new RegExp(`^fn ${name}_${f}\\([^]*?^}\\n`, 'm');
    const made = typedFunctions({ name, cls, atomic: true, small: true, res: { place } }, [`${name}_store(`, ...(old('load').test(code) ? [`${name}_load(`] : [])], {}).join('\n') + '\n';
    code = code.replace(old('len'), '').replace(old('load'), '').replace(old('store'), () => made).replace(new RegExp(`(var<storage, read_write> ${name}: )array<u32>;`), '$1array<atomic<u32>>;');
  }
  return code;
}
// the components of a format's element: how many bits, from which, and its place in the vector
const fields = (f) => { let at = 0; return TYPED[f][1].map((b, k) => { const o = { b, at, c: (TYPED[f][2] ?? 'xyzw')[k] }; at += b; return o; }); };
// an element of buffer `name` as a vec4<u32>, for a shader's f, u or i (cls: what a missing fourth component is): from
// word w on, or for one of less than 4 bytes from bit b on; zeros in the components it has where `ok` is false
function elementAt(name, f, cls, atomic = false) {
  const word = (k) => (atomic ? `atomicLoad(&${name}[${k}])` : `${name}[${k}]`);
  return bitsOf(f) < 32 ? elementOf(f, cls, () => word('b >> 5u'), '(b & 31u) + ') : elementOf(f, cls, (k) => word(`w + ${k}u`));
}
// (word: the k-th word it is in; from: what is added to a bit's place in it)
function elementOf(f, cls, word, from = '') {
  const c = TYPED[f][0], v = { x: '0u', y: '0u', z: '0u', w: cls === 'f' ? '0x3f800000u' : '1u' };
  for (const { b, at, c: k } of fields(f)) {
    const x = word(at >> 5), sh = `${from}${at & 31}u`;
    const u = b === 32 ? x : c === 'snorm' || c === 'sint' ? `extractBits(bitcast<i32>(${x}), ${sh}, ${b}u)` : `extractBits(${x}, ${sh}, ${b}u)`;
    v[k] = `select(0u, ${b === 32 || c === 'uint' ? u : c === 'sint' ? `bitcast<u32>(${u})` : `bitcast<u32>(${c === 'half' ? `unpack2x16float(${u}).x` : c === 'small' ? `unpack2x16float(${u} << ${15 - b}u).x`
      : c === 'unorm' ? `f32(${u}) / ${2 ** b - 1}.0f` : `max(f32(${u}) / ${2 ** (b - 1) - 1}.0f, -1.0f)`})`}, ok)`;
  }
  return `vec4<u32>(${v.x}, ${v.y}, ${v.z}, ${v.w})`;
}
// WGSL for one: its length, and its load and store where the program has them. An element past the view's end reads as
// zeros in the components its format has, and is not written; a component the format lacks reads as 0, the fourth as 1
function typedFunctions({ name, cls, atomic, small = false, res }, body, used) {
  const place = placeIn(name, res.place);
  const has = (f) => body.some((l) => l.includes(`${name}_${f}(`)), out = [], mine = Object.keys(TYPED).filter((f) => fits(f, cls));
  if (!has('load') && !has('store') && !has('len')) return out;
  const sizes = new Map(); for (const f of mine) sizes.set(bitsOf(f), [...(sizes.get(bitsOf(f)) ?? []), `${f}u`]);
  out.push(`fn ${name}_len() -> u32 {`, '  var size = 4u;', `  switch ${name}_view & 0xffu {`, ...[...sizes].filter(([b]) => b !== 32).map(([b, fs]) => `    case ${fs.join(', ')}: { size = ${b / 8}u; }`), '    default: {}', '  }',
    `  return (arrayLength(&${name}) * 4u - (${place} & 0xffu) - (${place} >> 8u)) / size;`, '}');
  if (has('load')) {
    const lines = mine.map((f) => {
      const eb = bitsOf(f);
      return `    case ${f}u: { ${eb < 32 ? `let b = (i * ${eb / 8}u + o) * 8u;` : `let w = i * ${eb / 32}u + (o >> 2u);`} return ${elementAt(name, f, cls, atomic)}; }`;
    });
    out.push(`fn ${name}_load(i: u32) -> vec4<u32> {`, `  let ok = i < ${name}_len();`, `  let o = ${place} & 0xffu;`, `  switch ${name}_view & 0xffu {`, ...lines, '    default: { return vec4<u32>(0u); }', '  }', '}');
  }
  if (has('store')) {
    const lines = mine.filter((f) => small || bitsOf(f) >= 32).map((f) => {
      const c = TYPED[f][0], eb = bitsOf(f), words = [];
      for (const { b, at, c: k } of fields(f)) {
        const x = `v.${k}`, fl = `bitcast<f32>(${x})`, mask = `0x${(2 ** b - 1).toString(16)}u`;
        if (c === 'unorm') used.sat = used.nan = true;
        // (an integer too big for its bits is the largest they hold, as Direct3D converts it)
        const u = b === 32 ? x : c === 'uint' ? `min(${x}, ${mask})` : c === 'sint' ? `(bitcast<u32>(clamp(bitcast<i32>(${x}), ${-(2 ** (b - 1))}, ${2 ** (b - 1) - 1})) & ${mask})`
          : c === 'half' ? `(pack2x16float(vec2<f32>(${fl}, 0.0f)) & 0xffffu)` : c === 'small' ? `((pack2x16float(vec2<f32>(max(${fl}, 0.0f), 0.0f)) & 0x7fffu) >> ${15 - b}u)`
          : c === 'unorm' ? `u32(_sat1(${fl}) * ${2 ** b - 1}.0f + 0.5f)` : `(bitcast<u32>(i32(round(clamp(${fl}, -1.0f, 1.0f) * ${2 ** (b - 1) - 1}.0f))) & ${mask})`;
        (words[at >> 5] ??= []).push(at & 31 ? `(${u} << ${at & 31}u)` : u);
      }
      if (eb < 32) return `    case ${f}u: { let b = (i * ${eb / 8}u + (${place} & 0xffu)) * 8u; let e = ${words[0].join(' | ')}; var was = atomicLoad(&${name}[b >> 5u]); loop { let r = atomicCompareExchangeWeak(&${name}[b >> 5u], was, insertBits(was, e, b & 31u, ${eb}u)); if (r.exchanged) { break; } was = r.old_value; } }`;
      const put = (k, e) => (atomic ? `atomicStore(&${name}[w + ${k}u], ${e});` : `${name}[w + ${k}u] = ${e};`);
      return `    case ${f}u: { let w = i * ${words.length}u + o; ${words.map((e, k) => put(k, e.join(' | '))).join(' ')} }`;
    });
    out.push(`fn ${name}_store(i: u32, v: vec4<u32>) {`, `  if (i >= ${name}_len()) { return; }`, `  let o = (${place} >> 2u) & 0x3fu;`, `  switch ${name}_view & 0xffu {`, ...lines, '    default: {}', '  }', '}');
  }
  return out;
}

// The atomics on a buffer's words as functions, for dxil-prep.js, whose calls they are: <name>_<what>(place, value) -> what was
// there. used: which; args: the place's parameter; at: the word it is; past: the condition that it is none (nothing happens)
export function atomicFunctions(name, used, args, at, past = '') {
  const plain = { add: 'atomicAdd', sub: 'atomicSub', min: 'atomicMin', max: 'atomicMax', and: 'atomicAnd', or: 'atomicOr', xor: 'atomicXor', exchange: 'atomicExchange' }, p = `&${name}[${at}]`, none = past ? `if (${past}) { return 0u; } ` : '', out = [];
  for (const w of used) {
    const f = `fn ${name}_${w}(${args}`;
    if (plain[w]) out.push(`${f}, v: u32) -> u32 { ${none}return ${plain[w]}(${p}, v); }`);
    else if (w === 'inc' || w === 'dec') out.push(`${f}) -> u32 { ${none}return ${w === 'inc' ? 'atomicAdd' : 'atomicSub'}(${p}, 1u); }`);
    else if (w === 'get') out.push(`${f}) -> u32 { ${none}return atomicLoad(${p}); }`);
    else if (w === 'set') out.push(`${f}, v: u32) { ${none.replace('return 0u', 'return')}atomicStore(${p}, v); }`);
    // (a compare and exchange that only fails where the value is another; signed ones as a loop of it: the words are unsigned)
    else if (w === 'swap') out.push(`${f}, v: u32, c: u32) -> u32 { ${none}let at = ${at}; loop { let r = atomicCompareExchangeWeak(&${name}[at], c, v); if (r.exchanged || r.old_value != c) { return r.old_value; } } return 0u; }`);
    else if (w === 'imin' || w === 'imax') out.push(`${f}, v: u32) -> u32 { ${none}let at = ${at}; var o = atomicLoad(&${name}[at]); loop { let r = atomicCompareExchangeWeak(&${name}[at], o, bitcast<u32>(${w.slice(1)}(bitcast<i32>(o), bitcast<i32>(v)))); if (r.exchanged) { break; } o = r.old_value; } return o; }`);
  }
  return out;
}
// The declarations and functions of a DXIL shader's typed buffers (dxil-prep.js), as a DXBC one's: list [{ name, group, binding, cls, atomic,
// res: its entry in the JSON, used: which of its functions the code calls }]. others: the uniform buffers the shader has or may get
export function typedParts(stage, list, others) {
  const head = [], functions = [], notes = [], used = {}, inPlaces = PLACES[stage] !== undefined && others < MAX_UNIFORM && list.length <= MAX_PLACES;
  list.forEach((x, k) => {
    const { name, cls, res } = x, u = name[0] === 'u', view = { f: 2, u: 3, i: 4 }[cls] + (u ? 39 : 0);
    Object.assign(res, { texel: `${name}_view`, texelClass: cls, texelDefault: view, ...(u ? { written: x.used.has('store'), ...(x.used.has('load') ? { loads: true } : {}) } : {}), ...(inPlaces ? { place: k } : {}) });
    head.push(`@group(${x.group}) @binding(${x.binding}) var<storage, ${u ? 'read_write' : 'read'}> ${name}: array<${x.atomic ? 'atomic<u32>' : 'u32'}>;`, `override ${name}_view: u32 = ${view}u;`);
    const atomics = x.atomic ? atomicFunctions(name, x.used, 'i: u32', `i + ((${placeIn(name, res.place)} >> 2u) & 0x3fu)`, `i >= ${name}_len()`) : [];
    functions.push(...typedFunctions(x, [...x.used].map((w) => `${name}_${w}(`).concat(atomics), used), ...atomics);
    notes.push(`${name}: a typed buffer, its elements by the view's format (the override ${name}_view)`);
  });
  const binding = PLACES[stage], places = inPlaces ? { kind: 'places', space: 0, register: 0, count: 1, resourceKind: 0, group: PLACES.group, binding } : null;
  if (places) head.push(`@group(${PLACES.group}) @binding(${binding}) var<uniform> _places: array<vec4<u32>, ${Math.ceil(list.length / 4)}>;`);
  if (used.sat) functions.push(SAT1);
  return { head, functions, places, notes };
}

// ---- arrays that hold constants ----
// (docs/spec/shaders.md#a-table-of-constants) The arrays of a shader (x0[96]) that it only fills with constants, outside
// control flow and before it reads them: a table, as an immediate constant buffer is. `rows`: by array, the four words of
// each element (0 where nothing is written); `fills`: the instructions that fill them, which are then left out
function constantArrays(insts, sizes) {
  const rows = new Map(Object.entries(sizes).map(([x, n]) => [+x, new Array(4 * n).fill(0)])), fills = new Map([...rows.keys()].map((x) => [x, []])), read = new Set();
  const no = (x) => { rows.delete(x); fills.delete(x); };
  // (an operand, and the registers its places are worked out from)
  const each = (op, f) => { f(op); for (const ix of op.idx || []) if (ix.rel) each(ix.rel, f); };
  let depth = 0;
  for (const ins of rows.size ? insts : []) {
    const { opc, ops } = ins, [to, from] = ops, x = to?.type === 3 ? to.idx[0].imm : -1, at = x < 0 || to.idx[1].rel ? -1 : to.idx[1].imm;
    if (opc === 0x15 || opc === 0x16 || opc === 0x17) depth--;
    if (opc === 0x1f || opc === 0x30 || opc === 0x4c) depth++;
    if (opc === 0x36 && !depth && at >= 0 && at < sizes[x] && !read.has(x) && from.type === 4 && !from.mod && !(ins.t & (1 << 13))) {
      if (!rows.has(x)) continue;
      const m = to.comps === 4 ? to.mask : 1;
      for (let c = 0; c < 4; c++) if (m & (1 << c)) rows.get(x)[4 * at + c] = from.imm[from.imm.length === 1 ? 0 : from.swz[c]];
      fills.get(x).push(ins);
    } else {
      for (const op of ops) each(op, (o) => { if (o.type === 3) read.add(o.idx[0].imm); });
      for (const op of ops.slice(0, TWO_DST.has(opc) ? 2 : 1)) if (op.type === 3) no(op.idx[0].imm);
    }
  }
  return { rows, fills: new Set([...fills.values()].flat()) };
}

// Barriers inside control flow. WGSL lets a barrier be only where it can see that every invocation of the workgroup
// comes, and it sees nothing in a register (a private variable) or in shared memory; Direct3D's compiler has checked
// it (a group sync in varying flow is its error X3663). So each condition that decides whether, or how often, a group
// sync is reached is taken from the group's first invocation and read back with workgroupUniformLoad (_same), which
// WGSL knows to be the same for all. `same` has those instructions: the conditions of the constructs around a sync, of
// what leaves them or the program before it (break, continue, ret), and of what is around those.
// A barrier for memory alone (sync without its threads) may be in varying flow in Direct3D, and WGSL has none that does
// not wait for the group: `dropped` has those inside control flow.
function groupConditions(insts) {
  const at = [], open = [], syncs = [], dropped = new Set(); let left = false;   // (left: a thread may have returned)
  insts.forEach((ins, i) => {
    const { opc } = ins;
    if (opc === 0x15 || opc === 0x16 || opc === 0x17) open.pop().end = i;
    at[i] = { around: [...open] };
    const loop = opc === 0x07 || opc === 0x08;
    if (loop || opc === 0x02 || opc === 0x03) (open.findLast((c) => c.opc === 0x30 || (!loop && c.opc === 0x4c)).exits ??= []).push(i);
    if (opc === 0x3f || (opc === 0x3e && open.length)) left = true;
    if (opc === 0xbe) { if ((ins.t >> 11) & 1) syncs.push(i); else if (open.length || left) dropped.add(ins); }
    if (opc === 0x1f || opc === 0x30 || opc === 0x4c) { const c = { opc, i }; at[i].self = c; open.push(c); }
  });
  const same = new Set(), todo = [...syncs], seen = new Set(todo);
  const reach = (i) => { if (!seen.has(i)) { seen.add(i); todo.push(i); } };   // (every invocation must come to instruction i together)
  while (todo.length) {
    const i = todo.pop(), { around, self } = at[i], { opc } = insts[i];
    if (opc === 0x1f || opc === 0x4c || opc === 0x03 || opc === 0x08 || opc === 0x3f) same.add(insts[i]);
    for (const c of around) reach(c.i);
    // a loop's turns: all that leaves it or goes to its next turn; a switch: what leaves it
    if (self?.exits) for (const e of self.exits) reach(e);
    const loop = around.find((c) => c.opc === 0x30);
    insts.forEach((x, k) => { if ((x.opc === 0x3e || x.opc === 0x3f) && (x.opc === 0x3f || at[k].around.length) && (k < i || (loop && at[k].around.includes(loop)))) reach(k); });
  }
  return { same, dropped };
}

// ---- positions, the same bits in every shader ----
// (docs/spec/shaders.md#the-same-position-in-two-shaders) The instructions a vertex shader's position comes from, by
// registers and their components, whatever the order they run in: `reg` is the output register it is written to. The
// conditions they stand under count too
function positionFrom(insts, reg) {
  const need = new Map([[`2/${reg}`, 0xf]]), from = new Set(), COMPARES = new Set([0x03, 0x08, 0x0d, 0x1f, 0x3f, 0x4c]);
  const wants = (op, comps) => {
    if (op.type <= 3) { const k = `${op.type}/${op.idx[0].rel ? '*' : op.idx[0].imm}`, had = need.get(k) ?? 0; if ((had | comps) !== had) { need.set(k, had | comps); grew = true; } }
    for (const x of op.idx) if (x.rel) wants(x.rel, 1 << x.rel.swz[0]);
  };
  const wanted = (op) => (op.type > 3 ? 0 : op.idx[0].rel ? 0xf : ((need.get(`${op.type}/${op.idx[0].imm}`) ?? 0) | (need.get(`${op.type}/*`) ?? 0)) & (op.comps === 4 ? op.mask : 1));
  let grew = true;
  while (grew) {
    grew = false;
    for (let i = insts.length - 1; i >= 0; i--) {
      const { opc, ops } = insts[i], dsts = TWO_DST.has(opc) ? 2 : 1;
      if (!ops.length || (opc >= 0x58 && opc <= 0x6a) || (opc >= 0x9b && opc <= 0xa2)) continue;
      if (COMPARES.has(opc)) { wants(ops[0], 1 << ops[0].swz[0]); continue; }
      let out = 0; for (let k = 0; k < dsts; k++) out |= wanted(ops[k]);
      if (!out) continue;
      from.add(insts[i]);
      for (const op of ops.slice(dsts)) wants(op, PER_COMPONENT.has(opc) ? [0, 1, 2, 3].reduce((m, c) => (out & (1 << c) ? m | (1 << op.swz[c]) : m), 0) : op.swz.reduce((m, c) => m | (1 << c), 0));
    }
  }
  return from;
}

// ---- a geometry shader of points, in the vertex stage ----
// (docs/spec/shaders.md#a-geometry-shader-of-points) An instance is a point, so its vertex buffers step by instance, and
// vertex_index is k * M + j: the j-th vertex of the strip of the app's instance k, of at most M vertices. Each call runs
// the vertex shader and then the geometry shader up to its j-th emit. Its bindings are moved up by GEOMETRY_SHIFT, and
// say whose they are (`vis`: D3D12_SHADER_VISIBILITY_GEOMETRY), as both stages have a b0, a t0 and an s0 of their own.
export const GEOMETRY_SHIFT = 200;
const VIS_GEOMETRY = 4, MAX_UNIFORM = 12, MAX_SAMPLED = 16;   // (WebGPU's least a stage may have)
// what a geometry shader must be for it, from its code; it throws with what it is instead. M is returned
function stripOfPoints(prog) {
  const PRIM = { 1: 'points', 2: 'lines', 3: 'triangles', 6: 'lines with their neighbours', 7: 'triangles with their neighbours' }, TOPO = { 1: 'points', 3: 'line strips' };
  const loops = [], emits = [], cuts = []; let prim = 0, topo = 0, max = 0;
  prog.insts.forEach((x, i) => {
    const { opc, t, w } = x, field = (t >> 11) & 0x3f;
    if (opc === 0x5d) prim = field;
    else if (opc === 0x5c) topo = field;
    else if (opc === 0x5e) max = w[1];
    else if (opc === 0xce) throw new Error(`a geometry shader of ${w[1]} instances`);
    else if (opc === 0x30) loops.push({ from: i, to: Infinity, open: true });
    else if (opc === 0x16) { const l = loops.findLast((y) => y.open); l.open = false; l.to = i; }
    else if ([0x09, 0x13, 0x14, 0x75, 0x76, 0x77].includes(opc)) {
      if (x.ops.some((o) => o.idx[0]?.imm)) throw new Error('a geometry shader of more than one stream');
      if (opc !== 0x09 && opc !== 0x76) emits.push(i);
      if (opc !== 0x13 && opc !== 0x75) cuts.push(i);
    }
  });
  if (prim !== 1) throw new Error(`a geometry shader of ${PRIM[prim] ?? `primitive ${prim}`}: only one of points or triangles is drawn (WebGPU has no geometry stage)`);
  if (topo !== 5) throw new Error(`a geometry shader that makes ${TOPO[topo] ?? `topology ${topo}`}: only triangle strips are drawn`);
  if (!max) throw new Error('a geometry shader without its greatest number of vertices');
  for (const c of cuts) if (emits.some((e) => e > c || loops.some((l) => l.from < c && c < l.to && l.from < e && e < l.to))) throw new Error('a geometry shader that makes more than one strip of a point');
  return max;
}
// ---- a geometry shader that passes a triangle on ----
// (docs/spec/shaders.md#a-geometry-shader-that-passes-a-triangle-on) What the geometry shaders are that only choose a
// layer of the target: three vertices in, the same three out. Its code is read as copies (a mov from an input, a literal
// or a temporary that holds one), component by component: where each output component of the three vertices comes from.
// It is of this kind if they come from the same component of their own vertex, or are the same literal. The layer may come
// from any of the three: Direct3D takes the first vertex's, and all three have the same (docs/spec/shaders.md#a-layer-of-the-target).
// Returned: output register -> four of { reg, c } (the vertex shader's output), { imm } or null (never written).
// Anything else throws, and says what it is
const PASSES = 'a geometry shader of triangles that does more than pass them on: ';
export const primitiveOf = (bytes) => { const c = chunks(bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes)), code = c.SHEX || c.SHDR; return code ? primitiveIn(decode(code)) : 0; };   // (3: triangles)
const primitiveIn = (prog) => { const x = prog.insts.find((y) => y.opc === 0x5d); return x ? (x.t >> 11) & 0x3f : 0; };
function passedOn(prog, osg) {
  const no = (what) => { throw new Error(PASSES + what); };
  const at = new Map(), emits = []; let topo = 0, ended = false;   // (at: `<operand type>/<register>` -> its four components, as they are now)
  const source = (op, k) => {
    if (op.mod) no('it negates a value or takes its size');
    if (op.type === 4) return { imm: op.imm[op.imm.length === 1 ? 0 : op.swz[k]] };
    if (op.idx.some((x) => x.rel)) no('it reads a register by a number it works out');
    const c = op.comps === 4 ? op.swz[k] : 0;
    if (op.type === 1 && op.idx.length === 2) return { vertex: op.idx[0].imm, reg: op.idx[1].imm, c };
    if (op.type === 0) return at.get(`0/${op.idx[0].imm}`)?.[c] ?? null;
    return no(`it reads ${{ 7: 'a texture', 8: 'a constant buffer', 11: 'SV_PrimitiveID', 37: 'the number of its instance' }[op.type] ?? `an operand of type ${op.type}`}`);
  };
  for (const x of prog.insts) {
    const { opc, t, w, ops } = x;
    if (opc === 0x5c) topo = (t >> 11) & 0x3f;
    if (opc === 0xce && w[1] > 1) no(`it has ${w[1]} instances`);
    if (opc === 0x3a || (opc >= 0x58 && opc <= 0x6a) || opc === 0x8f || opc === 0xce || opc === 0x35) continue;   // (declarations, nop, a table or a comment)
    if (ended) no('it goes on after its end');
    if (opc === 0x3e) { ended = true; continue; }
    if ([0x09, 0x13, 0x14, 0x75, 0x76, 0x77].includes(opc)) {
      if (ops.some((o) => o.idx[0]?.imm)) no('it has more than one stream');
      if (opc !== 0x09 && opc !== 0x76) emits.push(new Map(Array.from(at, ([k, v]) => [k, v.slice()])));
      if (opc !== 0x13 && opc !== 0x75 && emits.length !== 3) no('it cuts its strip');
      continue;
    }
    if (opc !== 0x36) no(`it has an instruction that is no copy (opcode ${opc})`);
    const [d, src] = ops;
    if (t & (1 << 13)) no('it saturates a value');
    if ((d.type !== 0 && d.type !== 2) || d.idx.length !== 1 || d.idx[0].rel) no(`it writes an operand of type ${d.type}`);
    const k = `${d.type}/${d.idx[0].imm}`, was = at.get(k) ?? [null, null, null, null], now = was.slice();
    for (let c = 0; c < 4; c++) if ((d.comps === 4 ? d.mask : 1) & (1 << c)) now[c] = source(src, c);
    at.set(k, now);
  }
  if (topo !== 5) no('it does not make a triangle strip');
  if (emits.length !== 3) no(`it makes ${emits.length} vertices`);
  const from = new Map();
  for (const e of osg) {
    if (![0, 1, 2, 3, 4, 7].includes(e.sysval)) no(`it writes ${e.name}`);
    const to = from.get(e.register) ?? [null, null, null, null]; from.set(e.register, to);
    for (let c = 0; c < 4; c++) if (e.mask & (1 << c)) {
      const [a, b, d] = emits.map((m) => m.get(`2/${e.register}`)?.[c] ?? null);
      if (!a && !b && !d) { if (e.sysval === 1) no('it leaves the position open'); continue; }
      if (!a || !b || !d) no(`it leaves ${e.name} open for some of its vertices`);
      const own = [a, b, d].every((x, j) => x.reg === a.reg && x.c === a.c && x.imm === a.imm && (x.vertex === undefined || (e.sysval === 4 ? x.vertex < 3 : x.vertex === j)));
      if (!own) no(`${e.name} of a vertex is not that vertex's own`);
      to[c] = a.imm === undefined ? { reg: a.reg, c: a.c } : { imm: a.imm };
    }
  }
  return from;
}
// ---- a geometry shader of any other kind ----
// (docs/spec/shaders.md#a-geometry-shader-that-makes-triangles) One vertex shader, called for each corner of each triangle
// that the geometry shader may make of a primitive. A call reads the primitive's vertices itself, runs the vertex shader
// for each, then the geometry shader until the triangle's last vertex, and keeps its own corner. What it must be, or a
// throw that says what it is instead. Returned:
//   vertices   of its primitive
//   length     how many vertices each of its strips has, when the code says so (each cut stands after as many emits,
//              with no branch or loop between them; no cut at all: one strip): the k-th triangle is then known to be
//              of a strip's, and none is tried that lies over a cut. 0: any three emits that follow each other are tried
//   triangles  it may make in one of its instances, at most
//   calls      the vertices a primitive is drawn with
const VERTICES = { 1: 1, 2: 2, 3: 3 };
export function trianglesFrom({ vertices, most, instances, emits, cuts, loops, length }) {
  if (!loops) most = Math.min(most, emits);
  if (!cuts) length = most;
  if (length < 3 || length > most || most % length > 2) length = 0;
  const triangles = length ? Math.floor(most / length) * (length - 2) : Math.max(1, most - 2);
  return { vertices, length, triangles, instances, calls: 3 * triangles * instances };
}
function trianglesOf(prog) {
  const PRIM = { 6: 'lines with their neighbours', 7: 'triangles with their neighbours' }, TOPO = { 1: 'points', 3: 'line strips' };
  const FLOW = new Set([0x02, 0x03, 0x06, 0x07, 0x08, 0x0a, 0x12, 0x15, 0x16, 0x17, 0x1f, 0x30, 0x4c]);   // (what a block of code ends at)
  let prim = 0, topo = 0, most = 0, instances = 1, emits = 0, cuts = 0, loops = false, run = 0, length = 0;   // (run: the emits since the last cut, in this block; length: -1 for strips that differ)
  const strip = () => { if (run) length = length && length !== run ? -1 : run; run = 0; };
  for (const { opc, t, w, ops } of prog.insts) {
    if (opc === 0x5d) prim = (t >> 11) & 0x3f;
    else if (opc === 0x5c) topo = (t >> 11) & 0x3f;
    else if (opc === 0x5e) most = w[1];
    else if (opc === 0xce) instances = Math.max(1, w[1]);
    else if ([0x09, 0x13, 0x14, 0x75, 0x76, 0x77].includes(opc)) {
      if (ops.some((o) => o.idx[0]?.imm)) throw new Error('a geometry shader of more than one stream');
      if (opc !== 0x09 && opc !== 0x76) { emits++; run++; }
      if (opc !== 0x13 && opc !== 0x75) { cuts++; strip(); }
    } else if (opc === 0x3e) strip();   // (nothing comes after a return: a strip ends there, whole or not)
    else if (FLOW.has(opc)) { if (opc === 0x30) loops = true; if (run) length = -1; run = 0; }
  }
  strip();
  if (!VERTICES[prim]) throw new Error(`a geometry shader of ${PRIM[prim] ?? `primitive ${prim}`}: only one of points, lines or triangles is drawn (WebGPU has no geometry stage)`);
  if (topo !== 5) throw new Error(`a geometry shader that makes ${TOPO[topo] ?? `topology ${topo}`}: only triangle strips are drawn`);
  if (!most) throw new Error('a geometry shader without its greatest number of vertices');
  return trianglesFrom({ vertices: VERTICES[prim], most, instances, emits, cuts, loops, length });
}
// The function a geometry shader calls to emit a vertex: true when the call has what it is for. save: what keeps the outputs
// as they are now, layer: where the triangle's is written, if it is. The triangle this call has a corner of: from the _first-th emit on. _lead: the layer its first vertex names, which is
// the triangle's in Direct3D. The strip's second triangle, and every other after it, has its last two corners the other
// way round, so that its first vertex stays the first and its face the same
export function emitter(makes, save, layer) {
  const lead = layer ? `_lead = ${layer}; ` : '', head = ['var<private> _first: u32;', 'var<private> _emitted: u32;', 'var<private> _whole: bool;', ...(layer ? ['var<private> _lead: u32;'] : [])];
  if (makes.length) return [...head, 'var<private> _want: u32;', `fn _emit() -> bool { ${lead ? `if (_emitted == _first) { ${lead}} ` : ''}if (_emitted == _want) { ${save}} _emitted++; _whole = _emitted > _first + 2u; return _whole; }`];
  return [...head, 'var<private> _corner: u32;', 'var<private> _since: u32;', 'var<private> _odd: u32;',
    `fn _emit() -> bool { if (_emitted == _first) { _odd = _since & 1u; ${lead}} if (_emitted - _first == select(select(2u - _odd, 1u + _odd, _corner == 1u), 0u, _corner == 0u)) { ${save}} _emitted++; _since++; if (_emitted == _first + 3u) { _whole = _since >= 3u; return true; } return false; }`];
}
// What the entry point of the joined shader says before the geometry shader's: which corner of which triangle a call is
export function cornerOf({ length, triangles, instances }) {
  const n = length - 2, t = instances > 1 ? `(call / 3u) % ${triangles}u` : 'call / 3u';
  if (length === 3) return [`  g__first = (${t}) * 3u;`, '  g__want = g__first + call % 3u;'];
  if (length) return [`  let t = ${t};`, `  let odd = (t % ${n}u) & 1u;`, `  g__first = (t / ${n}u) * ${length}u + t % ${n}u;`, '  let corner = call % 3u;', '  g__want = g__first + select(select(2u - odd, 1u + odd, corner == 1u), 0u, corner == 0u);'];
  return [`  g__first = ${t};`, '  g__corner = call % 3u;'];
}
// (the functions that read a primitive's vertices, empty: readingVertices)
export const noVertices = (vertices) => ['var<private> _id: array<u32, 3>;   // (the numbers of the primitive\'s vertices)', 'var<private> _prim: u32;',
  `fn _primitive(p: u32) -> bool {\n  _prim = p;\n  _id = array<u32, 3>(p * ${vertices}u, p * ${vertices}u + 1u, p * ${vertices}u + 2u);\n  return true;\n}`, 'fn _inputs(id: u32, instance: u32) {\n}'];
// (both stages' bindings in one: more than WebGPU gives a stage is refused. The vertex shader's are within it)
export function joinedFits(text, resources, joined) {
  const count = (re) => (text.match(re) || []).length, too = (n, most, what) => { if (n > most) throw new Error(`a geometry shader that reads ${n} ${what} with its vertex shader: WebGPU has ${most} a stage`); };
  if (joined.some((b) => b.kind === 'uav')) throw new Error('a geometry shader that writes buffers or textures');
  too(count(/^@group\(\d\) @binding\(\d+\) var<uniform>/gm), MAX_UNIFORM, 'constant buffers'); too(count(/^@group\(\d\) @binding\(\d+\) var<storage/gm), MAX_STORAGE, 'buffers');
  too(resources.filter((b) => b.kind === 'sampler').length, MAX_SAMPLED, 'samplers'); too(count(/^@group\(1\) @binding\(\d+\) var \w+: texture/gm), MAX_SAMPLED, 'textures');
}
// its declarations and its code beside the vertex shader's: every name of the module `g_`, every binding moved up
export function besideVertex(text, info) {
  const names = new Set(Array.from(text.matchAll(/^(?:@\w+\([^)]*\) )*(?:var(?:<[^>]*>)?|const|override|fn|struct|alias) (\w+)/gm), (m) => m[1]));
  const named = (s) => s.replace(/(?<![.\w])[A-Za-z_]\w*/g, (n) => (names.has(n) ? `g_${n}` : n));
  const resources = info.resources.map((b) => ({ ...b, binding: b.binding + GEOMETRY_SHIFT, vis: VIS_GEOMETRY, ...(b.texel ? { texel: `g_${b.texel}` } : {}) }));
  return { named, resources, text: named(text).replace(/@binding\((\d+)\)/g, (m, n) => `@binding(${+n + GEOMETRY_SHIFT})`) };
}

export function translate(bytes, { clipDistances = true, geometry = null, inner = false } = {}) {
  const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const c = chunks(b), code = c.SHEX || c.SHDR;
  if (!code) throw new Error(c.DXIL ? 'a DXIL container (tools/dxil-wgsl)' : 'no SHDR or SHEX chunk');
  const prog = decode(code), stage = STAGES[prog.type];
  // (a geometry shader joined to its vertex shader: M of a strip for each point, or what trianglesOf says)
  const strip = stage === 'geometry' && inner === 'strip' ? stripOfPoints(prog) : 0, makes = stage === 'geometry' && inner === 'triangles' ? trianglesOf(prog) : null;
  if (!['pixel', 'vertex', 'compute'].includes(stage) && !strip && !makes) throw new Error(`${stage || 'unknown'} shaders: WebGPU has only vertex, fragment and compute stages`);
  if (prog.major === 5 && prog.minor >= 1) throw new Error('shader model 5.1 (register spaces) is not read yet');
  const isg = signature(c.ISGN || c.ISG1, c.ISGN ? 'ISGN' : 'ISG1');
  const osg = signature(c.OSGN || c.OSG1 || c.OSG5, c.OSGN ? 'OSGN' : c.OSG1 ? 'OSG1' : 'OSG5');
  const used = {}, notes = new Set(), info = { stage, inputs: [], resources: [], workgroup: [0, 0, 0] };
  // (a geometry shader that passes a triangle on: what it gives, and where from in the vertex shader's outputs; joined:
  // another, translated: a strip for each point where that will do, as its vertices are then WebGPU's to read)
  let passed = null, joined = null;
  if (geometry && stage === 'vertex') {
    const gc = chunks(geometry), gp = decode(gc.SHEX || gc.SHDR || new Uint8Array(8)), prim = STAGES[gp.type] === 'geometry' ? primitiveIn(gp) : 0;
    if (prim === 3) { const sig = signature(gc.OSGN || gc.OSG1 || gc.OSG5, gc.OSGN ? 'OSGN' : gc.OSG1 ? 'OSG1' : 'OSG5'); try { passed = { sig, from: passedOn(gp, sig) }; } catch { passed = null; } }
    let g = null; if (prim === 1) try { g = translate(geometry, { clipDistances, inner: 'strip' }); } catch { g = null; }
    if (!passed) { g ??= translate(geometry, { clipDistances, inner: 'triangles' }); joined = { ...g, ...besideVertex(g.text, g.info) }; }
  }
  const decl = { temps: 0, x: {}, cb: {}, t: {}, s: {}, u: {}, g: {}, icb: null, psIn: {}, sysIn: {}, outs: new Set() };
  // input and output registers as arrays (n: how many), when one is addressed by a register
  const arr = { 1: { on: false, n: 0 }, 2: { on: false, n: 0 } };
  const atomicRes = new Set(), cmpTex = new Set(), plainTex = new Set(), cmpSamp = new Set(), plainSamp = new Set(), uavRead = new Set(), sized = new Set();   // (uavRead: the unordered access views it loads from, not by an atomic alone)
  // first pass: declarations, and how resources are used
  for (const ins of prog.insts) {
    const { opc, t, w, ops } = ins, o0 = () => operand(w, ins.q)[0];
    switch (opc) {
      case 0x68: decl.temps = w[1]; break;
      case 0x69: decl.x[w[1]] = w[2]; break;
      // (one read at a row the shader works out is as large as Direct3D's largest, whatever is declared: Direct3D reads what
      // is bound, and WGSL would hold the row inside the array. docs/spec/shaders.md#the-rows-of-a-constant-buffer)
      case 0x59: { const o = o0(); decl.cb[o.idx[0].imm] = (t >> 11) & 1 ? CB_ROWS : o.idx[1].imm; break; }
      case 0x5a: { const o = o0(); decl.s[o.idx[0].imm] = { cmp: ((t >> 11) & 0xf) === 1 }; break; }
      case 0x58: { const [o, q] = operand(w, ins.q); const rt = w[q]; decl.t[o.idx[0].imm] = { dim: (t >> 11) & 0x1f, ty: [null, 'f', 'f', 'i', 'u', 'f'][rt & 0xf] || 'f', samples: (t >> 16) & 0x7f }; break; }
      case 0xa1: { const o = o0(); decl.t[o.idx[0].imm] = { dim: 11 }; break; }
      case 0xa2: { const [o, q] = operand(w, ins.q); decl.t[o.idx[0].imm] = { dim: 12, stride: w[q] }; break; }
      case 0x9c: { const [o, q] = operand(w, ins.q); decl.u[o.idx[0].imm] = { dim: (t >> 11) & 0xf, ty: [null, 'f', 'f', 'i', 'u', 'f'][w[q] & 0xf] || 'f', unorm: (w[q] & 0xf) === 1 || (w[q] & 0xf) === 2 }; break; }
      case 0x9d: { const o = o0(); decl.u[o.idx[0].imm] = { dim: 11 }; break; }
      case 0x9e: { const [o, q] = operand(w, ins.q); decl.u[o.idx[0].imm] = { dim: 12, stride: w[q], counter: !!(t & (1 << 23)) }; break; }
      case 0x9f: { const [o, q] = operand(w, ins.q); decl.g[o.idx[0].imm] = { words: w[q] >>> 2 }; break; }
      case 0xa0: { const [o, q] = operand(w, ins.q); decl.g[o.idx[0].imm] = { stride: w[q], words: (w[q] >>> 2) * w[q + 1] }; break; }
      case 0x9b: info.workgroup = [w[1], w[2], w[3]]; break;
      case 0x6a: if (stage === 'pixel' && t & (1 << 13)) info.early = true; break;   // dcl_globalFlags forceEarlyDepthStencil (EARLY, below)
      case 0x35: if (((t >> 11) & 0xf) === 3) decl.icb = Array.from(w.subarray(2)); break;
      case 0x62: case 0x63: case 0x64: { const o = o0(); decl.psIn[o.idx[0].imm] = (t >> 11) & 0xf; break; }
      case 0x5b: { // dcl_indexRange: the first register, then how many
        const [o, q] = operand(w, ins.q), a = arr[o.type];
        if (!a || o.idx.length !== (makes && o.type === 1 ? 2 : 1)) throw new Error(`dcl_indexRange of operand type ${o.type} (${o.idx.length} indices) is not translated`);
        a.on = true; a.n = Math.max(a.n, o.idx.at(-1).imm + w[q]); break;
      }
      case 0xb2: case 0xb3: throw new Error('UAV counters (Append/Consume buffers, IncrementCounter) are not translated');
      case 0x04: case 0x05: case 0x2c: case 0x78: throw new Error('subroutines (call, label, fcall) are not translated');
    }
    for (const o of ops) if (arr[o.type] && o.idx.some((ix) => ix.rel)) arr[o.type].on = true;
    if (opc >= 0xa9 && opc <= 0xbd) { const r = ops[opc >= 0xb4 ? 1 : 0]; atomicRes.add(`${r.type}/${r.idx[0].imm}`); }
    // (once: run twice for a pixel, it leaves something else: it loads what it stores, or its atomics count: all but and,
    // or, min and max. backend.js bareSamples)
    if (stage === 'pixel' && ((opc >= 0xab && opc <= 0xad) || (opc >= 0xb4 && opc <= 0xbd))) info.once = true;
    if (opc === 0x79 && ops[1].type === 7) sized.add(ops[1].idx[0].imm);
    if (opc === 0xa3) uavRead.add(ops[2].idx[0].imm); else if (opc === 0xa5 || opc === 0xa7) { const r = ops[opc === 0xa5 ? 2 : 3]; if (r.type === 30) uavRead.add(r.idx[0].imm); }
    if (stage === 'pixel' && uavRead.size) info.once = true;
    if ([0x46, 0x47, 0x7e, 0x80].includes(opc)) { const r = ops[opc === 0x80 ? 3 : 2], s = ops[opc === 0x80 ? 4 : 3]; cmpTex.add(r.idx[0].imm); cmpSamp.add(s.idx[0].imm); }
    if ([0x45, 0x48, 0x49, 0x4a, 0x6d, 0x7f].includes(opc)) { const r = ops[opc === 0x7f ? 3 : 2], s = ops[opc === 0x7f ? 4 : 3]; plainTex.add(r.idx[0].imm); plainSamp.add(s.idx[0].imm); }
  }
  // More storage buffers than a stage may have: structured ones that are only read, and whose size is not asked for, are
  // read through a texture instead, those of the largest elements first (they are likely to have the fewest). (Until
  // 2026-12-24 through a uniform buffer of 65,536 bytes: an image built before has such translations)
  const isBuffer = (d) => d.dim === 1 || d.dim === 11 || d.dim === 12;
  // (joined to a geometry shader that makes triangles, with room for its buffers, and for those of indices and of vertices)
  const taken = joined?.makes ? (joined.text.match(/ var<storage/g) || []).length + 1 + Math.min(3, isg.filter((e) => e.sysval === 0).length) : 0;
  let over = Object.values(decl.t).filter(isBuffer).length + Object.entries(decl.u).filter(([r, d]) => isBuffer(d) || atomicRes.has(`30/${r}`)).length + taken - MAX_STORAGE;
  if (over > 0) for (const [r, d] of Object.entries(decl.t).filter(([r, d]) => d.dim === 12 && !sized.has(+r)).sort((a, b) => b[1].stride - a[1].stride)) {
    if (over-- <= 0) break;
    d.inTexture = true;
    notes.add(`t${r}: a buffer read through a texture, as the shader has more than ${MAX_STORAGE} storage buffers`);
  }
  for (const s of cmpSamp) if (plainSamp.has(s)) throw new Error(`sampler s${s} is used both for comparison and plain sampling`);

  // ---- declarations ----
  const head = [], body = [];
  // a typed buffer (Buffer<float>, RWBuffer<uint4>): its view's format and place are an override (typedView), which the
  // back end sets from the view bound; its elements are read and written by functions made for the declared class
  // (inPlaces: whether there is a uniform buffer left for where the views begin, beside those that may still come: a
  // texture that is written may become words, which have one for their size (texelWords), and a structured or raw buffer
  // that is written or asked for its size may have one (viewsAnywhere). And whether they are few enough for it)
  const typed = [], isTyped = (d) => d.dim === 1, others = Object.values(decl.u).filter((d) => !isTyped(d)).length + Object.entries(decl.t).filter(([r, d]) => (d.dim === 11 || d.dim === 12) && sized.has(+r)).length;
  const inPlaces = !inner && !joined && Object.keys(decl.cb).length + others < MAX_UNIFORM && [...Object.values(decl.t), ...Object.values(decl.u)].filter(isTyped).length <= MAX_PLACES;
  const typedBuffer = (name, d) => {
    const cls = d.ty === 'i' ? 'i' : d.ty === 'u' ? 'u' : 'f', view = { f: 2, u: 3, i: 4 }[cls] + (name[0] === 'u' ? 39 : 0);
    Object.assign(info.resources.at(-1), { texel: `${name}_view`, texelClass: cls, texelDefault: view, ...(name[0] === 'u' ? { written: false } : {}), ...(inPlaces ? { place: typed.length } : {}) });
    head.push(`override ${name}_view: u32 = ${view}u;`);
    typed.push({ name, cls, atomic: d.atomic, res: info.resources.at(-1) });
    notes.add(`${name}: a typed buffer, its elements by the view's format (the override ${name}_view)`);
  };
  const bind = (kind, reg, group, kindNo) => info.resources.push({ kind, space: 0, register: reg, count: 1, resourceKind: kindNo, group, binding: reg });
  for (const [r, n] of Object.entries(decl.cb)) { head.push(`@group(0) @binding(${r}) var<uniform> cb${r}: array<vec4<u32>, ${Math.max(1, n)}>;`); bind('cbv', +r, 0, 13); }
  for (const [r, s] of Object.entries(decl.s)) { const cmp = cmpSamp.has(+r); head.push(`@group(2) @binding(${r}) var s${r}: ${cmp ? 'sampler_comparison' : 'sampler'};`); bind('sampler', +r, 2, 14); }
  for (const [r, d] of Object.entries(decl.t)) {
    let ty;
    if (d.inTexture) {
      // (an element past the view's end is zeros: the texture's texels past it are, and there are none past its last row.
      // An element whose first byte is past 32 bits is past any view's end)
      head.push(`@group(1) @binding(${r}) var t${r}: texture_2d<u32>;`,
        `fn t${r}_at(i: u32, w: u32) -> u32 { let a = i * ${d.stride >>> 2}u + w; let x = a >> 2u; if (i >= ${Math.floor(2 ** 32 / d.stride)}u || x >= ${ROW_TEXELS}u * textureDimensions(t${r}).y) { return 0u; } return textureLoad(t${r}, vec2<u32>(x % ${ROW_TEXELS}u, x / ${ROW_TEXELS}u), 0)[a & 3u]; }`);
    } else if (d.dim === 1 || d.dim === 11 || d.dim === 12) { ty = 'array<u32>'; head.push(`@group(1) @binding(${r}) var<storage, read> t${r}: ${ty};`); }
    else {
      const depth = cmpTex.has(+r), s = vt(d.ty, 1);
      d.depth = depth;
      ty = depth ? { 3: 'texture_depth_2d', 8: 'texture_depth_2d_array', 6: 'texture_depth_cube', 10: 'texture_depth_cube_array' }[d.dim]
        : { 2: `texture_1d<${s}>`, 3: `texture_2d<${s}>`, 4: `texture_multisampled_2d<${s}>`, 5: `texture_3d<${s}>`, 6: `texture_cube<${s}>`, 7: `texture_2d_array<${s}>`, 8: `texture_2d_array<${s}>`, 9: `texture_multisampled_2d<${s}>`, 10: `texture_cube_array<${s}>` }[d.dim];
      if (!ty) throw new Error(`t${r}: a ${depth ? 'depth ' : ''}texture of dimension ${d.dim} WGSL has no type for`);
      if (d.dim === 7) throw new Error(`t${r}: 1D texture arrays are not translated`);
      if (d.dim === 9) notes.add(`t${r}: a multisampled 2D array read as a multisampled 2D texture (its first layer)`);
      head.push(`@group(1) @binding(${r}) var t${r}: ${ty};`);
    }
    bind('srv', +r, 1, KIND[d.dim]); if (d.dim === 1) typedBuffer(`t${r}`, d); else if (d.inTexture) info.resources.at(-1).inTexture = true;
  }
  for (const [r, d] of Object.entries(decl.u)) {
    if (d.dim === 1 || d.dim === 11 || d.dim === 12) {
      const atomic = atomicRes.has(`30/${r}`); d.atomic = atomic;
      head.push(`@group(3) @binding(${r}) var<storage, read_write> u${r}: array<${atomic ? 'atomic<u32>' : 'u32'}>;`);
    } else if (atomicRes.has(`30/${r}`)) {
      // WGSL has no atomics on textures: the texels as a buffer, one word each, and its size (texelWords). The back end
      // copies the texture there before the dispatch and back after it
      if (d.ty === 'f' || ![2, 3, 5, 8].includes(d.dim)) throw new Error(`u${r}: atomics on a float or ${d.dim}-dimension texture`);
      Object.assign(d, { atomic: true, texels: true });
      head.push(...texelWords(`u${r}`, +r, true));
      info.resources.push({ kind: 'uav', space: 0, register: +r, count: 1, resourceKind: KIND[d.dim], group: 3, binding: +r, texels: true, ...(uavRead.has(+r) ? { loads: true } : {}) }, texelSize(+r));
      notes.add(`u${r}: a texture with atomics, bound as a buffer of its texels (one word each) and its size at binding ${64 + +r}`);
      continue;
    } else {
      const rw = uavRead.has(+r), fmt = rw ? { f: 'r32float', u: 'r32uint', i: 'r32sint' }[d.ty] : d.unorm ? 'rgba8unorm' : { f: 'rgba16float', u: 'rgba32uint', i: 'rgba32sint' }[d.ty];
      const ty = { 2: 'texture_storage_1d', 3: 'texture_storage_2d', 5: 'texture_storage_3d', 8: 'texture_storage_2d_array' }[d.dim];
      if (!ty) throw new Error(`u${r}: a typed UAV of dimension ${d.dim} WGSL has no storage texture for`);
      d.fmt = fmt;
      info.resources.push({ kind: 'uav', space: 0, register: +r, count: 1, resourceKind: KIND[d.dim], group: 3, binding: +r, format: fmt });
      head.push(`@group(3) @binding(${r}) var u${r}: ${ty}<${fmt}, ${rw ? 'read_write' : 'write'}>;`);
      notes.add(`u${r}: a storage texture declared ${fmt}; the view's format may differ (the back end rewrites the declaration)`);
      continue;
    }
    bind('uav', +r, 3, KIND[d.dim]); if (uavRead.has(+r)) info.resources.at(-1).loads = true; if (d.dim === 1) typedBuffer(`u${r}`, d);
  }
  if (inPlaces && typed.length) {
    const binding = PLACES[stage], rows = Math.ceil(typed.length / 4);
    head.push(`@group(${PLACES.group}) @binding(${binding}) var<uniform> _places: array<vec4<u32>, ${rows}>;`);
    info.resources.push({ kind: 'places', space: 0, register: 0, count: 1, resourceKind: 0, group: PLACES.group, binding });
  }
  for (const [r, d] of Object.entries(decl.g)) { const a = atomicRes.has(`31/${r}`); d.atomic = a; head.push(`var<workgroup> g${r}: array<${a ? 'atomic<u32>' : 'u32'}, ${Math.max(1, d.words)}>;`); }
  // the immediate constant buffer, and an array that holds constants: a constant of the module, not a variable, which a
  // GPU may fill for each pixel (docs/spec/shaders.md#a-table-of-constants). Read through a function: WGSL evaluates a constant's element at a
  // constant index while the shader is made, and refuses one that is no finite float, or is not there. A row past the
  // end reads 0, as in any constant buffer. An array's constructor takes 2,047 elements, and Tint reads no constant of
  // more than 32 KiB: a longer table (Direct3D 11 has up to 4,096 rows) is constants of 1,024 rows
  const table = (name, words) => {
    const n = words.length >> 2, rows = [], part = n > 2047 ? 1024 : n, names = [];
    for (let i = 0; i < n; i++) rows.push(`vec4<u32>(${words.slice(4 * i, 4 * i + 4).map(hex).join(', ')})`);
    for (let at = 0; at < n; at += part) {
      const l = rows.slice(at, at + part), one = part < n ? `${name}${name === 'icb' ? '' : '_'}${names.length}` : name; names.push([one, at, l.length]);
      head.push(`const ${one}: array<vec4<u32>, ${l.length}> = array<vec4<u32>, ${l.length}>(${l.join(', ')});`);
    }
    head.push(`fn _${name}(i: u32) -> vec4<u32> { ${names.map(([one, at, len]) => `if (i < ${at + len}u) { return ${one}[${at ? `i - ${at}u` : 'i'}]; } `).join('')}return vec4<u32>(); }`);
  };
  if (decl.icb) table('icb', decl.icb);
  const tables = constantArrays(prog.insts, decl.x);
  for (const [x, words] of tables.rows) table(`x${x}`, words);

  // ---- reading and writing operands ----
  const scalarReg = new Set([11, 35, 36, 37, 12, 15, 38, 39]);
  const special = { 11: 'vPrim', 12: 'oDepth', 15: 'oMask', 32: 'vThreadID', 33: 'vThreadGroupID', 34: 'vThreadIDInGroup', 35: 'vCoverage', 36: 'vThreadIDInGroupFlattened', 37: 'vGSInstanceID', 38: 'oDepth', 39: 'oDepth' };
  const usedSpecial = new Set(), vRegs = new Set(), oRegs = new Set();
  // an input or output register by its number (an expression when it is addressed by a register)
  const V = (r) => (arr[1].on ? `vreg[${r}]` : `v${r}`), O = (r) => (arr[2].on ? `oreg[${r}]` : `o${r}`);
  // (of a primitive of several vertices: v<vertex>_<register>, or vin[vertex][register] when either is worked out)
  const vertsRead = new Map();   // (vertex -> its registers that are read)
  const vertexIn = ([vx, ix]) => {
    for (let k = 0; k < makes.vertices; k++) if (vx.rel || vx.imm === k) { const l = vertsRead.get(k) ?? new Set(); vertsRead.set(k, l); if (ix.rel) { for (const e of isg) if (e.register !== 0xffffffff) l.add(e.register); } else l.add(ix.imm); }   // (SV_PrimitiveID has an entry and no register)
    return arr[1].on ? `vin[${index(vx)}][${index(ix)}]` : `v${vx.imm}_${ix.imm}`;
  };
  const index = (ix) => { if (!ix.rel) return `${ix.imm}`; const r = rd(ix.rel, 'u', 1); return ix.imm ? `(${r} + ${ix.imm}u)` : r; };
  const reg = (op) => {
    switch (op.type) {
      case 0: return `r${op.idx[0].imm}`;
      case 1: case 2: {
        // (a geometry shader's input: the vertex of its primitive, of which a point has one, then the register)
        if (makes && op.type === 1) return vertexIn(op.idx);
        if (op.idx.length > (strip && op.type === 1 ? 2 : 1)) throw new Error(`${op.type === 1 ? 'input' : 'output'} registers of more than one index`);
        const ix = op.idx.at(-1); if (!ix.rel) (op.type === 1 ? vRegs : oRegs).add(ix.imm);
        return (op.type === 1 ? V : O)(index(ix));
      }
      case 3: return tables.rows.has(op.idx[0].imm) ? `_x${op.idx[0].imm}(${index(op.idx[1])})` : `x${op.idx[0].imm}[${index(op.idx[1])}]`;
      case 8: return `cb${op.idx[0].imm}[${index(op.idx[1])}]`;
      case 9: return `_icb(${index(op.idx[0])})`;
      default: if (special[op.type]) { if (strip || (makes && op.type !== 11 && op.type !== 37)) throw new Error(`a geometry shader that reads ${op.type === 11 ? 'SV_PrimitiveID' : special[op.type]}`); if (op.type === 11 && !makes) notes.add('SV_PrimitiveID reads 0'); usedSpecial.add(op.type); return special[op.type]; }
    }
    throw new Error(`operand type ${op.type} is not translated`);
  };
  // a source as n components of type ty
  function rd(op, ty, n = 4) {
    const swz = op.swz.slice(0, n);
    let e;
    if (op.type === 4) {
      const vals = swz.map((s) => op.imm[op.imm.length === 1 ? 0 : s]);
      if (hideLit) {
        if (ty === 'f') used.bf = true; else used.bu = true;
        const one = (v) => (ty === 'f' ? `_bf(${hex(v)})` : ty === 'u' ? `_bu(${hex(v)})` : `bitcast<i32>(_bu(${hex(v)}))`);
        e = n === 1 ? one(vals[0]) : `${vt(ty, n)}(${vals.map(one).join(', ')})`;
      } else if (op.mod) { e = vals.length === 1 ? lit('u', vals[0], used) : `vec${n}<u32>(${vals.map(hex).join(', ')})`; if (ty !== 'u') e = `bitcast<${vt(ty, n)}>(${e})`; }
      else e = n === 1 ? lit(ty, vals[0], used) : vals.every((v) => v === vals[0]) ? `${vt(ty, n)}(${lit(ty, vals[0], used)})` : `${vt(ty, n)}(${vals.map((v) => lit(ty, v, used)).join(', ')})`;
      if (!op.mod) return e;
    } else {
      const base = reg(op), scalar = scalarReg.has(op.type);
      if (scalar) e = n === 1 ? base : `vec${n}<u32>(${base})`;
      else { const s = swz.map((i) => SWZ[i]).join(''); e = s === 'xyzw' ? base : `${base}.${s}`; }
      if (ty !== 'u') e = `bitcast<${vt(ty, n)}>(${e})`;
    }
    if (op.mod & 2) e = `abs(${e})`;
    if (op.mod & 1) e = ty === 'u' ? `(${n === 1 ? '0u' : `vec${n}<u32>(0u)`} - ${e})` : `(-${e})`;
    return e;
  }
  let depth = 1, tmp = 0, hideLit = false;
  const emit = (s) => body.push('  '.repeat(depth) + s);
  const maskOf = (op) => (op.comps === 4 ? op.mask : 1);
  // write v (n = 4: per component; n = 1: one value to every written component) of type ty to dst
  function wr(dst, v, ty, sat, n = 4) {
    if (dst.type === 13) return;
    if (sat && ty === 'f') { used.nan = used.sat = true; v = `_sat${n === 1 ? '1' : ''}(${v})`; }
    if (ty !== 'u') v = `bitcast<${vt('u', n)}>(${v})`;
    const target = reg(dst);
    if (scalarReg.has(dst.type)) { emit(`${target} = ${n === 1 ? v : `(${v}).x`};`); return; }
    const m = maskOf(dst), cs = [0, 1, 2, 3].filter((i) => m & (1 << i));
    if (n === 4 && m === 0xf) { emit(`${target} = ${v};`); return; }
    if (n === 1 && cs.length === 1) { emit(`${target}.${SWZ[cs[0]]} = ${v};`); return; }
    const t = `q${tmp++}`;
    emit(`{ let ${t} = ${v};${cs.map((i) => ` ${target}.${SWZ[i]} = ${t}${n === 1 ? '' : '.' + SWZ[i]};`).join('')} }`);
  }
  const sat = (ins) => !!(ins.t & (1 << 13));
  const nz = (ins) => !!(ins.t & (1 << 18));
  const { same, dropped } = stage === 'compute' ? groupConditions(prog.insts) : { same: new Set(), dropped: null };
  // a condition (or a switch's value): the group's first invocation's where a group sync depends on it
  const ofGroup = (ins, v) => { if (!same.has(ins)) return v; used.same = true; usedSpecial.add(36); return `_same(${v})`; };
  const cond = (ins, op) => `${ofGroup(ins, rd(op, 'u', 1))} ${nz(ins) ? '!=' : '=='} 0u`;
  const ONES = 'vec4<u32>(0xffffffffu)', ZEROS = 'vec4<u32>(0u)';

  // ---- resources in instructions ----
  const tex = (op) => { const d = decl.t[op.idx[0].imm]; if (!d) throw new Error(`t${op.idx[0].imm} is not declared`); return d; };
  const coordN = { 1: 1, 2: 1, 3: 2, 4: 2, 5: 3, 6: 3, 7: 1, 8: 2, 9: 2, 10: 3 };
  const arrayed = (dim) => dim === 7 || dim === 8 || dim === 10;
  const offs = (ins, dim) => {
    for (const e of ins.ext) if ((e & 0x3f) === 1) {
      const s = (x) => ((x & 8) ? x - 16 : x), u = s((e >> 9) & 0xf), v = s((e >> 13) & 0xf), w2 = s((e >> 17) & 0xf);
      if (!u && !v && !w2) return '';
      if (dim === 6 || dim === 10) throw new Error('offsets on a cube texture');
      return dim === 5 ? `, vec3<i32>(${u}, ${v}, ${w2})` : dim === 2 || dim === 7 ? `, ${u}i` : `, vec2<i32>(${u}, ${v})`;
    }
    return '';
  };
  // the coordinates (and array index) of a sample
  const coords = (op, dim) => { const n = coordN[dim], c = rd(op, 'f', 4); return arrayed(dim) ? `${n === 1 ? `(${c}).x` : `(${c}).${SWZ.slice(0, n)}`}, i32(round((${c}).${SWZ[n]}))` : n === 4 ? c : `(${c}).${SWZ.slice(0, n)}`; };
  const toVec4 = (e, ty, d) => d.depth ? `vec4<f32>(${e}, 0.0f, 0.0f, 1.0f)` : e;
  const resSwz = (e, op) => { const s = op.swz.map((i) => SWZ[i]).join(''); return s === 'xyzw' ? e : `(${e}).${s}`; };
  // a word address in a raw or structured buffer, or in thread group shared memory
  const addr = (r, d, idx, off) => d.stride ? `(${idx}) * ${d.stride >>> 2}u + ((${off}) >> 2u)` : `(${off}) >> 2u`;
  const bufOf = (op) => {
    if (op.type === 7) return { name: `t${op.idx[0].imm}`, d: tex(op) };
    if (op.type === 30) return { name: `u${op.idx[0].imm}`, d: decl.u[op.idx[0].imm] };
    if (op.type === 31) return { name: `g${op.idx[0].imm}`, d: decl.g[op.idx[0].imm] };
    throw new Error(`a buffer operand of type ${op.type}`);
  };
  const load = (b, a) => b.d.atomic ? `atomicLoad(&${b.name}[${a}])` : `${b.name}[${a}]`;
  const store = (b, a, v) => emit(b.d.atomic ? `atomicStore(&${b.name}[${a}], ${v});` : `${b.name}[${a}] = ${v};`);
  // the word an atomic works on
  const texel = (n, a) => `u${n}_at(vec3<u32>(${{ 2: `(${a}).x, 0u, 0u`, 3: `(${a}).xy, 0u` }[decl.u[n].dim] ?? `(${a}).xyz`}))`;
  const atomicAddr = (b, op) => {
    if (b.d.texels) return texel(b.name.slice(1), rd(op, 'u'));
    if (b.d.stride) return addr(b.name, b.d, rd({ ...op, swz: [op.swz[0]] }, 'u', 1), rd({ ...op, swz: [op.swz[1]] }, 'u', 1));
    if (b.d.dim === 11 || b.name[0] === 'g') return `${rd(op, 'u', 1)} >> 2u`;
    return rd(op, 'u', 1);
  };

  // Direct3D's mad rounds its product before it adds, as a mul and an add do; a compiler that joins the two into one
  // operation gives other bits, and joins them in one shader and not in another. What the position comes from has its
  // products rounded (_p: through bits the compiler cannot foresee), so two shaders place a vertex at the same depth
  const position = osg.find((e) => e.sysval === 1), exact = strip || makes || geometry ? 'all' : stage === 'vertex' && position ? positionFrom(prog.insts, position.register) : null;
  const product = (ins, e) => { if (!exact || (exact !== 'all' && !exact.has(ins))) return e; used.p = true; return `_p(${e})`; };

  // ---- the program ----
  const sw = [];
  for (const ins of prog.insts) {
    if (tables.fills.has(ins)) continue;
    const { opc, ops } = ins;
    // literals that WGSL would compute while compiling (where an overflow, a division by zero or a logarithm of a
    // negative number is an error, and Direct3D gives an infinity, a NaN or a wrapped integer): read through a function
    // (when its first source, and its second if it has one, are literals: what WGSL computes first is then constant)
    const src = ops.slice(TWO_DST.has(opc) ? 2 : 1), isLit = (o) => o && o.type === 4;
    hideLit = MAY_FAIL.has(opc) && isLit(src[0]) && (src.length === 1 || isLit(src[1]));
    const top = sw[sw.length - 1];
    if (top && top.labels && opc !== 0x06 && opc !== 0x0a && opc !== 0x17) { emit(`case ${top.labels.join(', ')}: {`); depth++; top.labels = null; top.open = true; }
    const F = (i, n = 4) => rd(ops[i], 'f', n), I = (i, n = 4) => rd(ops[i], 'i', n), U = (i, n = 4) => rd(ops[i], 'u', n);
    const M = (i) => (ops[i].mod ? `bitcast<vec4<u32>>(${F(i)})` : U(i));
    const W = (v, ty, n = 4, d = ops[0]) => wr(d, v, ty, sat(ins), n);
    const cmp = (ty, o) => W(`select(${ZEROS}, ${ONES}, ${rd(ops[1], ty)} ${o} ${rd(ops[2], ty)})`, 'u');
    switch (opc) {
      // declarations (read above)
      case 0x58: case 0x59: case 0x5a: case 0x5f: case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:
      case 0x68: case 0x69: case 0x6a: case 0x9b: case 0x9c: case 0x9d: case 0x9e: case 0x9f: case 0xa0: case 0xa1: case 0xa2: case 0x35: case 0x3a: case 0x5b: break;
      // float arithmetic
      case 0x00: W(`${F(1)} + ${F(2)}`, 'f'); break;
      case 0x38: W(product(ins, `${F(1)} * ${F(2)}`), 'f'); break;
      case 0x0e: W(`${F(1)} / ${F(2)}`, 'f'); break;
      case 0x32: W(`${product(ins, `${F(1)} * ${F(2)}`)} + ${F(3)}`, 'f'); break;
      // (Direct3D's min and max of a NaN and a number give the number; WGSL's give either)
      case 0x33: used.nan = used.minmax = true; W(`_min(${F(1)}, ${F(2)})`, 'f'); break;
      case 0x34: used.nan = used.minmax = true; W(`_max(${F(1)}, ${F(2)})`, 'f'); break;
      case 0x0f: W(`dot(${F(1, 2)}, ${F(2, 2)})`, 'f', 1); break;
      case 0x10: W(`dot(${F(1, 3)}, ${F(2, 3)})`, 'f', 1); break;
      case 0x11: W(`dot(${F(1)}, ${F(2)})`, 'f', 1); break;
      case 0x19: W(`exp2(${F(1)})`, 'f'); break;
      case 0x2f: W(`log2(${F(1)})`, 'f'); break;
      case 0x4b: W(`sqrt(${F(1)})`, 'f'); break;
      case 0x44: W(`inverseSqrt(${F(1)})`, 'f'); break;
      case 0x81: W(`1.0f / ${F(1)}`, 'f'); break;
      case 0x1a: W(`fract(${F(1)})`, 'f'); break;
      case 0x40: W(`round(${F(1)})`, 'f'); break;
      case 0x41: W(`floor(${F(1)})`, 'f'); break;
      case 0x42: W(`ceil(${F(1)})`, 'f'); break;
      case 0x43: W(`trunc(${F(1)})`, 'f'); break;
      // (two destinations: the sources read before either is written, as one may be the other's source)
      case 0x4d: { const t = `q${tmp++}`; emit(`{ let ${t} = ${F(2)};`); depth++; if (ops[0].type !== 13) W(`sin(${t})`, 'f'); if (ops[1].type !== 13) W(`cos(${t})`, 'f', 4, ops[1]); depth--; emit('}'); break; }
      case 0x0b: W(`dpdx(${F(1)})`, 'f'); break;
      case 0x0c: W(`dpdy(${F(1)})`, 'f'); break;
      case 0x7a: W(`dpdxCoarse(${F(1)})`, 'f'); break;
      case 0x7b: W(`dpdxFine(${F(1)})`, 'f'); break;
      case 0x7c: W(`dpdyCoarse(${F(1)})`, 'f'); break;
      case 0x7d: W(`dpdyFine(${F(1)})`, 'f'); break;
      case 0x31: cmp('f', '<'); break;
      case 0x1d: cmp('f', '>='); break;
      case 0x18: cmp('f', '=='); break;
      case 0x39: cmp('f', '!='); break;
      // moves
      case 0x36: if (ops[1].mod || sat(ins)) W(F(1), 'f'); else W(U(1), 'u'); break;
      // (movc and swapc move bits, but a modifier on what they move is a float's: -x is a float negated)
      case 0x37: if (sat(ins)) W(`select(${F(3)}, ${F(2)}, ${U(1)} != ${ZEROS})`, 'f'); else W(`select(${M(3)}, ${M(2)}, ${U(1)} != ${ZEROS})`, 'u'); break;
      case 0x8e: { const t = `q${tmp++}`; emit(`{ let ${t}c = ${U(2)} != ${ZEROS}; let ${t}a = ${M(3)}; let ${t}b = ${M(4)};`); depth++;
        wr(ops[0], `select(${t}a, ${t}b, ${t}c)`, 'u', false); wr(ops[1], `select(${t}b, ${t}a, ${t}c)`, 'u', false); depth--; emit('}'); break; }
      // conversions
      case 0x1b: used.nan = used.ftoi = true; W(`_ftoi(${F(1)})`, 'i'); break;
      case 0x1c: used.nan = used.ftou = true; W(`_ftou(${F(1)})`, 'u'); break;
      case 0x2b: W(`vec4<f32>(${I(1)})`, 'f'); break;
      case 0x56: W(`vec4<f32>(${U(1)})`, 'f'); break;
      case 0x82: used.f32tof16 = true; W(`_f32tof16(${F(1)})`, 'u'); break;
      case 0x83: used.f16tof32 = true; W(`_f16tof32(${U(1)})`, 'f'); break;
      // integers
      case 0x1e: W(`${U(1)} + ${U(2)}`, 'u'); break;
      case 0x26: case 0x51: { // imul / umul: hi, lo
        const s = opc === 0x26 ? 'i' : 'u', t = `q${tmp++}`;
        emit(`{ let ${t}a = ${U(2)}; let ${t}b = ${U(3)};`); depth++;
        if (ops[0].type !== 13) { used[`mulhi_${s}`] = true; W(s === 'i' ? `_mulhi_i(bitcast<vec4<i32>>(${t}a), bitcast<vec4<i32>>(${t}b))` : `_mulhi_u(${t}a, ${t}b)`, s); }
        if (ops[1].type !== 13) W(`${t}a * ${t}b`, 'u', 4, ops[1]);
        depth--; emit('}'); break;
      }
      case 0x23: case 0x52: W(`${U(1)} * ${U(2)} + ${U(3)}`, 'u'); break;
      case 0x4e: { const t = `q${tmp++}`; emit(`{ let ${t}a = ${U(2)}; let ${t}b = ${U(3)}; let ${t}z = ${t}b == ${ZEROS}; let ${t}d = select(${t}b, vec4<u32>(1u), ${t}z);`); depth++;
        wr(ops[0], `select(${t}a / ${t}d, ${ONES}, ${t}z)`, 'u', false); wr(ops[1], `select(${t}a % ${t}d, ${ONES}, ${t}z)`, 'u', false); depth--; emit('}'); break; }
      case 0x84: case 0x85: { const t = `q${tmp++}`, add = opc === 0x84; emit(`{ let ${t}a = ${U(2)}; let ${t}b = ${U(3)};`); depth++;
        wr(ops[0], add ? `${t}a + ${t}b` : `${t}a - ${t}b`, 'u', false); wr(ops[1], add ? `select(${ZEROS}, vec4<u32>(1u), ${t}a + ${t}b < ${t}a)` : `select(${ZEROS}, vec4<u32>(1u), ${t}a < ${t}b)`, 'u', false); depth--; emit('}'); break; }
      case 0x28: W(`${ZEROS} - ${U(1)}`, 'u'); break;
      case 0x24: W(`max(${I(1)}, ${I(2)})`, 'i'); break;
      case 0x25: W(`min(${I(1)}, ${I(2)})`, 'i'); break;
      case 0x53: W(`max(${U(1)}, ${U(2)})`, 'u'); break;
      case 0x54: W(`min(${U(1)}, ${U(2)})`, 'u'); break;
      case 0x29: W(`${U(1)} << (${U(2)} & vec4<u32>(31u))`, 'u'); break;
      case 0x2a: W(`${I(1)} >> (${U(2)} & vec4<u32>(31u))`, 'i'); break;
      case 0x55: W(`${U(1)} >> (${U(2)} & vec4<u32>(31u))`, 'u'); break;
      case 0x01: W(`${U(1)} & ${U(2)}`, 'u'); break;
      case 0x3c: W(`${U(1)} | ${U(2)}`, 'u'); break;
      case 0x57: W(`${U(1)} ^ ${U(2)}`, 'u'); break;
      case 0x3b: W(`~${U(1)}`, 'u'); break;
      case 0x20: cmp('u', '=='); break;
      case 0x27: cmp('u', '!='); break;
      case 0x22: cmp('i', '<'); break;
      case 0x21: cmp('i', '>='); break;
      case 0x4f: cmp('u', '<'); break;
      case 0x50: cmp('u', '>='); break;
      case 0x86: W(`countOneBits(${U(1)})`, 'u'); break;
      case 0x88: W(`firstTrailingBit(${U(1)})`, 'u'); break;
      case 0x87: { const t = `q${tmp++}`; emit(`{ let ${t} = ${U(1)};`); depth++; wr(ops[0], `select(vec4<u32>(31u) - firstLeadingBit(${t}), ${ONES}, ${t} == ${ZEROS})`, 'u', false); depth--; emit('}'); break; }
      case 0x89: { const t = `q${tmp++}`; emit(`{ let ${t} = firstLeadingBit(${I(1)});`); depth++; wr(ops[0], `select(bitcast<vec4<u32>>(vec4<i32>(31) - ${t}), ${ONES}, ${t} == vec4<i32>(-1))`, 'u', false); depth--; emit('}'); break; }
      case 0x8a: case 0x8b: { // ubfe / ibfe: width, offset, value
        const t = `q${tmp++}`, s = opc === 0x8a ? 'u' : 'i';
        emit(`{ let ${t}w = ${U(1)} & vec4<u32>(31u); let ${t}o = ${U(2)} & vec4<u32>(31u); let ${t}v = ${rd(ops[3], s)};`); depth++;
        const x = `vec4<${vt(s, 1)}>(${[0, 1, 2, 3].map((i) => `extractBits(${t}v.${SWZ[i]}, ${t}o.${SWZ[i]}, ${t}w.${SWZ[i]})`).join(', ')})`;
        // (a width of 0 gives 0, in WGSL as in Direct3D; Chrome on Metal gives the sign of the bit below the offset)
        wr(ops[0], s === 'i' ? `select(${x}, vec4<i32>(0), ${t}w == vec4<u32>(0u))` : x, s, false); depth--; emit('}'); break;
      }
      case 0x8c: { // bfi: width, offset, insert, base
        const t = `q${tmp++}`; emit(`{ let ${t}w = ${U(1)} & vec4<u32>(31u); let ${t}o = ${U(2)} & vec4<u32>(31u); let ${t}i = ${U(3)}; let ${t}b = ${U(4)};`); depth++;
        wr(ops[0], `vec4<u32>(${[0, 1, 2, 3].map((i) => `insertBits(${t}b.${SWZ[i]}, ${t}i.${SWZ[i]}, ${t}o.${SWZ[i]}, ${t}w.${SWZ[i]})`).join(', ')})`, 'u', false); depth--; emit('}'); break;
      }
      case 0x8d: W(`reverseBits(${U(1)})`, 'u'); break;
      // control flow
      case 0x1f: emit(`if (${cond(ins, ops[0])}) {`); depth++; break;
      case 0x12: depth--; emit('} else {'); depth++; break;
      case 0x15: depth--; emit('}'); break;
      case 0x30: emit('loop {'); depth++; break;
      case 0x16: depth--; emit('}'); break;
      case 0x02: emit('break;'); break;
      case 0x03: emit(`if (${cond(ins, ops[0])}) { break; }`); break;
      case 0x07: emit('continue;'); break;
      case 0x08: emit(`if (${cond(ins, ops[0])}) { continue; }`); break;
      // (the vertex this call is for, or the last of its triangle: nothing after it counts. A cut: no emit comes after it,
      // stripOfPoints; or the strips' lengths are known, trianglesOf)
      case 0x13: case 0x14: case 0x75: case 0x77: emit('if (_emit()) { return; }'); if (makes && !makes.length && (opc === 0x14 || opc === 0x77)) emit('_since = 0u;'); break;
      case 0x09: case 0x76: if (makes && !makes.length) emit('_since = 0u;'); break;
      case 0x5c: case 0x5d: case 0x5e: case 0x8f: case 0xce: break;
      case 0x3e: emit('return;'); break;
      case 0x3f: emit(`if (${cond(ins, ops[0])}) { return; }`); break;
      case 0x0d: if (stage !== 'pixel') throw new Error('discard outside a pixel shader'); emit(`if (${cond(ins, ops[0])}) { discard; }`); break;
      case 0x4c: emit(`switch (${same.has(ins) ? `bitcast<i32>(${ofGroup(ins, U(0, 1))})` : I(0, 1)}) {`); depth++; sw.push({ labels: [], open: false, def: false }); break;
      case 0x06: case 0x0a: {
        const s = top; if (!s) throw new Error('case outside a switch');
        if (s.open) { depth--; emit('}'); s.open = false; }
        s.labels ??= [];
        if (opc === 0x0a) { s.labels.push('default'); s.def = true; } else s.labels.push(`${ops[0].imm[0] | 0}i`);
        break;
      }
      case 0x17: { const s = sw.pop(); if (s.labels) { emit(`case ${s.labels.join(', ')}: {}`); if (s.labels.includes('default')) s.def = true; } if (s.open) { depth--; emit('}'); } if (!s.def) emit('default: {}'); depth--; emit('}'); break; }
      // textures
      case 0x45: case 0x4a: case 0x48: case 0x49: case 0x46: case 0x47: {
        const r = ops[2], s = ops[3], d = tex(r), tn = `t${r.idx[0].imm}`, sn = `s${s.idx[0].imm}`;
        let c = coords(ops[1], d.dim), o = offs(ins, d.dim);
        if (d.dim === 4 || d.dim === 9 || d.dim === 1) throw new Error(`sampling a texture of dimension ${d.dim}`);
        // (WGSL has no offset for 1D textures: added to the coordinate, in texels of the first level)
        if (d.dim === 2 && o) { c = `${c} + f32(${o.slice(2)}) / f32(textureDimensions(${tn}, 0))`; o = ''; notes.add('a texel offset on a 1D texture is added to the coordinate in texels of level 0'); }
        let e;
        if (opc === 0x45) { if (stage !== 'pixel') throw new Error('sample outside a pixel shader'); e = `textureSample(${tn}, ${sn}, ${c}${o})`; }
        else if (opc === 0x4a) e = `textureSampleBias(${tn}, ${sn}, ${c}, ${F(4, 1)}${o})`;
        else if (opc === 0x48) e = d.depth ? `textureSampleLevel(${tn}, ${sn}, ${c}, max(i32(floor(${F(4, 1)} + 0.5f)), 0)${o})` : `textureSampleLevel(${tn}, ${sn}, ${c}, ${F(4, 1)}${o})`;
        else if (opc === 0x49) { const n = coordN[d.dim]; e = `textureSampleGrad(${tn}, ${sn}, ${c}, ${rd(ops[4], 'f', n)}, ${rd(ops[5], 'f', n)}${o})`; }
        else { e = `${opc === 0x46 ? 'textureSampleCompare' : 'textureSampleCompareLevel'}(${tn}, ${sn}, ${c}, ${F(4, 1)}${o})`; W(e, 'f', 1); break; }
        if (d.dim === 2 && opc !== 0x45) throw new Error('only plain sampling of 1D textures');
        W(resSwz(toVec4(e, 'f', d), r), 'f'); break;
      }
      case 0x6d: case 0x7e: case 0x7f: case 0x80: { // gather4 (_c, _po, _po_c)
        const po = opc === 0x7f || opc === 0x80, r = ops[po ? 3 : 2], s = ops[po ? 4 : 3], d = tex(r), tn = `t${r.idx[0].imm}`, sn = `s${s.idx[0].imm}`;
        let o = offs(ins, d.dim), c = coords(ops[1], d.dim);
        if (po) { // (6 bits of each offset, signed; WGSL's are constants from -8 to 7, so any other moves the coordinate by its texels)
          const k = ops[2].type === 4 ? [0, 1].map((i) => (ops[2].imm[ops[2].imm.length === 1 ? 0 : ops[2].swz[i]] << 26) >> 26) : null;
          if (k && k.every((x) => x >= -8 && x < 8)) o = k[0] || k[1] ? `, vec2<i32>(${k[0]}, ${k[1]})` : '';
          else {
            const a = F(1), by = k ? `vec2<f32>(${k[0]}.0f, ${k[1]}.0f)` : `vec2<f32>(extractBits((${I(2)}).xy, 0u, 6u))`;
            c = `(${a}).xy + ${by} / vec2<f32>(textureDimensions(${tn}, 0))${arrayed(d.dim) ? `, i32(round((${a}).z))` : ''}`;
            notes.add('gather4 with an offset that is not a constant from -8 to 7: the coordinate is moved by it');
          }
        }
        const e = opc === 0x6d || opc === 0x7f ? (d.depth ? `textureGather(${tn}, ${sn}, ${c}${o})` : `textureGather(${s.swz[0]}, ${tn}, ${sn}, ${c}${o})`) : `textureGatherCompare(${tn}, ${sn}, ${c}, ${F(po ? 5 : 4, 1)}${o})`;
        W(resSwz(e, r), d.ty === 'u' ? 'u' : d.ty === 'i' ? 'i' : 'f'); break;
      }
      case 0x2d: case 0x2e: { // ld, ld2dms
        const r = ops[2], d = tex(r), tn = `t${r.idx[0].imm}`, a = rd(ops[1], 'i'), o = offs(ins, d.dim), ty = d.ty || 'u';
        let e;
        if (d.dim === 1) { W(resSwz(`${tn}_load(${rd(ops[1], 'u', 1)})`, r), 'u'); break; }
        const add = (x, n) => (o ? `${x} + ${o.slice(2)}` : x);
        if (d.dim === 4 || d.dim === 9) e = `textureLoad(${tn}, ${add(`(${a}).xy`)}, ${rd(ops[3], 'i', 1)})`;
        else if (d.dim === 2) e = `textureLoad(${tn}, ${add(`(${a}).x`)}, (${a}).w)`;   // (the level is in .w for every dimension)
        else if (d.dim === 3) e = `textureLoad(${tn}, ${add(`(${a}).xy`)}, (${a}).w)`;
        else if (d.dim === 8) e = `textureLoad(${tn}, ${add(`(${a}).xy`)}, (${a}).z, (${a}).w)`;
        else if (d.dim === 5) e = `textureLoad(${tn}, ${add(`(${a}).xyz`)}, (${a}).w)`;
        else throw new Error(`ld from a texture of dimension ${d.dim}`);
        W(resSwz(toVec4(e, ty, d), r), d.depth ? 'f' : ty); break;
      }
      case 0x6c: { // lod: the level sample would take, clamped to the texture's levels and not (WGSL has no such function)
        const r = ops[2], d = tex(r), tn = `t${r.idx[0].imm}`, n = coordN[d.dim], t = `q${tmp++}`;
        if (stage !== 'pixel') throw new Error('lod outside a pixel shader');
        if (d.dim === 1 || d.dim === 4 || d.dim === 9 || n === undefined) throw new Error(`lod of a texture of dimension ${d.dim}`);
        // the derivatives of the coordinates in texels of level 0 (a cube's: on the face they point at)
        used.lod = true; if (n === 3 && d.dim !== 5) used.cubed = true;
        emit(`{ let ${t} = ${F(1, n)}; let ${t}s = vec3<f32>(${n === 1 ? `f32(textureDimensions(${tn}, 0)), 0.0f, 0.0f` : d.dim === 5 ? `textureDimensions(${tn}, 0)` : `vec2<f32>(textureDimensions(${tn}, 0)), 0.0f`});`); depth++;
        const dd = (f) => (d.dim === 6 || d.dim === 10 ? `_cubed(${t}, ${f}(${t}))` : n === 1 ? `vec3<f32>(${f}(${t}), 0.0f, 0.0f)` : n === 2 ? `vec3<f32>(${f}(${t}), 0.0f)` : `${f}(${t})`);
        W(resSwz(`_lod(${dd('dpdxCoarse')} * ${t}s, ${dd('dpdyCoarse')} * ${t}s, textureNumLevels(${tn}))`, r), 'f'); depth--; emit('}');
        notes.add('a level of detail (lod) is computed as an isotropic sampler without a bias or limits of its own takes it');
        break;
      }
      case 0x3d: { // resinfo: mip, resource
        const r = ops[2], uav = r.type === 30, d = uav ? decl.u[r.idx[0].imm] : tex(r), tn = `${uav ? 'u' : 't'}${r.idx[0].imm}`, mode = (ins.t >> 11) & 3, t = `q${tmp++}`, ms = d.dim === 4 || d.dim === 9;
        const put = (v) => {
          if (mode === 2) wr(ops[0], resSwz(v, r), 'u', sat(ins));
          else if (mode === 1) wr(ops[0], resSwz(`vec4<f32>(1.0f / vec3<f32>(${v}.xyz), f32(${v}.w))`, r), 'f', sat(ins));
          else wr(ops[0], resSwz(`vec4<f32>(${v})`, r), 'f', sat(ins));
        };
        if (uav) { // (an unordered access view has one level; a texture with atomics, its size beside it: width, height, depth or layers)
          const n = { 2: 1, 5: 3 }[d.dim] ?? 2, dims = d.texels ? `${tn}_size` : `textureDimensions(${tn})`, size = [0, 1, 2].slice(0, n).map((i) => (n === 1 && !d.texels ? `${dims}` : `${dims}.${SWZ[i]}`));
          if (d.dim === 8) size.push(d.texels ? `${dims}.z` : `textureNumLayers(${tn})`);
          while (size.length < 3) size.push('0u');
          emit(`{ let ${t} = select(vec4<u32>(0u, 0u, 0u, 1u), vec4<u32>(${size.join(', ')}, 1u), ${U(1, 1)} == 0u);`); depth++;
          put(t); depth--; emit('}'); break;
        }
        // (a level past the last: Direct3D's sizes are 0, WGSL's are not known; the levels are counted either way)
        const lv = ms ? '' : `, min(${t}l, ${t}n - 1u)`, n = { 2: 1, 7: 1 }[d.dim] ?? (d.dim === 5 ? 3 : 2);
        emit(ms ? `{` : `{ let ${t}l = ${U(1, 1)}; let ${t}n = textureNumLevels(${tn});`); depth++;
        const dims = `textureDimensions(${tn}${lv})`, size = n === 1 ? [dims] : [0, 1, 2].slice(0, n).map((i) => `${dims}.${SWZ[i]}`);
        if (arrayed(d.dim)) size.push(`textureNumLayers(${tn})`);
        while (size.length < 3) size.push('0u');
        size.push(ms ? '1u' : `${t}n`);
        const v = ms ? `vec4<u32>(${size.join(', ')})` : `select(vec4<u32>(0u, 0u, 0u, ${t}n), vec4<u32>(${size.join(', ')}), ${t}l < ${t}n)`;
        put(v); depth--; emit('}'); break;
      }
      case 0x6e: { // sample_pos: where a sample lies from its pixel's centre (WebGPU has 1 or 4 samples, at Direct3D's standard places)
        const r = ops[1]; if (r.type !== 7) throw new Error('sample_pos of the rasterizer');
        used.spos = true; W(resSwz(`_spos(textureNumSamples(t${r.idx[0].imm}), ${U(2, 1)})`, r), 'f'); break;
      }
      case 0x6f: { // sample_info: the count, then zeros
        const r = ops[1], uint = (ins.t >> 11) & 3; if (r.type !== 7) throw new Error('sample_info of the rasterizer');
        const v = `textureNumSamples(t${r.idx[0].imm})`; W(resSwz(uint ? `vec4<u32>(${v}, 0u, 0u, 0u)` : `vec4<f32>(f32(${v}), 0.0f, 0.0f, 0.0f)`, r), uint ? 'u' : 'f'); break;
      }
      case 0x79: { const b = bufOf(ops[1]), len = `arrayLength(&${b.name})`; W(b.d.stride ? `${len} / ${b.d.stride >>> 2}u` : b.d.dim === 11 ? `${len} * 4u` : b.d.dim === 1 ? `${b.name}_len()` : len, 'u', 1); break; }
      // buffers and thread group memory
      case 0xa7: case 0xa5: { // ld_structured (index, offset, res) / ld_raw (offset, res)
        const st = opc === 0xa7, r = ops[st ? 3 : 2], b = bufOf(r), t = `q${tmp++}`;
        emit(b.d.inTexture ? `{ let ${t} = ${U(1, 1)}; let ${t}o = (${U(2, 1)}) >> 2u;` : `{ let ${t} = ${st ? addr(b.name, b.d, U(1, 1), U(2, 1)) : `${U(1, 1)} >> 2u`};`); depth++;
        const m = maskOf(ops[0]), at = (k) => b.d.inTexture ? `${b.name}_at(${t}, ${t}o + ${k}u)` : load(b, `${t} + ${k}u`), parts = [0, 1, 2, 3].map((i) => (m & (1 << i)) ? at(r.swz[i]) : '0u');
        wr(ops[0], `vec4<u32>(${parts.join(', ')})`, 'u', false); depth--; emit('}'); break;
      }
      case 0xa8: case 0xa6: { // store_structured (dst, index, offset, value) / store_raw (dst, offset, value)
        const st = opc === 0xa8, b = bufOf(ops[0]), t = `q${tmp++}`;
        emit(`{ let ${t} = ${st ? addr(b.name, b.d, U(1, 1), U(2, 1)) : `${U(1, 1)} >> 2u`}; let ${t}v = ${U(st ? 3 : 2)};`); depth++;
        let k = 0; for (let i = 0; i < 4; i++) if (ops[0].mask & (1 << i)) store(b, `${t} + ${k++}u`, `${t}v.${SWZ[i]}`);
        depth--; emit('}'); break;
      }
      case 0xa3: { // ld_uav_typed
        const r = ops[2], n = r.idx[0].imm, d = decl.u[n];
        if (d.dim === 1) { W(resSwz(`u${n}_load(${rd(ops[1], 'u', 1)})`, r), 'u'); break; }
        if (d.texels) { W(resSwz(`vec4<u32>(${load({ name: `u${n}`, d }, texel(n, rd(ops[1], 'u')))})`, r), 'u'); break; }
        const a = rd(ops[1], 'i'), e = d.dim === 8 ? `textureLoad(u${n}, (${a}).xy, (${a}).z)` : d.dim === 5 ? `textureLoad(u${n}, (${a}).xyz)` : d.dim === 2 ? `textureLoad(u${n}, (${a}).x)` : `textureLoad(u${n}, (${a}).xy)`;
        W(resSwz(e, r), d.ty); break;
      }
      case 0xa4: { // store_uav_typed: dst, coords, value
        const n = ops[0].idx[0].imm, d = decl.u[n];
        if (d.dim === 1) { typed.find((x) => x.name === `u${n}`).res.written = true; emit(`u${n}_store(${rd(ops[1], 'u', 1)}, ${rd(ops[2], 'u')});`); break; }
        if (d.texels) { store({ name: `u${n}`, d }, texel(n, rd(ops[1], 'u')), rd(ops[2], 'u', 1)); break; }
        const a = rd(ops[1], 'i'), v = rd(ops[2], d.ty);
        emit(d.dim === 8 ? `textureStore(u${n}, (${a}).xy, (${a}).z, ${v});` : d.dim === 5 ? `textureStore(u${n}, (${a}).xyz, ${v});` : d.dim === 2 ? `textureStore(u${n}, (${a}).x, ${v});` : `textureStore(u${n}, (${a}).xy, ${v});`);
        break;
      }
      case 0xbe: { // sync
        const f = (ins.t >> 11) & 0xff;
        if (!dropped || dropped.has(ins)) { notes.add(`a memory barrier ${dropped ? 'inside control flow' : 'in a pixel shader'} is dropped: WGSL has none there`); break; }
        // 1: the threads of the group, 2: their shared memory, 4 and 8: UAVs (the group's, everyone's)
        if (f & 0xc) emit('storageBarrier();');
        if (f & 0x3) emit('workgroupBarrier();');
        break;
      }
      default:
        if (opc >= 0xa9 && opc <= 0xbd) { // atomics
          const imm = opc >= 0xb4, dst = imm ? ops[0] : null, r = ops[imm ? 1 : 0], b = bufOf(r), tb = b.d.dim === 1 && b.name[0] === 'u', ti = tb ? `q${tmp++}` : '', a = tb ? `${ti} + ((${placeIn(b.name, typed.find((x) => x.name === b.name).res.place)} >> 2u) & 0x3fu)` : atomicAddr(b, ops[imm ? 2 : 1]);
          // (a typed buffer's: an element past the view's end is left alone)
          if (tb) { emit(`{ let ${ti} = ${atomicAddr(b, ops[imm ? 2 : 1])}; if (${ti} < ${b.name}_len()) {`); depth++; }
          const done = () => { if (tb) { depth--; emit('} }'); } };
          const v = (i) => rd(ops[(imm ? 3 : 2) + i], 'u', 1), p = `&${b.name}[${a}]`, base = imm ? opc - 0xb4 : opc - 0xa9;
          // and or xor cmp iadd imax imin umax umin (atomic_*); iadd and or xor exch cmp_exch imax imin umax umin (imm_atomic_*)
          const kind = imm ? ['add', 'and', 'or', 'xor', 'exch', 'cmp', 'imax', 'imin', 'umax', 'umin'][base] : ['and', 'or', 'xor', 'cmp', 'add', 'imax', 'imin', 'umax', 'umin'][base];
          const fn = { add: 'atomicAdd', and: 'atomicAnd', or: 'atomicOr', xor: 'atomicXor', exch: 'atomicExchange', umax: 'atomicMax', umin: 'atomicMin' }[kind];
          const t = `q${tmp++}`;
          if (fn) { if (dst) wr(dst, `${fn}(${p}, ${v(0)})`, 'u', false, 1); else emit(`${fn}(${p}, ${v(0)});`); done(); break; }
          // compare-exchange (strong, from the weak one) and signed min / max as a loop of them
          emit(`{ let ${t}p = ${a};`); depth++;
          const q = `&${b.name}[${t}p]`;
          if (kind === 'cmp') { emit(`let ${t}c = ${v(0)}; let ${t}v = ${v(1)}; var ${t}o: u32;`); emit(`loop { let ${t}r = atomicCompareExchangeWeak(${q}, ${t}c, ${t}v); if (${t}r.exchanged || ${t}r.old_value != ${t}c) { ${t}o = ${t}r.old_value; break; } }`); }
          else { const op = kind === 'imax' ? 'max' : 'min'; emit(`let ${t}v = bitcast<i32>(${v(0)}); var ${t}o = atomicLoad(${q});`); emit(`loop { let ${t}r = atomicCompareExchangeWeak(${q}, ${t}o, bitcast<u32>(${op}(bitcast<i32>(${t}o), ${t}v))); if (${t}r.exchanged) { break; } ${t}o = ${t}r.old_value; }`); }
          if (dst) wr(dst, `${t}o`, 'u', false, 1);
          depth--; emit('}'); done(); break;
        }
        if (opc === 0xcc || opc === 0xcd) { notes.add('EvaluateAttributeAtSample/AtCentroid read the attribute as interpolated'); W(rd(ops[1], 'u'), 'u'); break; }
        throw new Error(`opcode 0x${opc.toString(16)} is not translated`);
    }
  }

  // ---- the entry point ----
  const out = [], comp = (e) => SWZ[Math.max(0, 31 - Math.clz32(e.mask & -e.mask))];
  if (!strip && !makes) out.push('// generated by tools/dxbc-wgsl/dxbc2wgsl.mjs', 'diagnostic(off, derivative_uniformity);', '');
  out.push(...head);
  const regs = (sig) => { const m = new Map(); for (const e of sig) { if (e.register === 0xffffffff) continue; if (!m.has(e.register)) m.set(e.register, []); m.get(e.register).push(e); } return m; };
  const privs = [];
  for (let i = 0; i < decl.temps; i++) privs.push(`r${i}`);
  const inRegs = regs(isg), outRegs = regs(osg);
  const vs = [...new Set([...inRegs.keys(), ...vRegs])];
  const os = stage === 'compute' ? [] : [...new Set([...[...outRegs].filter(([, es]) => es.some((e) => stage !== 'pixel' || e.sysval === 0 || e.sysval === 64)).map(([r]) => r), ...oRegs])];
  if (makes && arr[1].on) out.push(`var<private> vin: array<array<vec4<u32>, ${Math.max(1, arr[1].n, ...vs.map((r) => r + 1))}>, ${makes.vertices}>;`);
  else if (makes) for (const [k, l] of [...vertsRead].sort((a, b) => a[0] - b[0])) for (const r of l) privs.push(`v${k}_${r}`);
  for (const [k, list, name] of makes ? [[2, os, 'o']] : [[1, vs, 'v'], [2, os, 'o']]) {
    if (arr[k].on) out.push(`var<private> ${name}reg: array<vec4<u32>, ${Math.max(arr[k].n, ...list.map((r) => r + 1))}>;`);
    else for (const r of list) privs.push(`${name}${r}`);
  }
  // (a geometry shader's outputs as they were at its last emit, at most the one this call is for)
  const saved = (e) => (strip || makes ? e.replace(/^o/, 'e') : e);
  if ((strip || makes) && arr[2].on) out.push(`var<private> ereg: array<vec4<u32>, ${Math.max(arr[2].n, ...os.map((r) => r + 1))}>;`); else if (strip || makes) privs.push(...os.map((r) => `e${r}`));
  for (const p of privs) out.push(`var<private> ${p}: vec4<u32>;`);
  for (const sp of usedSpecial) out.push(`var<private> ${special[sp]}: ${scalarReg.has(sp) ? 'u32' : 'vec4<u32>'};`);
  out.push(...typed.flatMap((x) => typedFunctions(x, body, used)));
  if (used.same) out.push('var<workgroup> _first: u32;', 'fn _same(v: u32) -> u32 { if (vThreadIDInGroupFlattened == 0u) { _first = v; } return workgroupUniformLoad(&_first); }');
  if (used.bf) out.push('fn _bf(b: u32) -> f32 { return bitcast<f32>(b); }');
  if (used.bu) out.push('fn _bu(b: u32) -> u32 { return b; }');
  // Direct3D's conversions: NaN to 0, out of range to the ends (WGSL's stop at the last float below them)
  // (NaN told by its bits: a compiler that takes floats to be numbers may drop v != v)
  if (used.nan) out.push('fn _nan(v: vec4<f32>) -> vec4<bool> { return (bitcast<vec4<u32>>(v) & vec4<u32>(0x7fffffffu)) > vec4<u32>(0x7f800000u); }');
  if (used.ftoi) out.push('fn _ftoi(v: vec4<f32>) -> vec4<i32> { return select(select(select(vec4<i32>(v), vec4<i32>(i32(-2147483647) - 1), v <= vec4<f32>(-2147483648.0f)), vec4<i32>(2147483647), v >= vec4<f32>(2147483648.0f)), vec4<i32>(0), _nan(v)); }');
  if (used.ftou) out.push('fn _ftou(v: vec4<f32>) -> vec4<u32> { return select(select(vec4<u32>(v), vec4<u32>(0xffffffffu), v >= vec4<f32>(4294967296.0f)), vec4<u32>(0u), _nan(v)); }');
  // (Direct3D's saturate of a NaN is 0, its min and max of a NaN and a number the number)
  if (used.sat) out.push('fn _sat(v: vec4<f32>) -> vec4<f32> { return select(saturate(v), vec4<f32>(0.0f), _nan(v)); }',
    SAT1);
  if (used.minmax) out.push('fn _min(a: vec4<f32>, b: vec4<f32>) -> vec4<f32> { return select(select(min(a, b), a, _nan(b)), b, _nan(a)); }',
    'fn _max(a: vec4<f32>, b: vec4<f32>) -> vec4<f32> { return select(select(max(a, b), a, _nan(b)), b, _nan(a)); }');
  if (used.f32tof16) out.push('fn _f32tof16(v: vec4<f32>) -> vec4<u32> { return vec4<u32>(pack2x16float(vec2<f32>(v.x, 0.0f)), pack2x16float(vec2<f32>(v.y, 0.0f)), pack2x16float(vec2<f32>(v.z, 0.0f)), pack2x16float(vec2<f32>(v.w, 0.0f))); }');
  if (used.f16tof32) out.push('fn _f16tof32(v: vec4<u32>) -> vec4<f32> { return vec4<f32>(unpack2x16float(v.x & 0xffffu).x, unpack2x16float(v.y & 0xffffu).x, unpack2x16float(v.z & 0xffffu).x, unpack2x16float(v.w & 0xffffu).x); }');
  // Direct3D's level of detail (the 11.3 functional specification, 7.18.11: isotropic): the log2 of the longer of the
  // two derivatives, in texels. (a derivative of zero has no logarithm: -63 stands for it)
  if (used.spos) out.push('fn _spos(n: u32, i: u32) -> vec4<f32> { if (n != 4u || i > 3u) { return vec4<f32>(); } return vec4<f32>(array<vec2<f32>, 4>(vec2<f32>(-0.125f, -0.375f), vec2<f32>(0.375f, -0.125f), vec2<f32>(-0.375f, 0.125f), vec2<f32>(0.125f, 0.375f))[i], 0.0f, 0.0f); }');
  if (used.lod) out.push('fn _lod(x: vec3<f32>, y: vec3<f32>, n: u32) -> vec4<f32> { let l = 0.5f * log2(max(max(dot(x, x), dot(y, y)), 1.17549435e-38f)); return vec4<f32>(clamp(l, 0.0f, f32(n) - 1.0f), l, 0.0f, 0.0f); }');
  // (a cube's derivative d at c, on the face c points at, whose side is 2 long)
  if (used.cubed) out.push('fn _cubed(c: vec3<f32>, d: vec3<f32>) -> vec3<f32> { let a = abs(c); var p = c; var q = d; if (a.z < a.x || a.z < a.y) { if (a.y >= a.x) { p = c.xzy; q = d.xzy; } else { p = c.zyx; q = d.zyx; } } return vec3<f32>(0.5f * (p.z * q.xy - p.xy * q.z) / (p.z * p.z), 0.0f); }');
  for (const s of ['u', 'i']) if (used[`mulhi_${s}`]) {
    // the high 32 bits of a 32 x 32 multiplication, from 16-bit halves
    if (s === 'u') out.push('fn _mulhi1_u(a: u32, b: u32) -> u32 { let al = a & 0xffffu; let ah = a >> 16u; let bl = b & 0xffffu; let bh = b >> 16u; let m = al * bh + ((al * bl) >> 16u); let n = ah * bl + (m & 0xffffu); return ah * bh + (m >> 16u) + (n >> 16u); }',
      'fn _mulhi_u(a: vec4<u32>, b: vec4<u32>) -> vec4<u32> { return vec4<u32>(_mulhi1_u(a.x, b.x), _mulhi1_u(a.y, b.y), _mulhi1_u(a.z, b.z), _mulhi1_u(a.w, b.w)); }');
    else {
      if (!used.mulhi_u) out.push('fn _mulhi1_u(a: u32, b: u32) -> u32 { let al = a & 0xffffu; let ah = a >> 16u; let bl = b & 0xffffu; let bh = b >> 16u; let m = al * bh + ((al * bl) >> 16u); let n = ah * bl + (m & 0xffffu); return ah * bh + (m >> 16u) + (n >> 16u); }');
      out.push('fn _mulhi1_i(a: i32, b: i32) -> i32 { var h = _mulhi1_u(bitcast<u32>(a), bitcast<u32>(b)); if (a < 0) { h -= bitcast<u32>(b); } if (b < 0) { h -= bitcast<u32>(a); } return bitcast<i32>(h); }',
        'fn _mulhi_i(a: vec4<i32>, b: vec4<i32>) -> vec4<i32> { return vec4<i32>(_mulhi1_i(a.x, b.x), _mulhi1_i(a.y, b.y), _mulhi1_i(a.z, b.z), _mulhi1_i(a.w, b.w)); }');
    }
  }
  if (strip) out.push('var<private> _want: u32;', 'var<private> _emitted: u32;', `fn _emit() -> bool { ${(arr[2].on ? ['reg'] : os).map((r) => `e${r} = o${r}; `).join('')}_emitted++; return _emitted > _want; }`);
  if (makes) {
    const save = (arr[2].on ? ['reg'] : os).map((r) => `e${r} = o${r}; `).join(''), lay = osg.find((e) => e.sysval === 4);
    out.push(...emitter(makes, save, lay ? `${O(lay.register)}.${comp(lay)}` : ''));
  }
  // (_zero: 0, from an input's bits by way of floats: no compiler works out what a conversion may give)
  // (declared: the registers of the inputs the code reads. A signature may name others)
  const read = new Set(prog.insts.filter((x) => x.opc >= 0x5f && x.opc <= 0x61).map((x) => x.w[2]));
  const own = makes ? [...vertsRead].flatMap(([k, l]) => Array.from(l, (r) => (arr[1].on ? `vin[${k}][${r}]` : `v${k}_${r}`)))[0] : joined?.makes ? [...read].map((r) => V(r))[0] : undefined;
  const seed = [...inRegs].find(([, es]) => es.some((e) => e.sysval === 0 && e.mask & 1))?.[0] ?? [...inRegs].find(([, es]) => es.some((e) => e.mask & 1))?.[0];
  if (used.p) out.push('var<private> _zero: u32;', 'fn _p(v: vec4<f32>) -> vec4<f32> { return bitcast<vec4<f32>>(bitcast<vec4<u32>>(v) ^ vec4<u32>(_zero)); }');
  out.push('', 'fn run() {');
  if (used.p && (makes || joined?.makes ? own : seed) !== undefined) out.push(`  _zero = u32(saturate(f32(${own ?? V(seed)}.x)) * 0.5f);`);
  for (const [x, n] of Object.entries(decl.x)) if (!tables.rows.has(+x)) out.push(`  var x${x}: array<vec4<u32>, ${n}>;`);
  out.push(...body, '}', '');

  const ins = [], copyIn = [], copySys = [], outs = [], copyOut = [];
  const regTy = (es) => es.some((e) => e.type === 'u' || e.type === 'i') ? (es.find((e) => e.type !== 'f').type) : 'f';
  const asU = (e, ty, n = 4) => (ty === 'u' ? e : `bitcast<${vt('u', n)}>(${e})`);
  if (stage === 'vertex' || strip || makes) {
    // (the numbers of the vertex and the instance: only where the code declares them. A signature may name one the code
    // does not read, and the host moves the vertex buffers of a draw whose shader reads one: docs/spec/shaders.md)
    const declared = new Set(prog.insts.filter((x) => x.opc === 0x60).map((x) => x.w[2]));
    if (joined) ins.push('@builtin(vertex_index) vid: u32');
    // (its vertices read by itself: by the functions _primitive and _inputs, which the host gives, readingVertices)
    if (joined?.makes) {
      ins.push('@builtin(instance_index) iid: u32');
      for (const [r, es] of inRegs) for (const e of es) if (read.has(r)) {
        if (e.sysval === 6) copySys.push(`${V(r)}.${comp(e)} = _id[k];`); else if (e.sysval === 8) copySys.push(`${V(r)}.${comp(e)} = i.iid;`);
        else if (e.sysval === 0) info.inputs.push({ semantic: e.name, index: e.index, location: r, type: e.type }); else throw new Error(`a vertex input of system value ${e.sysval}`);
      }
    } else if (!strip && !makes) for (const [r, es] of inRegs) for (const e of es) {
      if ((e.sysval === 6 || e.sysval === 8) && !declared.has(r)) continue;
      if (joined && e.sysval === 6) { ins.push('@builtin(instance_index) iid: u32'); copySys.push(`${V(r)}.${comp(e)} = iid;`); notes.add('SV_VertexID is the point\'s number, WebGPU\'s instance_index: the host draws with a first instance of 0'); }
      else if (joined && e.sysval === 8) copySys.push(`${V(r)}.${comp(e)} = vid / ${joined.max}u;`);
      else if (e.sysval === 6) { ins.push(`@builtin(vertex_index) vid: u32`); copySys.push(`${V(r)}.${comp(e)} = vid;`); notes.add('SV_VertexID is WebGPU\'s vertex_index: the host draws with a base vertex of 0'); }
      else if (e.sysval === 8) { ins.push(`@builtin(instance_index) iid: u32`); copySys.push(`${V(r)}.${comp(e)} = iid;`); notes.add('SV_InstanceID is WebGPU\'s instance_index: the host draws with a first instance of 0'); }
      else if (e.sysval === 0) {
        if (!ins.some((s) => s.startsWith(`@location(${r}) `))) { ins.push(`@location(${r}) a${r}: ${vt(e.type, 4)}`); copyIn.push(`${V(r)} = ${asU(`a${r}`, e.type)};`); }
        info.inputs.push({ semantic: e.name, index: e.index, location: r });
      } else throw new Error(`a vertex input of system value ${e.sysval}`);
    }
    info.outputs = [];
    const clips = [];
    // (its outputs, each component from the vertex shader's: a register it does not write has none)
    if (passed) for (const [r, cs] of passed.from) copyOut.push(`let e${r} = vec4<u32>(${cs.map((x) => (!x ? '0u' : x.imm !== undefined ? hex(x.imm) : os.includes(x.reg) ? `${O(x.reg)}.${SWZ[x.c]}` : '0u')).join(', ')});`);
    let layer = '';
    if (!joined) for (const [r, es] of passed ? regs(passed.sig) : outRegs) {
      const pos = es.find((e) => e.sysval === 1), O = (r) => (passed ? `e${r}` : saved(arr[2].on ? `oreg[${r}]` : `o${r}`));
      // (invariant: two shaders that work a position out alike give the same bits, as Direct3D promises. A game lays depth
      // down with one and tests for equal depth with the other; Metal's compiler may join a multiply and an add in one only)
      if (pos) { outs.push(`@builtin(position) @invariant pos: vec4<f32>`); copyOut.push(`o.pos = bitcast<vec4<f32>>(${O(r)});`); continue; }
      if (strip) for (const e of es) if (e.sysval !== 0 && e.sysval !== 2 && e.sysval !== 3) throw new Error(`a geometry shader that writes ${e.name}`);
      // a clip distance is a varying too, at its register, which a pixel shader that reads it links to
      for (const e of es) if (e.sysval === 2) for (let c = 0; c < 4; c++) if (e.mask & (1 << c)) clips.push({ index: e.index, at: `${O(r)}.${SWZ[c]}` });
      if (es.some((e) => e.sysval === 3)) notes.add('SV_CullDistance is dropped: WebGPU has no cull distances');
      // (the layer: a varying too, for a pixel shader that reads it, as Direct3D gives it: what was written, in range or not)
      const lay = es.find((e) => e.sysval === 4); if (lay) layer = makes ? '_lead' : `${O(r)}.${comp(lay)}`;
      // (a geometry shader's SV_PrimitiveID: a varying too, which the pixel shader's is read from, primitiveIdFrom)
      const prim = es.find((e) => e.sysval === 7), other = es.find((e) => e.sysval > 7 || e.sysval === 6);
      if (makes && other) throw new Error(`a geometry shader that writes ${other.name}`);
      if (es.some((e) => e.sysval === 5)) notes.add('SV_ViewportArrayIndex is dropped: every triangle goes to the first viewport');
      if (!lay && !prim && !es.some((e) => e.sysval === 0 || e.sysval === 2 || e.sysval === 3)) { notes.add(`output o${r}'s system value ${es[0].sysval} is dropped`); continue; }
      const ty = lay || prim ? 'u' : regTy(es);
      if (prim) info.primitiveId = `${r}:${comp(prim)}`;
      outs.push(`@location(${r}) ${ty === 'f' ? '@interpolate(perspective, center) ' : '@interpolate(flat) '}l${r}: ${vt(ty, 4)}`);
      copyOut.push(`o.l${r} = ${ty === 'u' ? O(r) : `bitcast<${vt(ty, 4)}>(${O(r)})`};`);
      for (const e of es) info.outputs.push({ semantic: e.name, index: e.index, location: r });
    }
    if (clips.length > 8) throw new Error(`${clips.length} clip distances: WebGPU has at most 8`);
    if (clips.length) {
      clips.sort((a, b) => a.index - b.index);   // (stable: by semantic index, then register and component)
      info.clipDistances = clips.length;
      // (each on a line of its own, which withoutClipDistances takes out)
      if (clipDistances) { outs.push(`@builtin(clip_distances) clip: array<f32, ${clips.length}>`); copyOut.push(`o.clip = array<f32, ${clips.length}>(${clips.map((c) => `bitcast<f32>(${c.at})`).join(', ')});`); }
      else notes.add(CLIP_DROPPED);
    }
    if (layer) { info.layer = true; copyOut.push(`${LAYER}${layer})`); }
    if (passed) notes.add('with a geometry shader that passes each triangle on: its outputs are the vertex shader\'s');
    if (joined) { outs.push(...joined.outs); info.outputs = joined.info.outputs; if (joined.info.clipDistances) info.clipDistances = joined.info.clipDistances; if (joined.info.layer) info.layer = true; if (joined.info.primitiveId) info.primitiveId = joined.info.primitiveId; }
    else if (!outs.some((x) => x.startsWith('@builtin(position)'))) { // (WGSL asks for one: Direct3D rasterizes nothing, and this is outside the clip volume)
      outs.unshift('@builtin(position) pos: vec4<f32>'); copyOut.push('o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f);');
      notes.add('a vertex shader without a position (for a geometry or hull shader): nothing it draws is seen');
    }
  } else if (stage === 'pixel') {
    info.varyings = [];
    const modes = { 1: 'flat', 2: 'perspective, center', 3: 'perspective, centroid', 4: 'linear, center', 5: 'linear, centroid', 6: 'perspective, sample', 7: 'linear, sample' };
    for (const [r, es] of inRegs) {
      for (const e of es.filter((e) => e.sysval !== 0)) {
        const c = comp(e);
        if (e.sysval === 1) { ins.push('@builtin(position) pos: vec4<f32>'); copyIn.push(`${V(r)} = bitcast<vec4<u32>>(vec4<f32>(pos.xyz, 1.0f / pos.w));`); }
        else if (e.sysval === 9) { ins.push('@builtin(front_facing) ff: bool'); copySys.push(`${V(r)}.${c} = select(0u, 0xffffffffu, ff);`); }
        else if (e.sysval === 10) { ins.push('@builtin(sample_index) si: u32'); copySys.push(`${V(r)}.${c} = si;`); }
        else if (e.sysval === 7) {
          if (r in decl.psIn) { info.primitiveId = true; copySys.push(`${V(r)}.${c} = 0u;${PRIMITIVE_ID}`); }
          notes.add('SV_PrimitiveID reads 0, but where a geometry shader writes it');
        }
        else if (e.sysval === 5) { copySys.push(`${V(r)}.${c} = 0u;`); notes.add('SV_ViewportArrayIndex reads 0'); }
        else if (e.sysval === 2 || e.sysval === 3 || e.sysval === 4) continue;   // (a clip or cull distance, the target's layer: the vertex shader's varying, below)
        else throw new Error(`a pixel input of system value ${e.sysval}`);
      }
      const user = es.filter((e) => e.sysval === 0 || (e.sysval >= 2 && e.sysval <= 4));
      if (!user.length || !(r in decl.psIn)) continue;
      const ty = user.some((e) => e.sysval === 4) ? 'u' : regTy(user), mode = ty === 'f' ? modes[decl.psIn[r]] || 'perspective, center' : 'flat';
      ins.push(`@location(${r}) @interpolate(${mode}) l${r}: ${vt(ty, 4)}`);
      copyIn.push(`${V(r)} = ${asU(`l${r}`, ty)};`);
      for (const e of user) info.varyings.push({ semantic: e.name, index: e.index, location: r, interpolation: mode });
    }
    if (info.early) { if (!ins.some((x) => x.startsWith('@builtin(position)'))) ins.push('@builtin(position) pos: vec4<f32>'); copyIn.unshift(EARLY); }
    if (usedSpecial.has(35)) { ins.push('@builtin(sample_mask) cov: u32'); copyIn.push('vCoverage = cov;'); }
    info.outputs = [];   // (the targets it writes: a target it has no output for is not written, WebGPU's writeMask 0)
    for (const [r, es] of outRegs) {
      const e = es[0];
      if (e.sysval === 64 || e.sysval === 0) { outs.push(`@location(${r}) t${r}: ${vt(e.type, 4)}`); copyOut.push(`o.t${r} = ${e.type === 'u' ? O(r) : `bitcast<${vt(e.type, 4)}>(${O(r)})`};`); info.outputs.push({ semantic: e.name, index: e.index, location: r }); }
    }
    if (usedSpecial.has(12) || usedSpecial.has(38) || usedSpecial.has(39)) { outs.push('@builtin(frag_depth) depth: f32'); copyOut.push('o.depth = bitcast<f32>(oDepth);'); }
    if (usedSpecial.has(15)) { outs.push('@builtin(sample_mask) mask: u32'); copyOut.push('o.mask = oMask;'); }
  } else {
    const [x, y, z] = info.workgroup;
    const bi = { 32: ['global_invocation_id', 'vec3<u32>', 'vec4<u32>(b32, 0u)'], 33: ['workgroup_id', 'vec3<u32>', 'vec4<u32>(b33, 0u)'], 34: ['local_invocation_id', 'vec3<u32>', 'vec4<u32>(b34, 0u)'], 36: ['local_invocation_index', 'u32', 'b36'] };
    const params = [];
    for (const [k, [n, t, v]] of Object.entries(bi)) if (usedSpecial.has(+k)) { params.push(`@builtin(${n}) b${k}: ${t}`); copyIn.push(`${special[k]} = ${v};`); }
    out.push(`@compute @workgroup_size(${x}, ${y}, ${z})`, `fn main(${params.join(', ')}) {`, ...copyIn.map((s) => '  ' + s), '  run();', '}');
  }
  if (makes) return { text: out.join('\n'), info, outs, copyOut, notes, makes, vertsRead, wide: arr[1].on, reads: usedSpecial };
  if (strip) return { text: out.join('\n'), info, outs, copyOut, notes, max: strip, inputs: [...inRegs.keys()].map((r) => [r, V(r)]) };
  if (joined) {
    const all = info.resources = [...info.resources, ...joined.resources];
    joinedFits([...out, joined.text].join('\n'), all, joined.resources);
    for (const n of joined.notes) notes.add(n);
    out.push(joined.text);
    const given = new Set(os);
    if (joined.makes) { mainOfTriangles(joined, given); if (notes.size) info.notes = [...notes]; return { wgsl: out.join('\n') + '\n', info }; }
    info.points = joined.max;
    notes.add(`with a geometry shader: a strip of at most ${joined.max} vertices for each point, one call for each of them`);
    copyOut.push('if (g__emitted == 0u) { o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f); return o; }   // (no vertex: outside the clip volume)', ...joined.copyOut.map(joined.named));
    joined.run = [`g__want = i.vid % ${joined.max}u;`, ...joined.inputs.filter(([r]) => given.has(r)).map(([r, v]) => `${joined.named(v)} = ${O(r)};`), 'g_run();'];
  }
  // the entry point of a vertex shader with a geometry shader that makes triangles
  function mainOfTriangles(g, given) {
    const { vertices, triangles, instances, calls } = g.makes;
    info.primitives = { vertices, calls };
    notes.add(`with a geometry shader: at most ${triangles * instances} triangles of each primitive, ${calls} calls for them, and in each the vertex shader ${g.vertsRead.size === 1 ? 'once' : `${g.vertsRead.size} times`}`);
    out.push(...noVertices(vertices),
      'struct VsIn {', ...ins.map((x) => `  ${x},`), '}', 'struct VsOut {', ...outs.map((x) => `  ${x},`), '}', '@vertex', 'fn main(i: VsIn) -> VsOut {', '  var o: VsOut;', '  o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f);   // (no triangle: outside the clip volume)', DRAWN, `  if (!_primitive(i.vid / ${calls}u)) { return o; }`);
    for (const [k, regs] of [...g.vertsRead].sort((a, b) => a[0] - b[0])) {
      if (info.inputs.length) out.push(`  _inputs(_id[${k}], i.iid);`);
      out.push(...copySys.map((x) => `  ${x.replace('_id[k]', `_id[${k}]`)}`), '  run();');
      for (const r of [...regs].sort((a, b) => a - b)) if (given.has(r)) out.push(`  ${g.wide ? `g_vin[${k}][${r}]` : `g_v${k}_${r}`} = ${O(r)};`);
    }
    out.push(`  let call = i.vid % ${calls}u;`);
    if (g.reads.has(11)) out.push('  g_vPrim = _prim;');
    if (g.reads.has(37)) out.push(`  g_vGSInstanceID = call / ${3 * triangles}u;`);
    out.push(...cornerOf(g.makes));
    out.push('  g_run();', '  if (!g__whole) { return o; }', ...g.copyOut.map((x) => `  ${g.named(x)}`), '  return o;', '}');
    if (clipDistances && info.clipDistances) out.splice(1, 0, 'enable clip_distances;');
  }
  if (stage !== 'compute') {
    const io = stage === 'vertex' ? ['VsIn', 'VsOut', '@vertex'] : ['PsIn', 'PsOut', '@fragment'];
    if (ins.length) out.push(`struct ${io[0]} {`, ...ins.map((s) => `  ${s},`), '}');
    if (outs.length) out.push(`struct ${io[1]} {`, ...outs.map((s) => `  ${s},`), '}');
    out.push(io[2], `fn main(${ins.length ? `i: ${io[0]}` : ''})${outs.length ? ` -> ${io[1]}` : ''} {`);
    out.push(...[...copyIn, ...copySys].map((s) => '  ' + s.replace(/\b(a\d+|l\d+|vid|iid|pos|ff|si|cov)\b/g, 'i.$1')));
    out.push('  run();', ...(joined?.run ?? []).map((s) => '  ' + s));
    if (outs.length) out.push(`  var o: ${io[1]};`, ...copyOut.map((s) => '  ' + s), '  return o;');
    out.push('}');
  }
  if (stage === 'vertex' && clipDistances && info.clipDistances) out.splice(1, 0, 'enable clip_distances;');
  if (notes.size) info.notes = [...notes];
  return { wgsl: out.join('\n') + '\n', info };
}

// [earlydepthstencil]: the depth and stencil tests before the shader, so that a fragment behind what is drawn writes
// nothing. WGSL has no such attribute, and a shader that writes a buffer is tested after it. The translation marks the
// place (a comment: without a depth to test it is as it was); earlyDepth() puts the depth test there, against the
// pass's own depth, bound read-only (docs/spec/shaders.md#the-tests-before-the-shader). cmp: WebGPU's name of the
// pipeline's comparison, or `<comparison>:<near>:<far>`: a triangle that is not clipped at the near and far planes is
// tested with its depth held between the viewport's (0 and 1 when they are not given)
export const EARLY = '// (the depth test comes first)';
const OP = { less: '<', 'less-equal': '<=', greater: '>', 'greater-equal': '>=', equal: '==', 'not-equal': '!=' };
export const EARLY_DEPTH = { group: 1, binding: 499 };   // (past Direct3D 11's registers, under a stage's own, backend.js)
export function earlyDepth(wgsl, test) {
  const [cmp, near = 0, far = 1] = test.split(':');
  return wgsl.replace(EARLY, `if (!(${cmp === 'never' ? 'false' : `clamp(i.pos.z, f32(${near}), f32(${far})) ${OP[cmp]} textureLoad(early_depth, vec2<i32>(i.pos.xy), 0)`})) { discard; }`)
    + `\n@group(${EARLY_DEPTH.group}) @binding(${EARLY_DEPTH.binding}) var early_depth: texture_depth_2d;\n`;
}

// The layer of the target a vertex shader chooses (SV_RenderTargetArrayIndex; docs/spec/shaders.md#a-layer-of-the-target).
// WebGPU draws into one layer a pass. The translation marks the place (a comment: without the host's part every layer's
// triangles go where the pass draws); layered() puts there what moves a vertex of another layer out of the clip volume.
// The host gives a vertex input at `location`: the pass's layer, and how many the view has (Direct3D draws a layer out of
// range into the first)
export const LAYER = '// (the layer: ';
// (and of a triangle that goes to each of the first n: the pass's own. Only drawn a layer a pass)
export const LAYER_EACH = '// (the layer: each of the first ';
const EACH_AT = /^  \/\/ \(the layer: each of the first (\d+)\)$/m;
const LAYER_AT = /^  \/\/ \(the layer: (\S+)\)$/m;
const layerInput = (code, location) => withInput(code, `  @location(${location}) layer: vec2<u32>,`);
const withInput = (code, input) => {
  if (/^struct VsIn \{$/m.test(code)) return code.replace(/^struct VsIn \{$/m, `struct VsIn {\n${input}`);
  return code.replace(/^struct VsOut \{$/m, `struct VsIn {\n${input}\n}\nstruct VsOut {`).replace(/^fn main\(\) -> VsOut/m, 'fn main(i: VsIn) -> VsOut');
};
// several: { layers, slot }, a pass that has so many layers, from the one the input says, each with attachments of its own:
// the output at location `slot` tells severalLayers' pixel shader which of them the triangle goes to
export function layered(wgsl, location, several = null) {
  const out = '{ o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f); }', each = EACH_AT.exec(wgsl);
  if (each) return several ? null : layerInput(wgsl.replace(EACH_AT, `  layer = i.layer.x;\n  if (layer >= ${each[1]}u) ${out}`), location);
  const code = layerInput(wgsl.replace(LAYER_AT, (x, l) => (several ? `  o.slot = select(0u, ${l}, ${l} < i.layer.y) - i.layer.x;\n  if (o.slot >= ${several.layers}u) ${out}` : `  if (${l} != i.layer.x && (${l} < i.layer.y || i.layer.x != 0u)) ${out}`)), location);
  return several ? code.replace(/^struct VsOut \{$/m, `struct VsOut {\n  @location(${several.slot}) @interpolate(flat) slot: u32,`) : code;
}
// The same vertex shader for a pass that draws into many layers at once (WebGPU has none; the native host's multiview): it
// runs once for each. The input at `location` is as layered()'s, with the first of the pass's layers. null: a shader this cannot be done to
export function allLayers(wgsl, location) {
  const out = '{ o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f); }', each = EACH_AT.exec(wgsl), input = '  @builtin(view_index) view: u32,'; if (!each && !LAYER_AT.test(wgsl)) return null;
  const code = each ? wgsl.replace(EACH_AT, `  layer = i.layer.x + i.view;\n  if (layer >= ${each[1]}u) ${out}`) : wgsl.replace(LAYER_AT, (x, l) => `  if (${l} != i.layer.x + i.view && (${l} < i.layer.y || i.layer.x + i.view != 0u)) ${out}`);
  return withInput(layerInput(code, location), input);
}
// A pixel shader for such a pass (docs/spec/shaders.md#a-layer-of-the-target): the outputs of the k-th layer are `targets`
// locations after those of the one before it. The layer the triangle goes to gets what the shader gives, the others
// zeros, which the pipeline's blending adds. null: a shader this cannot be done to
export function severalLayers(wgsl, { layers, slot, targets }) {
  const own = Array.from((/^struct PsOut \{\n([^}]*)\}/m.exec(wgsl)?.[1] ?? '').matchAll(/^  @location\((\d+)\) t\d+: (\S+),$/gm), (m) => [+m[1], m[2]]);
  if (!own.length || own.some(([at, type]) => at >= targets || type !== 'vec4<f32>') || !/^  return o;$/m.test(wgsl)) return null;
  const others = Array.from({ length: layers - 1 }, (_, k) => (k + 1) * targets), input = `  @location(${slot}) @interpolate(flat) slot: u32,\n`;
  const code = wgsl.replace(/^struct PsOut \{\n/m, (x) => x + others.flatMap((d) => own.map(([at, type]) => `  @location(${at + d}) t${at + d}: ${type},\n`)).join(''))
    .replace(/^  return o;$/m, (x) => [...others.flatMap((d, k) => own.map(([at]) => `  o.t${at + d} = select(vec4<f32>(), o.t${at}, i.slot == ${k + 1}u);`)), ...own.map(([at]) => `  o.t${at} = select(vec4<f32>(), o.t${at}, i.slot == 0u);`), x].join('\n'));
  if (/^struct PsIn \{$/m.test(code)) return code.replace(/^struct PsIn \{\n/m, (x) => x + input);
  return code.replace(/^@fragment$/m, () => `struct PsIn {\n${input}}\n@fragment`).replace(/^fn main\(\)/m, 'fn main(i: PsIn)');
}

// The same vertex shader for one pass over a strip of all the layers, one under the other (docs/spec/shaders.md
// #a-layer-of-the-target, Depth alone). The k-th begins at row k * pitchOf(its height) + ROOM. An even row, so that the 2x2
// pixels a derivative is taken of are the layer's own. A triangle is cut ROOM rows outside of its layer: one that ends at
// the layer's edge is not cut at all, and a cut that is a little off reaches no other layer (SwiftShader's are, for
// triangles far larger than the layer). The edges of one that is cut may be a pixel off. The input is the layer's height
// and how many there are. slot: the output that gives a pixel shader the layer's first row (inItsRow), null: none.
// Returned: null for one with more than 6 clip distances of its own, as WebGPU has 8
export const ROOM = 8, pitchOf = (height) => (height + 2 * ROOM + 1) & ~1;
export function overStrip(wgsl, location, slot = null) {
  const own = /^  o\.clip = array<f32, (\d+)>\((.*)\);\n/m.exec(wgsl), n = own ? +own[1] : 0; if (n > 6 || !LAYER_AT.test(wgsl)) return null;
  const clip = `  @builtin(clip_distances) clip: array<f32, ${n + 2}>,\n`, down = slot === null ? '' : `  @location(${slot}) @interpolate(flat) down: f32,\n`;
  const code = layerInput(wgsl.replace(own?.[0] ?? '', '').replace(LAYER_AT, (x, l) => `  {
    let row = select(0u, ${l}, ${l} < i.layer.y); let h = f32(i.layer.x); let pitch = (i.layer.x + ${2 * ROOM + 1}u) & 0xfffffffeu;
    let rows = f32(pitch * i.layer.y); let top = f32(row * pitch + ${ROOM}u); let edge = (1.0f + ${2 * ROOM}.0f / h) * o.pos.w;
    o.clip = array<f32, ${n + 2}>(${own ? `${own[2]}, ` : ''}edge - o.pos.y, edge + o.pos.y);${down && '\n    o.down = top;'}
    o.pos.y = h / rows * o.pos.y + (1.0f - (2.0f * top + h) / rows) * o.pos.w;
  }`), location).replace(/^  @builtin\(clip_distances\) clip: [^\n]*\n/m, '').replace(/^struct VsOut \{\n/m, (x) => x + clip + down);
  return n ? code : `enable clip_distances;\n${code}`;
}
// ... and its pixel shader, whose position is the layer's, not the strip's. null: one that reads no position stays as it is
export function inItsRow(wgsl, slot) {
  if (!/\bi\.pos\b/.test(wgsl)) return null;
  return wgsl.replace(/^struct PsIn \{\n/m, (x) => `${x}  @location(${slot}) @interpolate(flat) down: f32,\n`).replace(/^fn main\(i: PsIn\)(.*)\n/m, 'fn main(given: PsIn)$1\n  var i = given; i.pos.y -= i.down;\n');
}

// SV_PrimitiveID in a pixel shader (docs/spec/shaders.md#the-number-of-a-primitive): Direct3D takes it from the geometry
// shader, where there is one, and else counts, which WebGPU does not: 0. The translation marks the place; primitiveIdFrom()
// puts there the output of the vertex shader joined to a geometry shader that writes it. from: that one's info.primitiveId,
// "<location>:<component>". The whole location is of u32 there, and is read so
export const PRIMITIVE_ID = '   // (SV_PrimitiveID)';
export function primitiveIdFrom(wgsl, from) {
  const [at, c] = from.split(':'), input = `  @location(${at}) @interpolate(flat) l${at}: vec4<u32>,\n`, own = new RegExp(`^  @location\\(${at}\\) @interpolate\\([^)]*\\) l${at}: [^\\n]*\\n`, 'm');
  let code = wgsl.replace(new RegExp(`^(  \\S+ = )(?:bitcast<vec4<u32>>\\()?i\\.l${at}\\)?;$`, 'm'), (x, to) => `${to}i.l${at};`)
    .replace(new RegExp(`= 0u;${PRIMITIVE_ID.replace(/[()]/g, '\\$&')}`), () => `= i.l${at}.${c};`);
  if (own.test(code)) return code.replace(own, () => input);
  if (/^struct PsIn \{$/m.test(code)) return code.replace(/^struct PsIn \{\n/m, (x) => x + input);
  return code.replace(/^@fragment$/m, () => `struct PsIn {\n${input}}\n@fragment`).replace(/^fn main\(\)/m, 'fn main(i: PsIn)');
}

// A vertex shader joined to a geometry shader that makes triangles reads its vertices itself (docs/spec/shaders.md
// #a-geometry-shader-that-makes-triangles): readingVertices() puts in the two functions that do, for a draw's kind of primitives,
// width of indices and layout of vertices. how: "<topology><h, w or nothing>", h for indices of 16 bits, w of 32, then
// for each input ",<location>:<slot>:<offset>:<DXGI format>:<stride>:<v, or the instances an element is for>".
// Returned: {code, slots}. The n-th of `slots`, the app's slots that are read, is at FETCH + n of group 1, and the
// indices at FETCH + 16, each from a multiple of 256 bytes. Two vertex inputs, `draw` and `rem`, the same for all of a
// draw, say where in them it begins: the first index, the base vertex (without indices the first one) and the first
// instance; and the bytes from each buffer's start to its slot's, a byte a slot. null: a slot too many
export const FETCH = 460;
export const DRAWN = '  // (the draw)';
export function readingVertices(wgsl, inputs, how) {
  const [first, ...elements] = how.split(','), topology = parseInt(first, 10), wide = first.endsWith('w'), indexed = wide || first.endsWith('h');
  const slots = [], heads = [], fns = [], reads = [], array = /^var<private> vreg:/m.test(wgsl);
  for (const e of elements) {
    const [location, slot, offset, dxgi, stride, rate] = e.split(':'), format = TYPED[dxgi] ? dxgi : 2, cls = inputs.find((x) => x.location === +location).type;
    let n = slots.indexOf(+slot); if (n < 0) { n = slots.push(+slot) - 1; heads.push(`@group(1) @binding(${FETCH + n}) var<storage, read> vb${n}: array<u32>;`); }
    const bits = bitsOf(format), n4 = Math.max(1, bits / 32), words = Array.from({ length: n4 }, (_, j) => j), vb = (j) => `vb${n}[w${j ? ` + ${j}u` : ''}]`;
    // (an element may begin at any byte. One that is no multiple of 4 has its words from two of the buffer's each)
    const split = bits < 32 ? `${vb(0)} >> s; ${bits > 8 ? `if (s > ${32 - bits}u) { e0 |= ${vb(1)} << (32u - s); } ` : ''}` : `${vb(0)}; ${words.slice(1).map((j) => `var e${j} = ${vb(j)}; `).join('')}if (s != 0u) { ${words.map((j) => `e${j} = (e${j} >> s) | (${j + 1 < n4 ? `e${j + 1}` : vb(n4)} << (32u - s)); `).join('')}} `;
    fns.push(`fn _element${location}(at: u32) -> vec4<u32> { let w = at >> 2u; let s = (at & 3u) * 8u; let ok = ((at + ${bits / 8 - 1}u) >> 2u) < arrayLength(&vb${n}); var e0 = ${split}return ${elementOf(format, cls, (j) => `e${j}`)}; }`);
    const k = rate === 'v' ? 'vertex' : rate === '0' ? '_draw.z' : rate === '1' ? '_draw.z + instance' : `_draw.z + instance / ${rate}u`;
    // (an element so far on that its last byte's place is past 32 bits is past any buffer's end)
    reads.push(`  ${array ? `vreg[${location}]` : `v${location}`} = _element${location}(${+stride ? `select(0xfffffff0u, (${k}) * ${stride}u + ((_rem[${n >> 2}] >> ${8 * (n & 3)}u) & 0xffu) + ${offset}u, (${k}) < ${Math.floor((2 ** 32 - 272 - offset) / stride)}u)` : `((_rem[${n >> 2}] >> ${8 * (n & 3)}u) & 0xffu) + ${offset}u`});`);
  }
  if (slots.length > 16) return null;
  if (indexed) {
    heads.push(`@group(1) @binding(${FETCH + 16}) var<storage, read> ib: array<u32>;`);
    fns.push(wide ? 'fn _index(n: u32) -> u32 { let k = n + _draw.x; return select(0u, ib[k], k < arrayLength(&ib)); }' : 'fn _index(n: u32) -> u32 { let k = n + _draw.x; return select(0u, (ib[k >> 1u] >> ((k & 1u) * 16u)) & 0xffffu, (k >> 1u) < arrayLength(&ib)); }');
  }
  const at = (k) => (indexed ? `_index(${k})` : k), n = { 1: 1, 2: 2, 3: 2, 4: 3, 5: 3 }[topology], strip = topology === 3 || topology === 5, body = ['  _prim = p;'];
  if (!strip) body.push(`  _id = array<u32, 3>(${[0, 1, 2].map((k) => (k < n ? at(n === 1 ? 'p' : `p * ${n}u + ${k}u`) : '0u')).join(', ')});`);
  else {
    // (an index of all ones ends a strip: a primitive it is one of is none, and the strip after it begins anew, so where
    // it began, and how many primitives there were before, is found from the draw's first index on)
    if (indexed) body.push(`  let cut = ${wide ? '0xffffffffu' : '0xffffu'}; var start = 0u; var before = 0u;`, `  for (var k = 0u; k < p; k++) { if (_index(k) == cut) { if (k >= start + ${n}u) { before += k - start - ${n - 1}u; } start = k + 1u; } }`);
    body.push(`  let odd = ${n === 3 ? `(p${indexed ? ' - start' : ''}) & 1u` : '0u'};`, `  _id = array<u32, 3>(${at('p')}, ${at('p + 1u + odd')}, ${n === 3 ? at('p + 2u - odd') : '0u'});`);
    if (indexed) body.push(`  if (${Array.from({ length: n }, (_, k) => `_id[${k}] == cut`).join(' || ')}) { return false; }`, '  _prim = before + p - start;');
  }
  const put = (code, a, b) => code.replace(a, () => b);
  let code = put(wgsl, /^fn _primitive\([^]*?^}\n/m, `var<private> _draw: vec4<u32>;\nvar<private> _rem: vec4<u32>;\n${heads.join('\n')}\n${fns.join('\n')}\nfn _primitive(p: u32) -> bool {\n${body.join('\n')}\n  return true;\n}\n`);
  code = put(code, /^fn _inputs\([^]*?^}\n/m, `fn _inputs(id: u32, instance: u32) {\n  let vertex = id + _draw.y;\n${reads.join('\n')}\n}\n`);
  code = put(code, /^struct VsIn \{$/m, 'struct VsIn {\n  @location(0) draw: vec4<u32>,\n  @location(1) rem: vec4<u32>,');
  return { code: put(code, DRAWN, '  _draw = i.draw; _rem = i.rem;'), slots };
}

// The WGSL of a vertex shader that writes clip distances, without them (for a device without 'clip-distances'): the
// three lines translate() wrote for them go, and Direct3D's clipping with them
const CLIP_DROPPED = 'SV_ClipDistance is dropped: the device has no clip-distances';
export function withoutClipDistances(wgsl) {
  return wgsl.replace(/^enable clip_distances;\n/m, '').replace(/^  @builtin\(clip_distances\) clip: [^\n]*\n/m, '').replace(/^  o\.clip = [^\n]*\n/m, '');
}

// a container translate() takes: DXBC with an SHDR or SHEX chunk (not DXIL, which is translated ahead of time)
export function isDxbc(b) {
  if (!b || b.length < 32 || b[0] !== 0x44 || b[1] !== 0x58 || b[2] !== 0x42 || b[3] !== 0x43) return false;
  try { const c = chunks(b); return !!(c.SHEX || c.SHDR) && !c.DXIL; } catch { return false; }
}
