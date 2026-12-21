// SPDX-License-Identifier: GPL-2.0-or-later
// dxbc-ref.mjs: a reference interpreter of Direct3D's shader bytecode (DXBC, shader models 4.0 to 5.0; vertex, pixel
// and compute shaders), written from Microsoft's documentation of the instructions (the Direct3D 11.3 functional specification's
// rules: NaN in min and max, ftoi's ends, saturate of NaN, rsq and log of 0 and of negatives, udiv by 0, out of range
// constant buffer reads as 0) and sharing no code with the translator (web/gpu/dxbc2wgsl.js), so that the two can be
// compared: tools/dxbc-wgsl/diff-page.mjs runs a shader's WGSL on a GPU and this on the same inputs.
//   import { load, run } from './dxbc-ref.mjs'; const prog = load(bytes); const out = run(prog, setup);
// Plain JavaScript with no Node module, so that a page runs it too. Not a renderer: textures are sampled with nearest
// filtering only, and an implicit level of detail only on textures of one level (the check makes its textures so; lod is
// computed on textures of any number of levels).
//
// Every 32-bit component carries its bits, an error bound and flags. The bound is how far any implementation that
// keeps Direct3D's and WGSL's precision rules may be from the exact result (a float operation adds its own error to
// what its inputs carry: half a unit in the last place for add, mul and mad, 2.5 for div, 2 for rsq, WGSL's rules for
// exp2, log2, sin and cos); a GPU's result must be within twice the bound of ours. A result that depends on which side
// of a boundary an inexact value falls (a comparison of two values closer than their errors, floor or ftoi near an
// integer, a texel near the edge of its neighbour) is UNKNOWN and not compared, and so is a lane whose flow took such
// a branch. The other flags name what happened on the way to a value (a NaN, a division by zero, a read out of
// bounds), so that a difference can be told by its cause.
export const UNKNOWN = 1;
export const EVENTS = {
  2: 'nan', 4: 'inf', 8: 'denormal', 16: 'div0', 32: 'rsq/sqrt/log of 0 or less', 64: 'min/max of NaN', 128: 'saturate of NaN',
  256: 'ftoi/ftou out of range', 512: 'constant buffer out of range', 1024: 'ld out of range', 2048: 'sin/cos past pi',
  4096: 'resinfo of a level out of range', 8192: 'array index out of range', 16384: 'register index out of range',
  32768: 'a value near the float range',
};
const NAN = 2, INF = 4, DEN = 8, DIV0 = 16, RSQ = 32, MMNAN = 64, SATNAN = 128, FTOI = 256, CBOOB = 512, LDOOB = 1024, SINR = 2048, RESOOB = 4096, ARR = 8192, IDX = 16384, HUGE = 32768;
const ST = ['pixel', 'vertex', 'geometry', 'hull', 'domain', 'compute'];

// ---- floats ----
const fb = new Float32Array(1), ub = new Uint32Array(fb.buffer);
const asF = (u) => { ub[0] = u; return fb[0]; };
const asU = (f) => { fb[0] = f; return ub[0]; };
const fr = Math.fround;
const POW = new Float64Array(256); for (let e = 0; e < 256; e++) POW[e] = Math.pow(2, e - 150);
// a unit in the last place of a float32 (of a denormal: the smallest one)
const ulp = (x) => { const e = (asU(x) >>> 23) & 0xff; return e === 0 ? POW[1] : e === 255 ? 0 : POW[e]; };
const MINN = 1.1754943508222875e-38;
const isDen = (x) => x !== 0 && Math.abs(x) < MINN;
// a float32 result's flags: NaN, an infinity, a denormal
// (a value from 2^96 up: a GPU that fuses or reorders float operations, as Direct3D's drivers may, can overflow there
// where the instructions in their order do not; measured on Metal, (0 * x) * 3e38 as 0 * (x * 3e38))
const fflags = (x) => (x !== x ? NAN : x === Infinity || x === -Infinity ? INF : isDen(x) ? DEN : Math.abs(x) >= 2 ** 96 ? HUGE : 0);

// ---- the container ----
function chunks(b) {
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
  if (b.length < 32 || dv.getUint32(0, true) !== 0x43425844) throw new Error('not a DXBC container');
  const out = {};
  for (let i = 0, n = dv.getUint32(28, true); i < n; i++) {
    const o = dv.getUint32(32 + 4 * i, true), tag = String.fromCharCode(b[o], b[o + 1], b[o + 2], b[o + 3]);
    out[tag] = b.subarray(o + 8, o + 8 + dv.getUint32(o + 4, true));
  }
  return out;
}
function sig(c, size) {
  if (!c) return [];
  const dv = new DataView(c.buffer, c.byteOffset, c.byteLength), out = [], name = (o) => { let s = ''; while (c[o]) s += String.fromCharCode(c[o++]); return s; };
  for (let i = 0, n = dv.getUint32(0, true), off = dv.getUint32(4, true); i < n; i++) {
    const o = off + i * size + (size > 24 ? 4 : 0);
    out.push({ name: name(dv.getUint32(o, true)), index: dv.getUint32(o + 4, true), sysval: dv.getUint32(o + 8, true), type: dv.getUint32(o + 12, true), register: dv.getUint32(o + 16, true), mask: c[o + 20] });
  }
  return out;
}

// ---- the tokens ----
function opnd(w, p) {
  const t = w[p++], n = t & 3, o = { type: (t >>> 12) & 0xff, n: n === 2 ? 4 : n === 1 ? 1 : 0, mask: 15, swz: [0, 1, 2, 3], mod: 0, idx: [] };
  if (o.n === 4) {
    const sel = (t >>> 2) & 3;
    if (sel === 0) o.mask = (t >>> 4) & 15;
    else if (sel === 1) o.swz = [(t >>> 4) & 3, (t >>> 6) & 3, (t >>> 8) & 3, (t >>> 10) & 3];
    else { const c = (t >>> 4) & 3; o.swz = [c, c, c, c]; }
  }
  for (let ext = t >>> 31; ext;) { const e = w[p++]; if ((e & 63) === 1) o.mod = (e >>> 6) & 255; ext = e >>> 31; }
  if (o.type === 4) { o.imm = Array.from(w.subarray(p, p + o.n)); return [o, p + o.n]; }
  if (o.type === 5) throw new Error('64-bit immediates are not run');
  for (let d = 0, dims = (t >>> 20) & 3; d < dims; d++) {
    const rep = (t >>> (22 + 3 * d)) & 7, ix = { imm: 0, rel: null };
    if (rep === 0 || rep === 3) ix.imm = w[p++];
    else if (rep === 1 || rep === 4) { ix.imm = w[p + 1]; p += 2; }
    if (rep >= 2) [ix.rel, p] = opnd(w, p);
    o.idx.push(ix);
  }
  return [o, p];
}
const DCL = new Set([0x58, 0x59, 0x5a, 0x5b, 0x5f, 0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x35, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f, 0xa0, 0xa1, 0xa2]);

export function load(bytes) {
  const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes), c = chunks(b), code = c.SHDR || c.SHEX;
  if (!code) throw new Error('no SHDR or SHEX chunk');
  const w = new Uint32Array(code.buffer.slice(code.byteOffset, code.byteOffset + (code.byteLength & ~3)));
  const p = { stage: ST[w[0] >>> 16], major: (w[0] >>> 4) & 15, minor: w[0] & 15, isg: sig(c.ISGN || c.ISG1, c.ISGN ? 24 : 32), osg: sig(c.OSGN || c.OSG1 || c.OSG5, c.OSGN ? 24 : c.OSG5 ? 28 : 32),
    insts: [], temps: 0, x: {}, cb: {}, tex: {}, samp: {}, srv: {}, uav: {}, g: {}, group: [1, 1, 1], icb: null, psIn: {}, uses: { cb: {}, v: {} }, deriv: false, implicit: new Set(), explicit: new Set(), loads: new Set(), maxIn: -1, maxOut: -1 };
  if (!['vertex', 'pixel', 'compute'].includes(p.stage)) throw new Error(`a ${p.stage} shader: the reference runs vertex, pixel and compute shaders`);
  const end = Math.min(w[1], w.length);
  for (let at = 2; at < end;) {
    const t = w[at], op = t & 0x7ff, len = op === 0x35 ? w[at + 1] : (t >>> 24) & 0x7f;
    if (!len) throw new Error(`an instruction of no length at word ${at}`);
    const ins = { op, t, ops: [], ext: [], sat: !!(t & 0x2000), nz: !!(t & 0x40000) };
    let q = at + 1;
    if (op === 0x35) { if (((t >>> 11) & 0xfffff) === 3) p.icb = w.slice(at + 2, at + len); at += len; continue; }
    for (let ext = t >>> 31; ext;) { const e = w[q++]; ins.ext.push(e); ext = e >>> 31; }
    if (DCL.has(op)) {
      switch (op) {
        case 0x68: p.temps = w[q]; break;
        case 0x69: p.x[w[q]] = w[q + 1]; break;
        case 0x6a: break;
        case 0x59: { const [o] = opnd(w, q); p.cb[o.idx[0].imm] = o.idx[1].imm; break; }
        case 0x5a: { const [o] = opnd(w, q); p.samp[o.idx[0].imm] = { cmp: ((t >>> 11) & 15) === 1 }; break; }
        case 0x58: { const [o, q2] = opnd(w, q); p.tex[o.idx[0].imm] = { dim: (t >>> 11) & 31, ret: [null, 'unorm', 'snorm', 'sint', 'uint', 'float'][w[q2] & 15] || 'float', samples: (t >>> 16) & 127 }; break; }
        case 0x9b: p.group = [w[q], w[q + 1], w[q + 2]]; break;
        case 0x9c: { const [o] = opnd(w, q); p.uav[o.idx[0].imm] = { dim: (t >>> 11) & 31 }; break; }
        case 0x9d: { const [o] = opnd(w, q); p.uav[o.idx[0].imm] = { raw: true }; break; }
        case 0x9e: { const [o, q2] = opnd(w, q); p.uav[o.idx[0].imm] = { stride: w[q2] }; break; }
        case 0x9f: { const [o, q2] = opnd(w, q); p.g[o.idx[0].imm] = { words: w[q2] >>> 2 }; break; }
        case 0xa0: { const [o, q2] = opnd(w, q); p.g[o.idx[0].imm] = { stride: w[q2], words: (w[q2] >>> 2) * w[q2 + 1] }; break; }
        case 0xa1: { const [o] = opnd(w, q); p.srv[o.idx[0].imm] = { raw: true }; break; }
        case 0xa2: { const [o, q2] = opnd(w, q); p.srv[o.idx[0].imm] = { stride: w[q2] }; break; }
        case 0x5b: break;   // (an index range: any register of the file may be addressed here)
        default: { // inputs and outputs: the register, and for a pixel shader's inputs the interpolation
          const [o] = opnd(w, q); if (!o.idx.length) break;   // (vThreadID, oDepth: no register)
          const r = o.idx[o.idx.length - 1].imm;
          if (o.type === 1) p.maxIn = Math.max(p.maxIn, r);
          if (o.type === 2) p.maxOut = Math.max(p.maxOut, r);
          if (op >= 0x62 && op <= 0x64 && o.type === 1) p.psIn[r] = (t >>> 11) & 15;
        }
      }
      at += len; continue;
    }
    while (q < at + len) { let o; [o, q] = opnd(w, q); ins.ops.push(o); }
    p.insts.push(ins);
    at += len;
  }
  for (const e of p.isg) if (e.register !== 0xffffffff) p.maxIn = Math.max(p.maxIn, e.register);
  for (const e of p.osg) if (e.register !== 0xffffffff) p.maxOut = Math.max(p.maxOut, e.register);
  // flow: where each if, else, loop and switch ends
  const st = [];
  let loops = 0;
  p.insts.forEach((ins, i) => {
    const op = ins.op;
    if (op === 0x1f || op === 0x30 || op === 0x4c) st.push(i);
    else if (op === 0x12) p.insts[st[st.length - 1]].else = i;
    else if (op === 0x15 || op === 0x16 || op === 0x17) { const s = st.pop(); p.insts[s].end = i; ins.start = s; }
    if (op === 0x30) loops++; else if (op === 0x16) loops--;
    else if (op === 0x06 || op === 0x0a) (p.insts[st[st.length - 1]].cases ??= []).push(i);
    if ([0x0b, 0x0c, 0x7a, 0x7b, 0x7c, 0x7d, 0x6c].includes(op)) p.deriv = true;
    if ([0x45, 0x46, 0x4a, 0x49].includes(op)) p.implicit.add(ins.ops[2].idx[0].imm);
    if ([0x48, 0x47].includes(op)) p.explicit.add(ins.ops[2].idx[0].imm);
    if (op === 0x2d || op === 0x2e || op === 0x3d) p.loads.add(ins.ops[2].idx[0].imm);
    // how constant buffers and inputs are read: as floats or integers (what the inputs to make should look like)
    const ty = TYPES[op];
    if (ty) ins.ops.forEach((o, k) => {
      if (k < ty.d) return;
      const tk = ty.s[Math.min(k - ty.d, ty.s.length - 1)];
      for (const ix of o.idx) if (ix.rel) use(p, ix.rel, 'i');
      use(p, o, tk);
      // (an integer compared in a loop may be its count: 'l', kept small, so that no loop runs for minutes on a GPU)
      if (loops && [0x20, 0x21, 0x22, 0x27, 0x4f, 0x50].includes(op)) use(p, o, 'l');
    });
  });
  return p;
}
function use(p, o, ty) {
  if (o.type !== 8 && o.type !== 1) return;
  const into = o.type === 8 ? (p.uses.cb[o.idx[0].imm] ??= {}) : p.uses.v, el = o.type === 8 ? (o.idx[1].rel ? '*' : o.idx[1].imm) : o.idx[0].imm;
  const cs = into[el] ??= ['', '', '', ''];
  for (let c = 0; c < 4; c++) if (o.n === 1 ? c === 0 : true) { const s = o.swz[c]; if (!cs[s].includes(ty)) cs[s] += ty; }
}
// the types an instruction reads its sources as (d: how many destinations; s: each source's, the last repeated)
const T = (d, s) => ({ d, s });
const TYPES = {
  0x00: T(1, 'f'), 0x01: T(1, 'u'), 0x03: T(0, 'u'), 0x08: T(0, 'u'), 0x0b: T(1, 'f'), 0x0c: T(1, 'f'), 0x0d: T(0, 'u'), 0x0e: T(1, 'f'), 0x0f: T(1, 'f'), 0x10: T(1, 'f'), 0x11: T(1, 'f'),
  0x18: T(1, 'f'), 0x19: T(1, 'f'), 0x1a: T(1, 'f'), 0x1b: T(1, 'f'), 0x1c: T(1, 'f'), 0x1d: T(1, 'f'), 0x1e: T(1, 'i'), 0x1f: T(0, 'u'), 0x20: T(1, 'i'), 0x21: T(1, 'i'), 0x22: T(1, 'i'),
  0x23: T(1, 'i'), 0x24: T(1, 'i'), 0x25: T(1, 'i'), 0x26: T(2, 'i'), 0x27: T(1, 'i'), 0x28: T(1, 'i'), 0x29: T(1, 'iu'), 0x2a: T(1, 'iu'), 0x2b: T(1, 'i'), 0x2d: T(1, 'i'), 0x2e: T(1, 'i'), 0x2f: T(1, 'f'),
  0x31: T(1, 'f'), 0x32: T(1, 'f'), 0x33: T(1, 'f'), 0x34: T(1, 'f'), 0x36: T(1, 'f'), 0x37: T(1, 'uf'), 0x38: T(1, 'f'), 0x39: T(1, 'f'), 0x3b: T(1, 'u'), 0x3c: T(1, 'u'), 0x3d: T(1, 'u'),
  0x3f: T(0, 'u'), 0x40: T(1, 'f'), 0x41: T(1, 'f'), 0x42: T(1, 'f'), 0x43: T(1, 'f'), 0x44: T(1, 'f'), 0x45: T(1, 'f'), 0x46: T(1, 'f'), 0x47: T(1, 'f'), 0x48: T(1, 'f'), 0x49: T(1, 'f'),
  0x4a: T(1, 'f'), 0x4b: T(1, 'f'), 0x4c: T(0, 'i'), 0x4d: T(2, 'f'), 0x4e: T(2, 'u'), 0x4f: T(1, 'u'), 0x50: T(1, 'u'), 0x51: T(2, 'u'), 0x52: T(1, 'u'), 0x53: T(1, 'u'), 0x54: T(1, 'u'),
  0x55: T(1, 'u'), 0x56: T(1, 'u'), 0x57: T(1, 'u'), 0x6c: T(1, 'f'), 0x6d: T(1, 'f'), 0x6e: T(1, 'fi'), 0x6f: T(1, 'f'), 0x7e: T(1, 'f'), 0x7f: T(1, 'fi'), 0x80: T(1, 'fifff'), 0x7a: T(1, 'f'), 0x7b: T(1, 'f'), 0x7c: T(1, 'f'), 0x7d: T(1, 'f'), 0x81: T(1, 'f'), 0x82: T(1, 'f'), 0x83: T(1, 'u'),
  0x84: T(2, 'u'), 0x85: T(2, 'u'), 0x86: T(1, 'u'), 0x87: T(1, 'u'), 0x88: T(1, 'u'), 0x89: T(1, 'i'), 0x8a: T(1, 'u'), 0x8b: T(1, 'ui'), 0x8c: T(1, 'u'), 0x8d: T(1, 'u'), 0x8e: T(2, 'uf'),
  0x79: T(1, 'u'), 0xa3: T(1, 'i'), 0xa4: T(1, 'if'), 0xa5: T(1, 'i'), 0xa6: T(1, 'if'), 0xa7: T(1, 'i'), 0xa8: T(1, 'iif'),
};
for (let op = 0xa9; op <= 0xbd; op++) TYPES[op] = T(op < 0xb4 ? 1 : 2, 'i');

// ---- running ----
// setup: { lanes, quads (pixel shaders: lanes 4q..4q+3 are a 2x2 quad: top left, top right, bottom left, bottom right),
//   input(lane, register) -> [4 words] (a pixel shader's SV_Position and the like included, as Direct3D gives them),
//   inputErr(lane, register, component) -> bound (optional), cb: { register: Uint32Array }, tex: { register: texture },
//   samp: { register: sampler }, maxIter (a loop's turns before the lane is given up), maxSteps
//   (all the instructions before the run is),
//   mem: { t0 | u0: { words, stride (a structure's bytes), typed (a typed buffer's words an element) and one (its fourth component where the view has none), image ('1d' | '2d' |
//   '3d' | '2d_array': a storage texture, with w0, h0, d0 and comps, the words a texel), unknown (what it holds is) } }, sys(lane, operand type) ->
//   [4 words] (a compute shader's vThreadID and the like: its lanes are the threads of one group, in step) }
// A texture: { dim: 'tex1d' | 'tex2d' | 'tex2darray' | 'tex3d' | 'cube' | 'tex2dms' (with samples: one level, sample by sample), kind: 'float' | 'uint' | 'sint' | 'depth',
//   layers, levels: [{ w, h, d, data: Uint32Array of 4 words a texel (depth: 1) }] }
// A sampler: { address: ['clamp' | 'wrap' | 'mirror', x3], compare: null | 'never' | 'less' | 'equal' | 'less-equal' |
//   'greater' | 'not-equal' | 'greater-equal' | 'always' }
// Returns for each lane { o: { register: { bits, err, flg } }, depth, discard (true, false or UNKNOWN), unknown (its flow
// is), runaway }, mem (each buffer's { b, e, f } after it) and note (why nothing can be compared: a race, a sync in
// varying flow); { runaway } when a loop did not end.
export function run(p, setup) {
  const L = setup.lanes, quads = !!setup.quads, maxIter = setup.maxIter ?? 4096, maxSteps = setup.maxSteps ?? 4e6;
  const nIn = p.maxIn + 1, nOut = p.maxOut + 1;
  const file = (n) => ({ n, b: new Uint32Array(L * n * 4), e: new Float64Array(L * n * 4), f: new Uint32Array(L * n * 4) });
  const R = file(p.temps), V = file(nIn), O = file(nOut), D = file(1), X = {};
  R.f.fill(UNKNOWN); O.f.fill(UNKNOWN); D.f.fill(UNKNOWN);   // (what a shader did not write is undefined)
  for (const [k, n] of Object.entries(p.x)) { X[k] = file(n); X[k].f.fill(UNKNOWN); }
  for (let l = 0; l < L; l++) for (let r = 0; r < nIn; r++) {
    const v = setup.input(l, r);
    for (let c = 0; c < 4; c++) { const i = (l * nIn + r) * 4 + c; V.b[i] = v ? v[c] >>> 0 : 0; V.e[i] = setup.inputErr ? setup.inputErr(l, r, c) : 0; V.f[i] = v ? 0 : UNKNOWN; }
  }
  const icb = p.icb;
  // per lane: done (returned), discarded, its flow unknown
  const done = new Uint8Array(L), disc = new Uint8Array(L), discU = new Uint8Array(L), lost = new Uint8Array(L);
  // per lane: the events of the conditions its flow went by (a NaN compared, ...): they are its outputs' too
  const flow = new Uint32Array(L);
  let runaway = false, note = null;
  // a lane whose flow is not known: what it may have written is not either
  const lose = (l) => { lost[l] = 1; poison = true; };

  // ---- memory: buffers, thread group memory and storage textures ----
  // Each word (of a texture: each component) keeps who wrote and read it since the last group sync (`epoch`): a read of
  // what another lane wrote, or two lanes' writes that depend on their order, are unknown; a value another lane had read
  // or been given before is a race, and nothing is compared.
  let epoch = 1, poison = false;
  const mem = {};
  const newMem = (words, more) => ({ b: words, e: new Float64Array(words.length), f: new Uint32Array(words.length), w: new Int32Array(words.length), we: new Uint32Array(words.length), wk: new Uint8Array(words.length), r: new Int32Array(words.length), re: new Uint32Array(words.length), g: new Int32Array(words.length), ge: new Uint32Array(words.length), lost: false, ...more });
  for (const [k, m] of Object.entries(setup.mem || {})) { mem[k] = newMem(m.words.slice(), { stride: 0, typed: 0, ...m, written: k[0] !== 't' }); if (m.unknown) mem[k].f.fill(UNKNOWN); }
  for (const [k, g] of Object.entries(p.g)) mem[`g${k}`] = newMem(new Uint32Array(g.words), { stride: g.stride || 0, typed: 0, written: true, group: true });
  const memOf = (o) => { const m = mem[`${{ 7: 't', 30: 'u', 31: 'g' }[o.type]}${o.idx[0].imm}`]; if (!m) throw new Error(`no memory for operand type ${o.type}`); return m; };
  const got = { b: 0, e: 0, f: 0 };
  function memRead(m, i, l) {
    if (!(i >= 0 && i < m.b.length)) { got.b = 0; got.e = 0; got.f = m.typed && i === i ? 0 : UNKNOWN | LDOOB; return got; }   // (0 in a view, which only a typed buffer's load promises here)
    got.b = m.b[i]; got.e = m.e[i]; got.f = m.f[i] | (m.written && (poison || m.lost || (m.we[i] === epoch && m.w[i] !== l + 1)) ? UNKNOWN : 0);
    m.r[i] = m.re[i] === epoch && m.r[i] !== l + 1 ? -1 : l + 1; m.re[i] = epoch;
    return got;
  }
  // kind: 1 a store or an exchange, 2 and up an atomic whose order does not matter
  function memWrite(m, i, l, b, e, f, kind = 1) {
    if (!(i >= 0 && i < m.b.length)) { // Direct3D drops it; in thread group memory any word may change (the last ones, where a GPU clamps)
      if (m.group) for (let k = Math.max(0, m.b.length - Math.max(4, m.stride >>> 2)); k < m.b.length; k++) m.f[k] |= UNKNOWN;
      return;
    }
    if ((m.re[i] === epoch && m.r[i] !== l + 1) || (m.ge[i] === epoch && m.g[i] !== l + 1)) note = 'threads race for a word on these inputs';
    const other = m.we[i] === epoch && m.w[i] !== l + 1;
    const u = other && (m.wk[i] !== kind || (kind === 1 && (m.b[i] !== b >>> 0 || e || m.e[i]))) ? UNKNOWN : 0;
    m.f[i] = f | u | (other ? m.f[i] & UNKNOWN : 0); m.b[i] = b; m.e[i] = e;
    m.w[i] = other ? -1 : l + 1; m.we[i] = epoch; m.wk[i] = kind;
  }
  // the word an access to m begins at, from source k (and k + 1: a structure's index, then the offset in it); NaN: unknown
  // (an offset past the structure's end leaves a whole view undefined, and gives anything)
  function wordAt(m, k) {
    if ((intF(k, 0) | (m.stride ? intF(k + 1, 0) : 0)) & UNKNOWN) return NaN;
    return m.typed ? sb[k * 4] * m.typed : m.stride ? (!m.group && sb[(k + 1) * 4] >= m.stride ? NaN : sb[k * 4] * (m.stride >>> 2) + (sb[(k + 1) * 4] >>> 2)) : sb[k * 4] >>> 2;
  }
  // a storage texture's texel, from the integer coordinates in source k: its first word; -1 outside
  function texelAt(m, k) {
    const n = { '1d': 1, '2d': 2, '3d': 3, '2d_array': 3 }[m.image], v = [0, 0, 0];
    for (let c = 0; c < n; c++) { if (intF(k, c) & UNKNOWN) return NaN; v[c] = sb[k * 4 + c]; }
    return v[0] < m.w0 && v[1] < m.h0 && v[2] < m.d0 ? ((v[2] * m.h0 + v[1]) * m.w0 + v[0]) * m.comps : -1;
  }
  const placeOf = (m, k) => (m.image ? texelAt(m, k) : wordAt(m, k));
  // scratch: up to 5 sources a lane, 4 components each, and a sixth slot for relative indices
  const sb = new Uint32Array(24), se = new Float64Array(24), sf = new Uint32Array(24);
  const rb = new Uint32Array(8), re = new Float64Array(8), rf = new Uint32Array(8);   // results (two destinations)

  // a register file and offset for an operand of lane l, or null (with the flags of what made it unknown in `why`)
  let why = 0;
  const idxOf = (ix, l) => {
    if (!ix.rel) return ix.imm;
    const v = fetch1(ix.rel, l);
    if (v.f & UNKNOWN || v.e) { why |= UNKNOWN; return -1; }
    return (ix.imm + v.b) >>> 0;
  };
  const tmp1 = { b: 0, e: 0, f: 0 };
  function fetch1(o, l) { // one component of a register operand (a relative index's), in the sixth slot
    fetchInto(o, l, 5);
    tmp1.b = sb[20]; tmp1.e = se[20]; tmp1.f = sf[20]; return tmp1;
  }
  // operand o of lane l into the scratch at slot k: its 4 components after the swizzle (modifiers are the op's)
  function fetchInto(o, l, k) {
    const at = k * 4;
    if (o.type === 4) { for (let c = 0; c < 4; c++) { const s = o.n === 1 ? 0 : o.swz[c]; sb[at + c] = o.imm[o.n === 1 ? 0 : s] >>> 0; se[at + c] = 0; sf[at + c] = 0; } return; }
    let F, base, n;
    why = 0;
    switch (o.type) {
      case 0: F = R; base = (l * R.n + o.idx[0].imm) * 4; break;
      case 1: { const r = idxOf(o.idx[o.idx.length - 1], l); if (r < 0 || r >= nIn) { fill(at, why | UNKNOWN | (r >= nIn ? IDX : 0)); return; } F = V; base = (l * nIn + r) * 4; break; }
      case 2: { const r = idxOf(o.idx[0], l); if (r < 0 || r >= nOut) { fill(at, why | UNKNOWN | IDX); return; } F = O; base = (l * nOut + r) * 4; break; }
      case 3: { const x = X[o.idx[0].imm], r = idxOf(o.idx[1], l); if (!x || r < 0 || r >= x.n) { fill(at, why | UNKNOWN | IDX); return; } F = x; base = (l * x.n + r) * 4; break; }
      case 8: { // constant buffer: Direct3D reads 0 past the end of the buffer as declared
        const buf = setup.cb[o.idx[0].imm], n2 = p.cb[o.idx[0].imm] ?? 0, r = idxOf(o.idx[1], l);
        if (r < 0) { fill(at, why | UNKNOWN); return; }
        for (let c = 0; c < 4; c++) { const s = o.n === 1 ? (o.swz[0]) : o.swz[c], i = r * 4 + s, out = r >= n2 || !buf || i >= buf.length; sb[at + c] = out ? 0 : buf[i] >>> 0; se[at + c] = 0; sf[at + c] = out ? CBOOB | UNKNOWN : 0; }
        return;
      }
      case 9: { const r = idxOf(o.idx[0], l); for (let c = 0; c < 4; c++) { const s = o.swz[c], i = r * 4 + s, out = r < 0 || !icb || i >= icb.length; sb[at + c] = out ? 0 : icb[i] >>> 0; se[at + c] = 0; sf[at + c] = out ? UNKNOWN | IDX : 0; } return; }
      case 12: case 38: case 39: F = D; base = l * 4; break;
      case 32: case 33: case 34: case 36: { const v = setup.sys(l, o.type); for (let c = 0; c < 4; c++) { sb[at + c] = v[o.n === 4 ? o.swz[c] : 0]; se[at + c] = 0; sf[at + c] = 0; } return; }
      default: throw new Error(`operand type ${o.type} is not run`);
    }
    for (let c = 0; c < 4; c++) { const s = o.n === 1 ? 0 : o.swz[c], i = base + (o.type === 12 || o.type === 38 || o.type === 39 ? 0 : s); sb[at + c] = F.b[i]; se[at + c] = F.e[i]; sf[at + c] = F.f[i]; }
  }
  const fill = (at, f) => { for (let c = 0; c < 4; c++) { sb[at + c] = 0; se[at + c] = 0; sf[at + c] = f; } };
  // the modifiers of source k as floats or integers. Of a float they are float operations: WGSL promises neither the
  // bits of a NaN after one (SwiftShader on x86 drops its sign, on ARM it does not) nor that a denormal is kept
  function mods(o, k, ty) {
    if (!o.mod) return;
    for (let c = 0; c < 4; c++) {
      const i = k * 4 + c;
      if (ty === 'f') { const x = asF(sb[i]); if (x !== x) sf[i] |= NAN; else if (isDen(x)) sf[i] |= DEN; if (o.mod & 2) sb[i] &= 0x7fffffff; if (o.mod & 1) sb[i] ^= 0x80000000; }
      else { let v = sb[i] | 0; if (o.mod & 2) v = Math.abs(v) | 0; if (o.mod & 1) v = -v | 0; sb[i] = v >>> 0; if (se[i]) { sf[i] |= UNKNOWN; } }
    }
  }
  // write results (rb/re/rf, n components: 4 per component, 1 to every written one) of lane l to destination o
  // (a trace: the destination register's four components after an instruction, for one lane)
  const traceOut = (o, l) => (o && o.type === 0 ? Array.from(R.b.slice((l * R.n + o.idx[0].imm) * 4, (l * R.n + o.idx[0].imm) * 4 + 4)).map(asF) : null);
  function store(o, l, n, sat, slot = 0) {
    if (o.type === 13) return;
    let F, base;
    switch (o.type) {
      case 0: F = R; base = (l * R.n + o.idx[0].imm) * 4; break;
      case 2: { why = 0; const r = idxOf(o.idx[0], l); if (r < 0 || r >= nOut) { lose(l); return; } F = O; base = (l * nOut + r) * 4; break; }
      case 3: { why = 0; const x = X[o.idx[0].imm], r = idxOf(o.idx[1], l); if (r < 0 || r >= x.n) { lose(l); return; } F = x; base = (l * x.n + r) * 4; break; }
      case 12: case 38: case 39: F = D; base = l * 4; break;
      default: throw new Error(`destination type ${o.type} is not run`);
    }
    const mask = o.n === 4 ? o.mask : 1;
    for (let c = 0; c < 4; c++) {
      if (!(mask & (1 << c))) continue;
      const s = slot * 4 + (n === 1 ? 0 : c);
      let b = rb[s], e = re[s], f = rf[s];
      if (sat) { const x = asF(b); if (x !== x) { b = 0; f |= SATNAN; } else if (x <= 0) { b = 0; e = Math.min(e, Math.max(0, x + 2 * e)); } else if (x >= 1) { b = 0x3f800000; e = Math.min(e, Math.max(0, 1 - (x - 2 * e))); } }
      const i = base + (o.type === 12 || o.type === 38 || o.type === 39 ? 0 : c);
      F.b[i] = b; F.e[i] = e; F.f[i] = f;
    }
  }

  // ---- arithmetic: each sets rb/re/rf[c] from the scratch (float values f(k, c), error e(k, c), flags g(k, c)) ----
  const fv = (k, c) => asF(sb[k * 4 + c]), ev = (k, c) => se[k * 4 + c], gv = (k, c) => sf[k * 4 + c];
  const setF = (c, x, e, f) => { const r = fr(x); rb[c] = asU(r); re[c] = e === e ? e : Infinity; rf[c] = f | fflags(r); };
  const setU = (c, u, f) => { rb[c] = u >>> 0; re[c] = 0; rf[c] = f; };
  // an inexact value used as an integer (its bits) makes an unknown one
  const intF = (k, c) => (gv(k, c) | (ev(k, c) ? UNKNOWN : 0));
  const inF = (k, c) => fflags(fv(k, c));
  // (Direct3D flushes denormal inputs of float arithmetic to zero; a GPU may not: the difference is in the bound)
  const fx = (k, c) => { const x = fv(k, c); return isDen(x) ? 0 : x; };
  const fe = (k, c) => { const x = fv(k, c); return ev(k, c) + (isDen(x) ? Math.abs(x) : 0); };
  function add(c, a, b, ea, eb, f) { const r = fr(a + b); setF(c, r, ea + eb + ulp(r) / 2, f); }
  function mul(c, a, b, ea, eb, f) { const r = fr(a * b); setF(c, r, mulErr(a, b, ea, eb) + ulp(r) / 2, f); }
  const mulErr = (a, b, ea, eb) => (ea || eb ? Math.abs(a) * eb + Math.abs(b) * ea + ea * eb : 0);
  // a comparison of two floats: unknown when they are closer than their errors
  function fcmp(c, k1, k2, test) {
    const a = fx(k1, c), b = fx(k2, c), e = fe(k1, c) + fe(k2, c), f = gv(k1, c) | gv(k2, c) | inF(k1, c) | inF(k2, c);
    const r = test(a, b);
    setU(c, r ? 0xffffffff : 0, f | (e && a === a && b === b && Math.abs(a - b) <= 2 * e + 1e-45 ? UNKNOWN : 0));
  }
  function minmax(c, isMax) {
    const a = fx(0, c), b = fx(1, c), ea = fe(0, c), eb = fe(1, c); let f = gv(0, c) | gv(1, c) | inF(0, c) | inF(1, c);
    let r, e;
    if (a !== a || b !== b) { f |= MMNAN; r = a !== a ? b : a; e = a !== a ? eb : ea; }
    else { r = isMax ? (a >= b ? a : b) : (a <= b ? a : b); e = Math.max(ea, eb) + (ea || eb ? (Math.abs(a - b) <= ea + eb ? Math.abs(a - b) : 0) : 0); }
    setF(c, r, e, f);
  }
  // rounding to an integer: unknown near the step
  function rnd(c, fn, half) {
    const x = fx(0, c), e = fe(0, c), f = gv(0, c) | inF(0, c), r = fn(x);
    let u = 0;
    if (e && isFinite(x)) { const fr2 = x - Math.floor(x), d = half ? Math.abs(Math.abs(x - Math.trunc(x)) - 0.5) : Math.min(fr2, 1 - fr2); if (d <= 2 * e + ulp(x)) u = UNKNOWN; }
    setF(c, r, 0, f | u);
  }
  const rne = (x) => { if (!isFinite(x)) return x; const r = Math.round(x); return Math.abs(x - Math.trunc(x)) === 0.5 ? 2 * Math.round(x / 2) : r; };

  // ---- textures ----
  const ADDR = { wrap: (i, n) => ((i % n) + n) % n, clamp: (i, n) => Math.max(0, Math.min(n - 1, i)), mirror: (i, n) => { const m = ((i % (2 * n)) + 2 * n) % (2 * n); return m < n ? m : 2 * n - 1 - m; } };
  // the texel coordinate along one axis of n texels (nearest), or -1 when it is near a texel's edge
  function axis(u, eu, n, off, mode) {
    const no = mode === 'none' ? null : -1;   // ('none': the texel before the address mode)
    if (u !== u || !isFinite(u)) return no;
    const x = u * n, d = Math.abs(x - Math.round(x));
    if (Math.abs(x) > 4096 || d <= 2 * n * eu + Math.abs(x) * 2 ** -20 + 2 ** -8) return no;
    if (mode === 'none') return Math.floor(x);
    return ADDR[mode](Math.floor(x) + off, n);
  }
  const COMPARE = { never: () => false, less: (a, b) => a < b, equal: (a, b) => a === b, 'less-equal': (a, b) => a <= b, greater: (a, b) => a > b, 'not-equal': (a, b) => a !== b, 'greater-equal': (a, b) => a >= b, always: () => true };
  // a texel of level m: rb[0..3]; returns flags
  function texel(t, m, x, y, z) {
    const lv = t.levels[m], i = ((z * lv.h + y) * lv.w + x) * (t.kind === 'depth' ? 1 : 4);
    if (t.kind === 'depth') { rb[0] = lv.data[i]; rb[1] = rb[2] = 0; rb[3] = 0x3f800000; }
    else for (let c = 0; c < 4; c++) rb[c] = lv.data[i + c];
    re.fill(0, 0, 4); rf.fill(0, 0, 4); return 0;
  }
  // coordinates (scratch slot k) to a texel of t at level m; flags of the coordinates when unknown
  function sampleAt(t, s, k, m, offs) {
    const lv = t.levels[m]; let f = 0;
    const co = (c) => { f |= gv(k, c); return fx(k, c); }, ce = (c) => fe(k, c);
    const am = s.address, nz = t.dim === 'tex3d' ? lv.d : 1;
    let x, y = 0, z = 0;
    if (t.dim === 'cube') {
      const v = [co(0), co(1), co(2)], e = Math.max(ce(0), ce(1), ce(2)), a = v.map(Math.abs);
      if (v.some((q) => q !== q || !isFinite(q))) return UNKNOWN | f;
      let face, sc, tc, ma;
      if (a[2] >= a[0] && a[2] >= a[1]) { face = v[2] >= 0 ? 4 : 5; ma = a[2]; sc = v[2] >= 0 ? v[0] : -v[0]; tc = -v[1]; }
      else if (a[1] >= a[0]) { face = v[1] >= 0 ? 2 : 3; ma = a[1]; sc = v[0]; tc = v[1] >= 0 ? v[2] : -v[2]; }
      else { face = v[0] >= 0 ? 0 : 1; ma = a[0]; sc = v[0] >= 0 ? -v[2] : v[2]; tc = -v[1]; }
      const sorted = [...a].sort((p2, q) => q - p2), tie = sorted[0] - sorted[1] <= 2 * e + sorted[0] * 2 ** -20;
      if (ma === 0 || tie) return UNKNOWN | f;
      const rel = e / ma + 2 ** -21;
      x = axis((sc / ma + 1) / 2, rel, lv.w, 0, 'clamp'); y = axis((tc / ma + 1) / 2, rel, lv.h, 0, 'clamp');
      if (x < 0 || y < 0) return UNKNOWN | f;
      const layer = t.layers > 6 ? arrayIndex(co(3), ce(3), t.layers / 6) : 0;
      if (layer < 0) return UNKNOWN | f | ARR;
      return texel(t, m, x, y, layer * 6 + face) | f;
    }
    x = axis(co(0), ce(0), lv.w, offs[0], am[0]);
    if (t.dim !== 'tex1d') y = axis(co(1), ce(1), lv.h, offs[1], am[1]);
    if (t.dim === 'tex3d') z = axis(co(2), ce(2), nz, offs[2], am[2]);
    if (t.dim === 'tex2darray') { z = arrayIndex(co(2), ce(2), t.layers); if (z < 0) return UNKNOWN | f | ARR; }
    if (x < 0 || y < 0 || z < 0) return UNKNOWN | f;
    return texel(t, m, x, y, z) | f;
  }
  // the four texels bilinear filtering would take, one component of each (gather4): lower left, lower right, upper
  // right, upper left. offs: whole texels; ref: a comparison's reference, its error and flags. Of a cube: not known here
  function gather(t, s, k, offs, comp, cmp) {
    const lv = t.levels[0], am = s.address; let f = gv(k, 0) | gv(k, 1);
    if (t.dim === 'cube' || t.dim === 'tex2dms') return UNKNOWN | f;
    const near = (c, n) => axis(fx(k, c) - 0.5 / n, fe(k, c) + 2 ** -24, n, 0, 'none'), i0 = near(0, lv.w), j0 = near(1, lv.h);
    if (i0 === null || j0 === null) return UNKNOWN | f;
    let z = 0; if (t.dim === 'tex2darray') { f |= gv(k, 2); z = arrayIndex(fx(k, 2), fe(k, 2), t.layers); if (z < 0) return UNKNOWN | f | ARR; }
    const out = [[0, 1], [1, 1], [1, 0], [0, 0]].map(([a, b]) => {
      texel(t, 0, ADDR[am[0]](i0 + a + offs[0], lv.w), ADDR[am[1]](j0 + b + offs[1], lv.h), z);
      if (!cmp) return rb[comp];
      const d = asF(rb[0]); f |= cmp.f; if (Math.abs(cmp.ref - d) <= 2 * cmp.e + 2 ** -16 || cmp.ref !== cmp.ref) f |= UNKNOWN;
      return COMPARE[s.compare || 'never'](cmp.ref, d) ? 0x3f800000 : 0;
    });
    for (let c = 0; c < 4; c++) { rb[c] = out[c]; re[c] = 0; rf[c] = 0; }
    return f;
  }
  // an array index: rounded to nearest even and clamped (unknown near a half)
  function arrayIndex(u, e, n) {
    if (u !== u || !isFinite(u)) return -1;
    if (Math.abs(Math.abs(u - Math.trunc(u)) - 0.5) <= 2 * e + Math.abs(u) * 2 ** -20) return -1;
    return Math.max(0, Math.min(n - 1, rne(u)));
  }
  // a level from an explicit level of detail (nearest): unknown within 1/32 of a half, as GPUs round it with few
  // bits (measured: an Apple GPU under Metal still takes level 1 for 1.513 and level 2 for 1.516)
  function level(t, lod, elod) {
    if (lod !== lod) return -1;
    const n = t.levels.length; if (n === 1) return 0;
    if (lod <= 0) return 0;
    if (Math.abs(lod - Math.floor(lod) - 0.5) <= 2 * elod + 2 ** -5) return -1;
    return Math.min(n - 1, Math.floor(lod + 0.5));
  }
  const offsets = (ins) => { for (const e of ins.ext) if ((e & 63) === 1) { const s = (v) => (v & 8 ? v - 16 : v); return [s((e >>> 9) & 15), s((e >>> 13) & 15), s((e >>> 17) & 15)]; } return [0, 0, 0]; };
  // the resource operand's swizzle on rb/re/rf[0..3]
  const rswz = (o) => { const b = rb.slice(0, 4), e = re.slice(0, 4), f = rf.slice(0, 4); for (let c = 0; c < 4; c++) { rb[c] = b[o.swz[c]]; re[c] = e[o.swz[c]]; rf[c] = f[o.swz[c]]; } };
  const fillR = (f) => { for (let c = 0; c < 4; c++) { rb[c] = 0; re[c] = 0; rf[c] = f; } };

  // ---- derivatives: within a quad (lanes 4q..4q+3); unknown unless the whole quad runs it ----
  const derivSrc = new Uint32Array(4 * 32), derivErr = new Float64Array(4 * 32), derivF = new Uint32Array(4 * 32);

  // ---- the program ----
  // (a mask of lanes is a BigInt: a compute shader's group may have more than 32)
  const ins = p.insts, all = (1n << BigInt(L)) - 1n, BIT = Array.from({ length: L }, (_, l) => 1n << BigInt(l));
  let active = all, pc = 0;
  const stack = [];
  const lanes = (m, fn) => { for (let at = 0; m; at += 32, m >>= 32n) { const w = Number(m & 0xffffffffn); for (let k = 0; k < 32; k++) if (w & (1 << k)) fn(at + k); } };
  // the lanes of mask m whose condition (source 0's first component, tested for not zero) holds; unknown ones are lost
  const test = (o, m, nz) => {
    let r = 0n;
    lanes(m, (l) => { fetchInto(o, l, 0); const b = sb[0], f = sf[0] | (se[0] && Math.abs(asF(b)) <= 2 * se[0] ? UNKNOWN : 0); if (f & UNKNOWN) lose(l); flow[l] |= f; if ((b !== 0) === nz) r |= BIT[l]; });
    return r;
  };
  // lanes that leave the frames above frame i (a break, a continue or a return): gone from each of them
  const leave = (m, upTo) => { for (let j = stack.length - 1; j > upTo; j--) stack[j].gone |= m; };
  const breakable = () => { for (let j = stack.length - 1; j >= 0; j--) if (stack[j].kind !== 'if') return j; throw new Error('a break outside a loop or switch'); };
  const loopAt = () => { for (let j = stack.length - 1; j >= 0; j--) if (stack[j].kind === 'loop') return j; throw new Error('a continue outside a loop'); };
  let steps = 0;
  while (pc < ins.length) {
    const i = ins[pc], op = i.op;
    if (++steps > maxSteps) { runaway = true; break; }
    switch (op) {
      case 0x1f: { // if
        const c = test(i.ops[0], active, i.nz);
        stack.push({ kind: 'if', at: pc, saved: active, other: (active & ~c), gone: 0n });
        active = (active & c);
        if (!active) { pc = i.else !== undefined ? i.else : i.end; continue; }
        break;
      }
      case 0x12: { const f = stack[stack.length - 1]; active = (f.other & ~f.gone); if (!active) { pc = ins[f.at].end; continue; } break; }
      case 0x15: { const f = stack.pop(); active = (f.saved & ~f.gone); break; }
      case 0x30: stack.push({ kind: 'loop', saved: active, brk: 0n, cnt: 0n, gone: 0n, turns: 0, start: pc }); if (!active) { pc = i.end; continue; } break;
      case 0x16: { // endloop
        const f = stack[stack.length - 1], next = (f.saved & ~f.brk & ~f.gone);
        if (next && ++f.turns <= maxIter) { f.cnt = 0n; active = next; pc = f.start + 1; continue; }
        if (next) { runaway = true; lanes(next, (l) => { lose(l); }); }
        stack.pop(); active = (f.saved & ~f.gone);
        break;
      }
      case 0x02: case 0x03: { // break, breakc
        const m = op === 0x02 ? active : test(i.ops[0], active, i.nz), j = breakable();
        stack[j].brk |= m; leave(m, j); active = (active & ~m); break;
      }
      case 0x07: case 0x08: { const m = op === 0x07 ? active : test(i.ops[0], active, i.nz), j = loopAt(); stack[j].cnt |= m; leave(m, j); active = (active & ~m); break; }
      case 0x3e: case 0x3f: { const m = op === 0x3e ? active : test(i.ops[0], active, i.nz); lanes(m, (l) => { done[l] = 1; }); leave(m, -1); active = (active & ~m); break; }
      case 0x0d: { // discard: the lane goes on as a helper (as WGSL's demote), its outputs dropped
        // (the events its condition came after are the lane's, as a branch's are)
        lanes(active, (l) => { fetchInto(i.ops[0], l, 0); const b = sb[0], u = sf[0] & UNKNOWN || (se[0] && Math.abs(asF(b)) <= 2 * se[0]); flow[l] |= sf[0] & ~UNKNOWN; if (u) discU[l] = 1; else if ((b !== 0) === i.nz) disc[l] = 1; });
        break;
      }
      case 0x4c: { // switch: each lane to its case
        const sw = { kind: 'switch', saved: active, brk: 0n, gone: 0n, to: new Map() };
        lanes(active, (l) => {
          fetchInto(i.ops[0], l, 0); if (sf[0] & UNKNOWN || se[0]) { lose(l); } flow[l] |= sf[0];
          const v = sb[0] | 0; let to = -1;
          for (const k of i.cases || []) if (ins[k].op === 0x06 && (ins[k].ops[0].imm[0] | 0) === v) { to = k; break; }
          if (to < 0) for (const k of i.cases || []) if (ins[k].op === 0x0a) to = k;
          sw.to.set(l, to);
        });
        stack.push(sw); active = 0n; break;
      }
      case 0x06: case 0x0a: { const sw = stack[stack.length - 1]; for (const [l, to] of sw.to) if (to === pc && !((sw.brk | sw.gone) & BIT[l])) active |= BIT[l]; break; }
      case 0x17: { const f = stack.pop(); active = (f.saved & ~f.gone); break; }
      case 0x3a: break;
      case 0xbe: // sync: with the group's threads, all of them must be here, or none
        if ((i.t >>> 11) & 1 && active) { if (active !== all) note = 'a group sync in varying flow on these inputs'; epoch++; }
        break;
      default:
        if (active) alu(i);
    }
    pc++;
  }
  if (runaway) return { runaway: true };
  if (setup.trace) { const l = setup.trace.lane; setup.trace.temps = Array.from(R.b.slice(l * R.n * 4, (l + 1) * R.n * 4)); }

  function alu(i) {
    const op = i.op, o = i.ops, ty = TYPES[op] || { d: 1, s: 'f' };
    // derivatives first: they read the other lanes of the quad
    if (op === 0x0b || op === 0x0c || (op >= 0x7a && op <= 0x7d)) { deriv(i); return; }
    if (op === 0x6c) { lod(i); return; }
    if (op >= 0xa9 && op <= 0xbd) { atomic(i); return; }
    lanes(active, (l) => {
      const ns = o.length - ty.d;
      for (let k = 0; k < ns; k++) { const x = o[ty.d + k]; if (x.type === 6 || x.type === 7 || x.type === 30 || x.type === 31) continue; fetchInto(x, l, k); mods(x, k, ty.s[Math.min(k, ty.s.length - 1)]); }
      exec(i, l);
      if (setup.trace && l === setup.trace.lane) setup.trace.log(i, Array.from(sb.slice(0, 16)), traceOut(i.ops[0], l));
    });
  }
  function deriv(i) {
    const o = i.ops, x = i.op === 0x0b || i.op === 0x7a || i.op === 0x7b, fine = i.op === 0x7b || i.op === 0x7d;
    lanes(active, (l) => { fetchInto(o[1], l, 0); mods(o[1], 0, 'f'); for (let c = 0; c < 4; c++) { derivSrc[l * 4 + c] = sb[c]; derivErr[l * 4 + c] = se[c]; derivF[l * 4 + c] = sf[c]; } });
    lanes(active, (l) => {
      const q = l & ~3, full = quads && ((active >> BigInt(q)) & 15n) === 15n && !lost[q] && !lost[q + 1] && !lost[q + 2] && !lost[q + 3];
      for (let c = 0; c < 4; c++) {
        if (!full) { rb[c] = 0; re[c] = 0; rf[c] = UNKNOWN; continue; }
        const v = (k) => asF(derivSrc[(q + k) * 4 + c]), e = (k) => derivErr[(q + k) * 4 + c], g = (k) => derivF[(q + k) * 4 + c];
        const row = (l & 2) >> 1, col = l & 1;
        // fine: within the lane's row (column); coarse and the plain ones: any row (column) of the quad, as GPUs differ
        // (and within an ulp of each value: a GPU may take an input's derivative from its plane, not from two roundings)
        const two = (a, b) => [v(b) - v(a), e(a) + e(b) + ulp(fr(v(a))) + ulp(fr(v(b)))];
        const pair = (k) => (x ? two(k * 2, k * 2 + 1) : two(k, 2 + k));
        const [v0, e0] = pair(0), [v1, e1] = pair(1), [own, ownE] = pair(x ? row : col);
        const f = g(0) | g(1) | g(2) | g(3);
        const r = own, err = fine ? ownE : Math.max(e0, e1) + Math.abs(v0 - v1);
        setF(c, r, err + ulp(fr(r)), f);
      }
      store(o[0], l, 4, i.sat);
    });
  }

  // lod: the level of detail a sample would take (the specification's 7.18.11, isotropic: log2 of the longer derivative
  // in texels of level 0), clamped to the texture's levels, and not clamped. The derivatives are coarse ones: of either
  // row and either column of the quad
  function lod(i) {
    const o = i.ops, t = setup.tex[o[2].idx[0].imm], n = !t ? 0 : t.dim === 'tex1d' ? 1 : t.dim === 'tex3d' || t.dim === 'cube' ? 3 : 2;
    lanes(active, (l) => { fetchInto(o[1], l, 0); mods(o[1], 0, 'f'); for (let c = 0; c < 4; c++) { derivSrc[l * 4 + c] = sb[c]; derivErr[l * 4 + c] = se[c]; derivF[l * 4 + c] = sf[c]; } });
    lanes(active, (l) => {
      const q = l & ~3, full = quads && ((active >> BigInt(q)) & 15n) === 15n && !lost[q] && !lost[q + 1] && !lost[q + 2] && !lost[q + 3];
      fillR(0);
      if (!full || !t) { fillR(UNKNOWN); store(o[0], l, 4, i.sat); return; }
      let f = 0; for (let k = 0; k < 4; k++) for (let c = 0; c < n; c++) f |= derivF[(q + k) * 4 + c] | fflags(asF(derivSrc[(q + k) * 4 + c]));
      const v = (k, c) => asF(derivSrc[(q + k) * 4 + c]), er = (k, c) => derivErr[(q + k) * 4 + c] + 2 * ulp(fr(v(k, c)));
      const size = [t.levels[0].w, t.levels[0].h, t.levels[0].d];
      // the length in texels of the coordinates' difference between pixels a and b, and its error, seen from this pixel
      const len = (a, b) => {
        let d = [0, 1, 2].map((c) => (c < n ? v(b, c) - v(a, c) : 0)), e = [0, 1, 2].map((c) => (c < n ? er(a, c) + er(b, c) : 0));
        if (t.dim === 'cube') { // on the face the coordinates point at (z before y before x), 2 long
          const c = [v(l & 3, 0), v(l & 3, 1), v(l & 3, 2)], ce = Math.max(er(l & 3, 0), er(l & 3, 1), er(l & 3, 2)), a3 = c.map(Math.abs);
          const m = a3[2] >= a3[0] && a3[2] >= a3[1] ? 2 : a3[1] >= a3[0] ? 1 : 0, [s2, t2] = [0, 1, 2].filter((k) => k !== m), top = a3[m], next = Math.max(a3[s2], a3[t2]);
          if (top - next <= 4 * ce || !(top > 0)) f |= UNKNOWN;
          const on = (k) => (d[k] * c[m] - c[k] * d[m]) / (top * top) / 2, oe = (k) => ((Math.abs(d[k]) + Math.abs(d[m])) * 2 * ce + (e[k] + e[m]) * top + 2 ** -21 * top * (Math.abs(d[k]) + Math.abs(d[m]))) / (top * top) / 2 * 2;
          d = [on(s2), on(t2), 0]; e = [oe(s2), oe(t2), 0];
        }
        return [Math.hypot(d[0] * size[0], d[1] * size[1], n === 3 && t.dim !== 'cube' ? d[2] * size[2] : 0), Math.hypot(e[0] * size[0], e[1] * size[1], n === 3 && t.dim !== 'cube' ? e[2] * size[2] : 0)];
      };
      let lo = Infinity, hi = -Infinity;
      for (const x of [len(0, 1), len(2, 3)]) for (const y of [len(0, 2), len(1, 3)]) { lo = Math.min(lo, Math.max(x[0] - x[1], y[0] - y[1])); hi = Math.max(hi, Math.max(x[0] + x[1], y[0] + y[1])); }
      const top = t.levels.length - 1, a = Math.log2(Math.max(lo, 0)), b = Math.log2(hi), cl = (x) => Math.max(0, Math.min(top, x));
      if (!(hi < Infinity)) f |= UNKNOWN;
      setF(0, (cl(a) + cl(b)) / 2, (cl(b) - cl(a)) / 2 + (b > 0 && top ? 2 ** -19 : 0), f);
      // (no difference: no logarithm. Direct3D does not say what it gives)
      setF(1, a > -Infinity ? (a + b) / 2 : 0, (b - a) / 2 + 2 ** -19 * (1 + Math.abs(b)), f | (a > -Infinity ? 0 : UNKNOWN));
      rswz(o[2]); store(o[0], l, 4, i.sat);
    });
  }

  // atomics: every lane's at once, as what a lane is given back depends on the order they come in
  function atomic(i) {
    const o = i.ops, imm = i.op >= 0xb4, m = memOf(o[imm ? 1 : 0]), a0 = imm ? 2 : 1;
    const kind = imm ? ['iadd', 'and', 'or', 'xor', 'exch', 'cmp', 'imax', 'imin', 'umax', 'umin'][i.op - 0xb4] : ['and', 'or', 'xor', 'cmp', 'iadd', 'imax', 'imin', 'umax', 'umin'][i.op - 0xa9];
    const K = { exch: 1, cmp: 2, iadd: 3, and: 4, or: 5, xor: 6, imax: 7, imin: 8, umax: 9, umin: 10 }[kind];
    const uses = new Map(), v = [];
    lanes(active, (l) => {
      for (let k = 0; a0 + k < o.length; k++) { const slot = k ? k + 1 : 0; fetchInto(o[a0 + k], l, slot); mods(o[a0 + k], slot, 'i'); }
      if (!m.image) { sb[4] = sb[1]; se[4] = se[1]; sf[4] = sf[1]; }   // (a structure's index and offset are the address's x and y)
      const w = placeOf(m, 0);
      v[l] = [w, sb[8], sb[12], intF(2, 0) | (o.length > a0 + 2 ? intF(3, 0) : 0)];
      uses.set(w, (uses.get(w) || 0) + 1);
    });
    lanes(active, (l) => {
      const [w, a, b, f] = v[l];
      if (!(w >= 0 && w < m.b.length)) { if (w !== w) m.lost = true; else memWrite(m, w, l, 0, 0, 0); if (imm) { fillR(UNKNOWN); store(o[0], l, 1, false); } return; }
      const old = m.b[w], so = old | 0, sa = a | 0, alone = uses.get(w) === 1 && !(m.we[w] === epoch && m.w[w] !== l + 1);
      const now = { iadd: () => old + a, and: () => old & a, or: () => old | a, xor: () => old ^ a, exch: () => a, cmp: () => (old === a ? b : old), imax: () => Math.max(so, sa), imin: () => Math.min(so, sa), umax: () => Math.max(old, a), umin: () => Math.min(old, a) }[kind]() >>> 0;
      const g = f | m.f[w] | (m.e[w] ? UNKNOWN : 0) | (kind === 'cmp' && !alone ? UNKNOWN : 0);
      memWrite(m, w, l, now, 0, g, K);
      if (imm) { if (alone) { m.g[w] = l + 1; m.ge[w] = epoch; } setU(0, old, g | (alone && !poison && !m.lost ? 0 : UNKNOWN)); store(o[0], l, 1, false); }
    });
  }

  function exec(i, l) {
    const op = i.op, o = i.ops;
    switch (op) {
      // ---- floats ----
      case 0x00: for (let c = 0; c < 4; c++) add(c, fx(0, c), fx(1, c), fe(0, c), fe(1, c), gv(0, c) | gv(1, c) | inF(0, c) | inF(1, c)); break;
      case 0x38: for (let c = 0; c < 4; c++) mul(c, fx(0, c), fx(1, c), fe(0, c), fe(1, c), gv(0, c) | gv(1, c) | inF(0, c) | inF(1, c)); break;
      case 0x32: for (let c = 0; c < 4; c++) { // mad: fused or not
        const a = fx(0, c), b = fx(1, c), d = fx(2, c), pr = fr(a * b), r = fr(pr + d);
        setF(c, r, mulErr(a, b, fe(0, c), fe(1, c)) + ulp(pr) / 2 + fe(2, c) + ulp(r) / 2, gv(0, c) | gv(1, c) | gv(2, c) | inF(0, c) | inF(1, c) | inF(2, c));
      } break;
      case 0x0e: for (let c = 0; c < 4; c++) { // div: 2.5 ulp
        const a = fx(0, c), b = fx(1, c), ea = fe(0, c), eb = fe(1, c), r = fr(a / b);
        let f = gv(0, c) | gv(1, c) | inF(0, c) | inF(1, c) | (b === 0 ? DIV0 : 0);
        if (eb && Math.abs(b) <= eb) f |= UNKNOWN;
        const e = isFinite(r) && b !== 0 ? (ea + Math.abs(r) * eb) / (Math.abs(b) - eb || 1) + 2.5 * ulp(r) : 0;
        if (Math.abs(b) > 2 ** 126 || (b !== 0 && Math.abs(b) < 2 ** -126)) f |= DEN;
        setF(c, r, e, f);
      } break;
      case 0x81: for (let c = 0; c < 4; c++) { const b = fx(0, c), eb = fe(0, c), r = fr(1 / b); let f = gv(0, c) | inF(0, c) | (b === 0 ? DIV0 : 0); if (eb && Math.abs(b) <= eb) f |= UNKNOWN; setF(c, r, isFinite(r) && b ? Math.abs(r) * eb / (Math.abs(b) - eb || 1) + 2.5 * ulp(r) : 0, f); } break;
      case 0x0f: case 0x10: case 0x11: { // dp2, dp3, dp4: to every written component
        const n = op - 0x0d; let mag = 0, e = 0, f = 0;
        for (let c = 0; c < n; c++) { const a = fx(0, c), b = fx(1, c); mag += Math.abs(a * b); e += mulErr(a, b, fe(0, c), fe(1, c)); f |= gv(0, c) | gv(1, c) | inF(0, c) | inF(1, c); }
        let r = 0; for (let c = 0; c < n; c++) r = fr(r + fr(fx(0, c) * fx(1, c)));
        setF(0, r, e + mag * n * 2 ** -23 + ulp(r), f);
        store(o[0], l, 1, i.sat); return;
      }
      case 0x33: case 0x34: for (let c = 0; c < 4; c++) minmax(c, op === 0x34); break;
      case 0x19: for (let c = 0; c < 4; c++) { const x = fx(0, c), r = fr(Math.pow(2, x)); setF(c, r, isFinite(r) ? r * Math.LN2 * fe(0, c) + (3 + 2 * Math.abs(x)) * ulp(r) : 0, gv(0, c) | inF(0, c)); } break;
      case 0x2f: for (let c = 0; c < 4; c++) { // log2
        const x = fx(0, c), e = fe(0, c), r = fr(Math.log2(x)); let f = gv(0, c) | inF(0, c) | (x <= 0 ? RSQ : 0);
        if (e && x - 2 * e <= 0) f |= UNKNOWN;
        setF(c, r, isFinite(r) ? e / ((x - e) * Math.LN2) + (x >= 0.5 && x <= 2 ? 2 ** -21 : 3 * ulp(r)) : 0, f);
      } break;
      case 0x44: for (let c = 0; c < 4; c++) { // rsq: 2 ulp; of -0 is -inf
        const x = fx(0, c), e = fe(0, c); let f = gv(0, c) | inF(0, c) | (x <= 0 ? RSQ : 0);
        const r = x === 0 ? (Object.is(x, -0) ? -Infinity : Infinity) : fr(1 / Math.sqrt(x));
        if (e && x - 2 * e <= 0) f |= UNKNOWN;
        setF(c, r, isFinite(r) && x > 0 ? 0.5 * e * Math.pow(x - e, -1.5) + 2 * ulp(r) : 0, f);
      } break;
      case 0x4b: for (let c = 0; c < 4; c++) { // sqrt: WGSL's is 1 / inverseSqrt
        const x = fx(0, c), e = fe(0, c), r = fr(Math.sqrt(x)); let f = gv(0, c) | inF(0, c) | (x < 0 ? RSQ : 0);
        if (e && x - 2 * e < 0) f |= UNKNOWN;
        setF(c, r, isFinite(r) ? Math.min(Math.sqrt(e), e / (2 * Math.sqrt(Math.max(x - e, 1e-38)))) + 5 * ulp(r) : 0, f);
      } break;
      case 0x1a: for (let c = 0; c < 4; c++) { const x = fx(0, c), e = fe(0, c), fl = Math.floor(x), r = fr(x - fl); let f = gv(0, c) | inF(0, c); if (e && (x - fl <= 2 * e + ulp(x) || fl + 1 - x <= 2 * e + ulp(x))) f |= UNKNOWN;
        // (a tiny negative number's fraction rounds to 1: a GPU gives 1, or the float below it)
        if (r === 1) f |= UNKNOWN;
        setF(c, isFinite(x) ? r : NaN, e + ulp(x), f); } break;
      case 0x40: for (let c = 0; c < 4; c++) rnd(c, rne, true); break;
      case 0x41: for (let c = 0; c < 4; c++) rnd(c, Math.floor, false); break;
      case 0x42: for (let c = 0; c < 4; c++) rnd(c, Math.ceil, false); break;
      case 0x43: for (let c = 0; c < 4; c++) rnd(c, Math.trunc, false); break;
      case 0x4d: { // sincos: sin to the first destination, cos to the second; 2^-11 within pi, more past it
        for (let c = 0; c < 4; c++) {
          const x = fx(0, c), e = fe(0, c), far = Math.abs(x) > Math.PI, f = gv(0, c) | inF(0, c) | (far ? SINR : 0), tol = e + 2 ** -11 * Math.max(1, Math.abs(x) / Math.PI) * (far ? 4 : 1);
          setF(c, Math.sin(x), tol, f); setF(4 + c, Math.cos(x), tol, f);
          if (Math.abs(x) > 1e4) { rf[c] |= UNKNOWN; rf[4 + c] |= UNKNOWN; }
        }
        store(o[0], l, 4, i.sat, 0); store(o[1], l, 4, i.sat, 1); return;
      }
      case 0x18: for (let c = 0; c < 4; c++) fcmp(c, 0, 1, (a, b) => a === b); break;
      case 0x39: for (let c = 0; c < 4; c++) fcmp(c, 0, 1, (a, b) => a !== b); break;
      case 0x31: for (let c = 0; c < 4; c++) fcmp(c, 0, 1, (a, b) => a < b); break;
      case 0x1d: for (let c = 0; c < 4; c++) fcmp(c, 0, 1, (a, b) => a >= b); break;
      // ---- moves ----
      case 0x36: for (let c = 0; c < 4; c++) { rb[c] = sb[c]; re[c] = se[c]; rf[c] = sf[c]; } break;
      case 0x37: for (let c = 0; c < 4; c++) { // movc
        const t = sb[c] !== 0, u = sf[c] & UNKNOWN || (se[c] && Math.abs(asF(sb[c])) <= 2 * se[c]), k = t ? 1 : 2;
        rb[c] = sb[k * 4 + c]; re[c] = se[k * 4 + c]; rf[c] = sf[k * 4 + c] | (sf[c] & ~UNKNOWN);
        if (u && (sb[4 + c] !== sb[8 + c] || se[4 + c] || se[8 + c])) rf[c] |= UNKNOWN;
      } break;
      case 0x8e: { // swapc: dst0 = cond ? src2 : src1, dst1 = cond ? src1 : src2
        for (let c = 0; c < 4; c++) { const t = sb[c] !== 0, u = sf[c] & UNKNOWN || (se[c] && Math.abs(asF(sb[c])) <= 2 * se[c]);
          const a = t ? 2 : 1, b = t ? 1 : 2;
          rb[c] = sb[a * 4 + c]; re[c] = se[a * 4 + c]; rf[c] = sf[a * 4 + c] | (u ? UNKNOWN : 0); rb[4 + c] = sb[b * 4 + c]; re[4 + c] = se[b * 4 + c]; rf[4 + c] = sf[b * 4 + c] | (u ? UNKNOWN : 0); }
        store(o[0], l, 4, false, 0); store(o[1], l, 4, false, 1); return;
      }
      // ---- conversions ----
      case 0x1b: for (let c = 0; c < 4; c++) { // ftoi: NaN to 0, past the ends to the ends
        const x = fx(0, c), e = fe(0, c); let f = gv(0, c) | inF(0, c), v;
        if (x !== x) { v = 0; f |= FTOI; } else if (x >= 2147483648) { v = 0x7fffffff; f |= FTOI; } else if (x <= -2147483648) { v = 0x80000000; f |= FTOI; } else v = Math.trunc(x) | 0;
        if (e && x === x && Math.abs(x) < 2 ** 31 && Math.abs(x - Math.round(x)) <= 2 * e + ulp(x)) f |= UNKNOWN;
        setU(c, v, f);
      } break;
      case 0x1c: for (let c = 0; c < 4; c++) {
        const x = fx(0, c), e = fe(0, c); let f = gv(0, c) | inF(0, c), v;
        if (x !== x || x <= -1) { v = 0; f |= FTOI; } else if (x >= 4294967296) { v = 0xffffffff; f |= FTOI; } else v = Math.max(0, Math.trunc(x));
        if (x < 0 && x > -1) v = 0;
        if (e && x === x && Math.abs(x) < 2 ** 32 && Math.abs(x - Math.round(x)) <= 2 * e + ulp(x)) f |= UNKNOWN;
        setU(c, v, f);
      } break;
      // (an integer past 2^24 rounds to one of two floats: WGSL does not say which)
      case 0x2b: for (let c = 0; c < 4; c++) { const v = sb[c] | 0; setF(c, v, Math.abs(v) > 16777216 ? ulp(fr(v)) : 0, intF(0, c)); } break;
      case 0x56: for (let c = 0; c < 4; c++) { const v = sb[c] >>> 0; setF(c, v, v > 16777216 ? ulp(fr(v)) : 0, intF(0, c)); } break;
      case 0x82: for (let c = 0; c < 4; c++) setU(c, f16(fx(0, c)), gv(0, c) | (fe(0, c) ? UNKNOWN : 0)); break;
      case 0x83: for (let c = 0; c < 4; c++) setF(c, unf16(sb[c] & 0xffff), 0, intF(0, c)); break;
      // ---- integers (an inexact float's bits are unknown, but for the sign's tricks: and, or, xor of the sign bit) ----
      case 0x01: case 0x3c: case 0x57: for (let c = 0; c < 4; c++) {
        const a = sb[c], b = sb[4 + c], r = op === 0x01 ? a & b : op === 0x3c ? a | b : a ^ b;
        // a float's magnitude kept or its sign changed: the error goes with it
        let e = 0, f = gv(0, c) | gv(1, c);
        const keep = (k, m) => (op === 0x01 ? m === 0x7fffffff : m === 0x80000000) && !se[(1 - k) * 4 + c];
        if (se[c] || se[4 + c]) { if (se[c] && keep(0, b)) e = se[c]; else if (se[4 + c] && keep(1, a)) e = se[4 + c]; else f |= UNKNOWN; }
        rb[c] = r >>> 0; re[c] = e; rf[c] = f;
      } break;
      case 0x3b: for (let c = 0; c < 4; c++) setU(c, ~sb[c], intF(0, c)); break;
      case 0x1e: for (let c = 0; c < 4; c++) setU(c, (sb[c] + sb[4 + c]) >>> 0, intF(0, c) | intF(1, c)); break;
      case 0x28: for (let c = 0; c < 4; c++) setU(c, -sb[c] | 0, intF(0, c)); break;
      case 0x23: case 0x52: for (let c = 0; c < 4; c++) setU(c, (Math.imul(sb[c], sb[4 + c]) + sb[8 + c]) >>> 0, intF(0, c) | intF(1, c) | intF(2, c)); break;
      case 0x26: case 0x51: { // imul, umul: hi to the first destination, lo to the second
        for (let c = 0; c < 4; c++) {
          const a = op === 0x26 ? BigInt(sb[c] | 0) : BigInt(sb[c]), b = op === 0x26 ? BigInt(sb[4 + c] | 0) : BigInt(sb[4 + c]), pr = a * b, f = intF(0, c) | intF(1, c);
          setU(c, Number((pr >> 32n) & 0xffffffffn), f); setU(4 + c, Number(pr & 0xffffffffn), f);
        }
        store(o[0], l, 4, false, 0); store(o[1], l, 4, false, 1); return;
      }
      case 0x4e: { // udiv: quotient, remainder; by 0 all ones
        for (let c = 0; c < 4; c++) { const a = sb[c], b = sb[4 + c], f = intF(0, c) | intF(1, c); if (b === 0) { setU(c, 0xffffffff, f | DIV0); setU(4 + c, 0xffffffff, f | DIV0); } else { setU(c, Math.floor(a / b), f); setU(4 + c, a % b, f); } }
        store(o[0], l, 4, false, 0); store(o[1], l, 4, false, 1); return;
      }
      case 0x84: case 0x85: { // uaddc, usubb
        for (let c = 0; c < 4; c++) { const a = sb[c], b = sb[4 + c], f = intF(0, c) | intF(1, c); if (op === 0x84) { const s = a + b; setU(c, s >>> 0, f); setU(4 + c, s > 0xffffffff ? 1 : 0, f); } else { setU(c, (a - b) >>> 0, f); setU(4 + c, a < b ? 1 : 0, f); } }
        store(o[0], l, 4, false, 0); store(o[1], l, 4, false, 1); return;
      }
      case 0x24: case 0x25: for (let c = 0; c < 4; c++) { const a = sb[c] | 0, b = sb[4 + c] | 0; setU(c, op === 0x24 ? Math.max(a, b) : Math.min(a, b), intF(0, c) | intF(1, c)); } break;
      case 0x53: case 0x54: for (let c = 0; c < 4; c++) { const a = sb[c], b = sb[4 + c]; setU(c, op === 0x53 ? Math.max(a, b) : Math.min(a, b), intF(0, c) | intF(1, c)); } break;
      case 0x29: for (let c = 0; c < 4; c++) setU(c, sb[c] << (sb[4 + c] & 31), intF(0, c) | intF(1, c)); break;
      case 0x2a: for (let c = 0; c < 4; c++) setU(c, (sb[c] | 0) >> (sb[4 + c] & 31), intF(0, c) | intF(1, c)); break;
      case 0x55: for (let c = 0; c < 4; c++) setU(c, sb[c] >>> (sb[4 + c] & 31), intF(0, c) | intF(1, c)); break;
      case 0x20: case 0x27: case 0x22: case 0x21: case 0x4f: case 0x50: for (let c = 0; c < 4; c++) {
        const ai = sb[c] | 0, bi = sb[4 + c] | 0, au = sb[c], bu = sb[4 + c];
        const r = op === 0x20 ? au === bu : op === 0x27 ? au !== bu : op === 0x22 ? ai < bi : op === 0x21 ? ai >= bi : op === 0x4f ? au < bu : au >= bu;
        setU(c, r ? 0xffffffff : 0, intF(0, c) | intF(1, c));
      } break;
      case 0x86: for (let c = 0; c < 4; c++) { let v = sb[c], n = 0; while (v) { n += v & 1; v >>>= 1; } setU(c, n, intF(0, c)); } break;
      case 0x87: for (let c = 0; c < 4; c++) setU(c, sb[c] ? Math.clz32(sb[c]) : 0xffffffff, intF(0, c)); break;
      case 0x88: for (let c = 0; c < 4; c++) setU(c, sb[c] ? 31 - Math.clz32(sb[c] & -sb[c]) : 0xffffffff, intF(0, c)); break;
      case 0x89: for (let c = 0; c < 4; c++) { const v = sb[c] | 0, u = v < 0 ? ~v : v; setU(c, u ? Math.clz32(u) : 0xffffffff, intF(0, c)); } break;
      case 0x8a: case 0x8b: for (let c = 0; c < 4; c++) { // ubfe, ibfe: width, offset, value
        const wd = sb[c] & 31, of = sb[4 + c] & 31, v = sb[8 + c], f = intF(0, c) | intF(1, c) | intF(2, c);
        let r;
        if (wd === 0) r = 0; else if (wd + of < 32) r = op === 0x8a ? (v << (32 - wd - of)) >>> (32 - wd) : (v << (32 - wd - of)) >> (32 - wd); else r = op === 0x8a ? v >>> of : (v | 0) >> of;
        setU(c, r, f);
      } break;
      case 0x8c: for (let c = 0; c < 4; c++) { const wd = sb[c] & 31, of = sb[4 + c] & 31, m = (((1 << wd) - 1) << of) >>> 0; setU(c, ((sb[8 + c] << of) & m) | (sb[12 + c] & ~m), intF(0, c) | intF(1, c) | intF(2, c) | intF(3, c)); } break;
      case 0x8d: for (let c = 0; c < 4; c++) { let v = sb[c], r = 0; for (let k = 0; k < 32; k++) { r = (r << 1) | (v & 1); v >>>= 1; } setU(c, r, intF(0, c)); } break;
      // ---- textures ----
      case 0x45: case 0x4a: case 0x49: case 0x48: case 0x47: case 0x46: { // sample, _b, _d, _l, _c_lz, _c
        const r = o[2], t = setup.tex[r.idx[0].imm], s = setup.samp[o[3].idx[0].imm], cmp = op === 0x46 || op === 0x47;
        if (!t || !s) { fillR(UNKNOWN); break; }
        let m = 0, ef = 0;
        if (op === 0x48) { m = level(t, fx(3, 0), fe(3, 0)); ef = gv(3, 0); }
        else if ((op === 0x45 || op === 0x4a || op === 0x49 || op === 0x46) && t.levels.length > 1) m = -1;   // (an implicit level: only of one level here)
        if (m < 0) { fillR(UNKNOWN); break; }
        const f = sampleAt(t, s, 0, m, offsets(i)) | ef;
        if (f & UNKNOWN) { fillR(f); break; }
        if (cmp) { // compared with the reference (source 4), to every component
          const ref = fx(3, 0), e = fe(3, 0), d = asF(rb[0]); let g = f | gv(3, 0);
          if (Math.abs(ref - d) <= 2 * e + 2 ** -16 || ref !== ref) g |= UNKNOWN;
          setF(0, COMPARE[s.compare || 'never'](ref, d) ? 1 : 0, 0, g);
          store(o[0], l, 1, i.sat); return;
        }
        for (let c = 0; c < 4; c++) rf[c] |= f;
        rswz(r); break;
      }
      case 0x6d: case 0x7e: case 0x7f: case 0x80: { // gather4, _c, _po, _po_c
        const po = op === 0x7f || op === 0x80, c = op === 0x7e || op === 0x80, at = po ? 3 : 2, r = o[at], t = setup.tex[r.idx[0].imm], s = setup.samp[o[at + 1].idx[0].imm];
        if (!t || !s) { fillR(UNKNOWN); break; }
        const by = po ? [0, 1].map((k) => (sb[4 + k] << 26) >> 26) : offsets(i), k = po ? 4 : 3;
        const f = gather(t, s, 0, by, o[at + 1].swz[0], c ? { ref: fx(k, 0), e: fe(k, 0), f: gv(k, 0) } : null) | (po ? intF(1, 0) | intF(1, 1) : 0);
        if (f & UNKNOWN) { fillR(f); break; }
        for (let j = 0; j < 4; j++) rf[j] |= f;
        rswz(r); break;
      }
      case 0x6e: { // sample_pos (texture, sample): from the pixel's centre, in the standard pattern
        const t = setup.tex[o[1].idx[0].imm], at = t?.samples === 4 ? [[-2, -6], [6, -2], [-6, 2], [2, 6]][sb[4]] : null, f = t ? intF(1, 0) : UNKNOWN;
        for (let c = 0; c < 4; c++) setF(c, at && c < 2 ? at[c] / 16 : 0, 0, f);
        rswz(o[1]); break;
      }
      case 0x6f: { const t = setup.tex[o[1].idx[0].imm], uint = (i.t >>> 11) & 3; for (let c = 0; c < 4; c++) { const v = c ? 0 : t.samples; if (uint) setU(c, v, 0); else setF(c, v, 0, 0); } rswz(o[1]); break; }   // sample_info: the count
      case 0x2d: { // ld: integer coordinates, the level in the last
        const r = o[2], t = setup.tex[r.idx[0].imm];
        if (p.tex[r.idx[0].imm]?.dim === 1) { // (a typed buffer: as many words as its view's format has; 0 and, for the fourth, 1 in place of the others)
          const m = memOf(r), w = wordAt(m, 0); for (let c = 0; c < 4; c++) { const x = c < m.typed ? memRead(m, w + c, l) : { b: c === 3 ? m.one : 0, e: 0, f: w !== w ? UNKNOWN : 0 }; rb[c] = x.b; re[c] = x.e; rf[c] = x.f; }
          rswz(r); break;
        }
        if (!t) { fillR(UNKNOWN); break; }
        let f = gv(0, 0) | gv(0, 1) | gv(0, 2) | gv(0, 3) | (se[0] || se[1] || se[2] || se[3] ? UNKNOWN : 0);
        const off = offsets(i), x = (sb[0] | 0) + off[0], y = (sb[1] | 0) + off[1];
        const a3 = t.dim === 'tex3d' || t.dim === 'tex2darray', z = a3 ? (sb[2] | 0) + (t.dim === 'tex3d' ? off[2] : 0) : 0, m = sb[3] | 0;
        const lv = t.levels[m];
        const yy = t.dim === 'tex1d' ? 0 : y;
        if (!lv || x < 0 || yy < 0 || z < 0 || x >= lv.w || yy >= lv.h || z >= (t.dim === 'tex2darray' ? t.layers : lv.d)) { fillR(f | LDOOB | UNKNOWN); break; }
        texel(t, m, x, yy, z); for (let c = 0; c < 4; c++) rf[c] |= f;
        rswz(r); break;
      }
      case 0x2e: { // ld_ms: integer coordinates, the sample
        const r = o[2], t = setup.tex[r.idx[0].imm]; if (!t) { fillR(UNKNOWN); break; }
        const f = intF(0, 0) | intF(0, 1) | intF(2, 0), off = offsets(i), x = (sb[0] | 0) + off[0], y = (sb[1] | 0) + off[1], n = sb[8], lv = t.levels[0];
        if (x < 0 || y < 0 || x >= lv.w || y >= lv.h || n >= t.samples) { fillR(f | LDOOB | UNKNOWN); break; }
        texel(t, 0, x, y, n); for (let c = 0; c < 4; c++) rf[c] |= f;
        rswz(r); break;
      }
      case 0x3d: { // resinfo: width, height, depth or layers, levels at level src0
        // (an unordered access view has one level, and gives 0 past it, as WGSL's test there does)
        const r = o[2], u = r.type === 30 ? memOf(r) : null, t = u ? { dim: { '1d': 'tex1d', '2d': 'tex2d', '3d': 'tex3d', '2d_array': 'tex2darray' }[u.image], layers: u.d0, levels: [{ w: u.w0, h: u.h0, d: u.d0 }] } : setup.tex[r.idx[0].imm]; if (!t) { fillR(UNKNOWN); break; }
        const m = sb[0], mode = (i.t >>> 11) & 3, f = intF(0, 0); const lv = t.levels[t.samples ? 0 : m];
        const n = t.levels.length;
        let v;
        if (!lv) v = [0, 0, 0, n];
        else v = t.dim === 'tex1d' ? [lv.w, 0, 0, n] : t.dim === 'tex3d' ? [lv.w, lv.h, lv.d, n] : t.dim === 'tex2darray' ? [lv.w, lv.h, t.layers, n] : t.dim === 'cube' ? [lv.w, lv.h, t.layers > 6 ? t.layers / 6 : 0, n] : [lv.w, lv.h, 0, n];
        const g = f | (lv || (u && mode !== 1) ? 0 : RESOOB | UNKNOWN);
        for (let c = 0; c < 4; c++) {
          if (mode === 2) setU(c, v[c], g);
          else if (mode === 1) setF(c, c < 3 ? fr(1 / v[c]) : v[c], c < 3 ? ulp(fr(1 / v[c])) * 2.5 : 0, g);
          else setF(c, v[c], 0, g);
        }
        rswz(r); break;
      }
      // ---- buffers, thread group memory, storage textures ----
      case 0xa5: case 0xa7: { // ld_raw (offset, buffer), ld_structured (index, offset, buffer)
        const r = o[op === 0xa7 ? 3 : 2], m = memOf(r), w = wordAt(m, 0);
        if (w !== w) { fillR(UNKNOWN); break; }
        for (let c = 0; c < 4; c++) if (o[0].mask & (1 << c)) { const x = memRead(m, w + r.swz[c], l); rb[c] = x.b; re[c] = x.e; rf[c] = x.f; }
        break;
      }
      case 0xa6: case 0xa8: { // store_raw (offset, value), store_structured (index, offset, value)
        const m = memOf(o[0]), w = wordAt(m, 0), v = op === 0xa8 ? 2 : 1;
        if (w !== w) { m.lost = true; return; }
        let k = 0; for (let c = 0; c < 4; c++) if (o[0].mask & (1 << c)) memWrite(m, w + k++, l, sb[v * 4 + c], se[v * 4 + c], sf[v * 4 + c]);
        return;
      }
      case 0xa3: { // ld_uav_typed (coordinates, view); the components a view of one has not are its format's
        const m = memOf(o[2]), w = placeOf(m, 0), n = m.image ? m.comps : m.typed;
        for (let c = 0; c < 4; c++) { if (c < n) { const x = memRead(m, w < 0 ? -1 : w + c, l); rb[c] = x.b; re[c] = x.e; rf[c] = x.f; } else { rb[c] = c === 3 ? m.one : 0; re[c] = 0; rf[c] = w !== w ? UNKNOWN : 0; } }
        rswz(o[2]); break;
      }
      case 0xa4: { // store_uav_typed (coordinates, value)
        const m = memOf(o[0]), w = placeOf(m, 0);
        if (w !== w) { m.lost = true; return; }
        if (m.image && w < 0) return;
        for (let c = 0; c < (m.image ? m.comps : m.typed); c++) memWrite(m, w + c, l, sb[4 + c], se[4 + c], sf[4 + c]);
        return;
      }
      case 0x79: { const m = memOf(o[1]); setU(0, m.typed ? m.b.length / m.typed : m.stride ? m.b.length / (m.stride >>> 2) : m.b.length * 4, 0); store(o[0], l, 1, false); return; }   // bufinfo: bytes of a raw buffer, else elements
      default: throw new Error(`opcode 0x${op.toString(16)} is not run`);
    }
    store(o[0], l, 4, i.sat);
  }

  // ---- what each lane gave ----
  const out = [];
  for (let l = 0; l < L; l++) {
    const regs = {};
    for (let r = 0; r < nOut; r++) { const k = (l * nOut + r) * 4; regs[r] = { bits: O.b.slice(k, k + 4), err: O.e.slice(k, k + 4), flg: O.f.slice(k, k + 4) }; }
    out.push({ o: regs, depth: { bits: D.b[l * 4], err: D.e[l * 4], flg: D.f[l * 4] | flow[l] }, discard: discU[l] ? UNKNOWN : !!disc[l], unknown: !!lost[l], flow: flow[l] & ~UNKNOWN });
  }
  for (const m of Object.values(mem)) if (m.written && (poison || m.lost)) for (let i = 0; i < m.f.length; i++) m.f[i] |= UNKNOWN;
  return { lanes: out, mem, runaway: false, note };
}

// half floats (f32tof16: round to nearest even; f16tof32)
function f16(x) {
  if (x !== x) return 0x7e00;
  const s = x < 0 || Object.is(x, -0) ? 0x8000 : 0; x = Math.abs(x);
  if (x >= 65520) return s | 0x7c00;
  if (x < 2 ** -24 / 2) return s;
  if (x < 2 ** -14) return s | rneInt(x / 2 ** -24);
  const e = Math.floor(Math.log2(x)), m = rneInt((x / 2 ** e - 1) * 1024);
  return m === 1024 ? s | ((e + 16) << 10) : s | ((e + 15) << 10) | m;
}
const rneInt = (x) => { const f = Math.floor(x), d = x - f; return d > 0.5 || (d === 0.5 && f % 2) ? f + 1 : f; };
function unf16(h) {
  const s = h & 0x8000 ? -1 : 1, e = (h >>> 10) & 31, m = h & 1023;
  return e === 0 ? s * m * 2 ** -24 : e === 31 ? (m ? NaN : s * Infinity) : s * (1 + m / 1024) * 2 ** (e - 15);
}
export { f16, unf16, asF, asU };
