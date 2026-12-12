// SPDX-License-Identifier: GPL-2.0-or-later
// spirv-prep: what tools/shader-prep.mjs does to a Vulkan SPIR-V module around spirv-opt and naga, on the module's
// words (plain JavaScript, as dxbc2wgsl.js is, so that a back end could run it too). Three steps:
//   freeze(bytes, all)    spec constants naga cannot keep as WGSL overrides become constants: those an
//                         OpSpecConstantOp or an array length reads, and the workgroup size's (LocalSizeId, the
//                         WorkgroupSize built-in). all: every one (when naga refused the module with them kept).
//                         spirv-opt --fold-spec-const-op-composite then folds what reads them.
//   rewrite(bytes)        after spirv-opt --split-combined-image-sampler: the bindings (below), push constants as a
//                         read-only storage buffer, what naga refuses that is cheap to change (OpIsNan, OpIsInf, a
//                         write of gl_PointSize, a std140 array of scalars or 2-vectors in a uniform block); and what
//                         the JSON says.
//   finish(wgsl, info)    naga's WGSL with the y of the vertex position times the override pisco_ysign, and the JSON.
// Bindings (the DXIL scheme, so a back end resolves them against a root signature as it does a DXIL shader's): a
// descriptor (set s, binding b) is (space s, register b) of the class of its type, at @binding(b + 100 * s) of the
// class's group: a uniform buffer cbv @group(0), a sampled image, uniform texel buffer or input attachment srv
// @group(1), a sampler @group(2), a storage buffer, storage image or storage texel buffer uav @group(3). A combined
// image sampler is split by spirv-opt into an image (srv) and a sampler (sampler) at the same (s, b). Push constants:
// space 9, register 0, cbv, @group(0) @binding(900), as `var<storage, read>` (their offsets are std430's, which a
// WGSL uniform block cannot always have).
import { MODELS } from './spirv.js';

export const SET_STRIDE = 100, PUSH_SPACE = 9, PUSH_BINDING = 900;
const OP = { Name: 5, Extension: 10, Capability: 17, EntryPoint: 15, ExecutionMode: 16, TypeBool: 20, TypeInt: 21, TypeFloat: 22, TypeVector: 23, TypeImage: 25, TypeSampler: 26,
  TypeSampledImage: 27, TypeArray: 28, TypeRuntimeArray: 29, TypeStruct: 30, TypePointer: 32, ConstantTrue: 41, ConstantFalse: 42, Constant: 43,
  ConstantComposite: 44, SpecConstantTrue: 48, SpecConstantFalse: 49, SpecConstant: 50, SpecConstantComposite: 51, SpecConstantOp: 52,
  Function: 54, FunctionEnd: 56, FunctionCall: 57, Variable: 59, Load: 61, Store: 62, CopyMemory: 63, AccessChain: 65, InBoundsAccessChain: 66,
  Decorate: 71, MemberDecorate: 72, IsNan: 156, IsInf: 157, FUnordNotEqual: 183, ExecutionModeId: 331 };
const DEC = { SpecId: 1, Block: 2, BufferBlock: 3, ArrayStride: 6, BuiltIn: 11, NonWritable: 24, Location: 30, Binding: 33, DescriptorSet: 34 };
const SC = { UniformConstant: 0, Input: 1, Uniform: 2, Output: 3, PushConstant: 9, StorageBuffer: 12 };
const GROUP = { cbv: 0, srv: 1, sampler: 2, uav: 3 };
// DXIL's resource kinds, which the DXIL translations' JSON says (dxil2spv): the same numbers here
const RK = { tex1d: 1, tex2d: 2, tex2dms: 3, tex3d: 4, cube: 5, tex1darray: 6, tex2darray: 7, tex2dmsarray: 8, cubearray: 9, typed: 10, structured: 12, cbuffer: 13, sampler: 14 };

// ---- the module as instructions (arrays of words) ----
const opOf = (i) => i[0] & 0xFFFF;
const ins = (op, ...w) => [((w.length + 1) << 16) | op, ...w];
function parse(bytes) {
  if (bytes.length % 4) throw new Error('not a whole number of words');
  const w = new Uint32Array(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length)), insts = [];
  for (let o = 5; o < w.length;) { const n = w[o] >>> 16; if (!n || o + n > w.length) throw new Error(`a broken instruction at word ${o}`); insts.push(Array.from(w.subarray(o, o + n))); o += n; }
  return { header: Array.from(w.subarray(0, 5)), insts };
}
function emit(m) {
  const n = 5 + m.insts.reduce((a, i) => a + i.length, 0), w = new Uint32Array(n);
  w.set(m.header); let o = 5;
  for (const i of m.insts) { i[0] = ((i.length << 16) | opOf(i)) >>> 0; w.set(i, o); o += i.length; }
  return new Uint8Array(w.buffer);
}
const words = (str) => { const b = new TextEncoder().encode(str), w = new Uint32Array(Math.floor(b.length / 4) + 1); new Uint8Array(w.buffer).set(b); return Array.from(w); };
const literal = (i, k) => { let s = ''; for (; k < i.length; k++) { for (let b = 0; b < 4; b++) { const c = (i[k] >>> (8 * b)) & 0xFF; if (!c) return [s, k + 1]; s += String.fromCharCode(c); } } return [s, k]; };
// where an instruction's result id is (0: it has none that matters here)
const resultAt = (op) => ((op >= 19 && op <= 39) || op === 5341 || op === 11 || op === 7 ? 1 : (op >= 41 && op <= 52) || op === 54 || op === 59 ? 2 : 0);
function index(m) {
  const x = { names: new Map(), decos: new Map(), members: new Map(), defs: new Map(), entries: [], functions: new Map() };
  let fn = null;
  for (const i of m.insts) {
    const op = opOf(i), r = resultAt(op);
    if (r && !fn) x.defs.set(i[r], i);
    switch (op) {
    case OP.Name: x.names.set(i[1], literal(i, 2)[0]); break;
    case OP.EntryPoint: { const [name, k] = literal(i, 3); x.entries.push({ model: i[1], fn: i[2], name, iface: i.slice(k) }); break; }
    case OP.Decorate: { const l = x.decos.get(i[1]) || []; l.push(i); x.decos.set(i[1], l); break; }
    case OP.MemberDecorate: { const l = x.members.get(i[1]) || []; l.push(i); x.members.set(i[1], l); break; }
    case OP.Function: fn = { id: i[2], body: [] }; x.functions.set(i[2], fn); break;
    case OP.FunctionEnd: fn = null; break;
    default: if (fn) fn.body.push(i);
    }
  }
  return x;
}
const deco = (x, id, d) => (x.decos.get(id) || []).find((i) => i[2] === d);
const constValue = (x, id) => { const d = x.defs.get(id); return d && opOf(d) === OP.Constant ? d[3] : undefined; };
const ptee = (x, ptr) => { const p = x.defs.get(ptr); return p && opOf(p) === OP.TypePointer ? p[3] : undefined; };
// the global variables a function reads or writes, through the functions it calls (the operand words that name one)
function uses(x, fnId, seen = new Set()) {
  const out = new Set(); if (seen.has(fnId)) return out; seen.add(fnId);
  const f = x.functions.get(fnId); if (!f) return out;
  for (const i of f.body) {
    if (opOf(i) === 8) continue;   // OpLine: literals only
    for (let k = 1; k < i.length; k++) { const d = x.defs.get(i[k]); if (d && opOf(d) === OP.Variable) out.add(i[k]); }
    if (opOf(i) === OP.FunctionCall) for (const v of uses(x, i[3], seen)) out.add(v);
  }
  return out;
}

// ---- step 1: spec constants frozen to their defaults ----
const SPEC = new Set([OP.SpecConstantTrue, OP.SpecConstantFalse, OP.SpecConstant]);
export function freeze(bytes, all = false) {
  const m = parse(bytes), x = index(m), want = new Set();
  const visit = (id) => {
    const d = x.defs.get(id); if (!d) return; const op = opOf(d);
    if (SPEC.has(op)) want.add(id);
    else if (op === OP.SpecConstantComposite) for (let k = 3; k < d.length; k++) visit(d[k]);
    else if (op === OP.SpecConstantOp) for (let k = 4; k < d.length; k++) visit(d[k]);
  };
  for (const [id, d] of x.defs) {
    const op = opOf(d);
    if (all && SPEC.has(op)) want.add(id);
    if (op === OP.SpecConstantOp) visit(id);
    if (op === OP.TypeArray) visit(d[3]);
    if (deco(x, id, DEC.BuiltIn)?.[3] === 25) visit(id);   // WorkgroupSize
  }
  for (const i of m.insts) if (opOf(i) === OP.ExecutionModeId && i[2] === 38) for (let k = 3; k < i.length; k++) visit(i[k]);   // LocalSizeId
  if (!want.size) return { bytes, frozen: [], fold: false };
  const frozen = [];
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Decorate && i[2] === DEC.SpecId && want.has(i[1])));
  let fold = false;
  for (const i of m.insts) {
    const op = opOf(i);
    if (SPEC.has(op) && want.has(i[2])) {
      const spec = deco(x, i[2], DEC.SpecId)?.[3], type = typeName(x, i[1]);
      frozen.push({ id: spec, type, bits: op === OP.SpecConstant ? i[3] >>> 0 : op === OP.SpecConstantTrue ? 1 : 0 });
      i[0] = { [OP.SpecConstant]: OP.Constant, [OP.SpecConstantTrue]: OP.ConstantTrue, [OP.SpecConstantFalse]: OP.ConstantFalse }[op];
    } else if (op === OP.SpecConstantComposite || op === OP.SpecConstantOp) fold = true;
  }
  frozen.sort((a, b) => a.id - b.id);
  return { bytes: emit(m), frozen, fold };
}
// a scalar type as WGSL names it (an override's type)
function typeName(x, t) {
  const d = x.defs.get(t); if (!d) return '?';
  switch (opOf(d)) {
  case OP.TypeBool: return 'bool';
  case OP.TypeInt: return d[2] === 32 ? (d[3] ? 'i32' : 'u32') : `${d[3] ? 'i' : 'u'}${d[2]}`;
  case OP.TypeFloat: return `f${d[2]}`;
  default: return '?';
  }
}

// ---- step 2: bindings, push constants, and what naga refuses ----
export function rewrite(bytes) {
  const m = parse(bytes); order(m); let x = index(m);
  const fixes = [];
  // the workgroup size: a WorkgroupSize constant (frozen by step 1) says it over LocalSize; LocalSizeId becomes LocalSize
  const wgConst = [...x.defs.keys()].find((id) => deco(x, id, DEC.BuiltIn)?.[3] === 25);
  const wg = wgConst && opOf(x.defs.get(wgConst)) === OP.ConstantComposite ? x.defs.get(wgConst).slice(3).map((c) => constValue(x, c)) : null;
  for (let k = 0; k < m.insts.length; k++) {
    const i = m.insts[k];
    if (opOf(i) === OP.ExecutionModeId && i[2] === 38) {
      const v = i.slice(3).map((c) => constValue(x, c));
      if (v.some((n) => n === undefined)) throw new Error('a LocalSizeId that is no constant');
      m.insts[k] = ins(OP.ExecutionMode, i[1], 17, ...(wg || v));
    } else if (opOf(i) === OP.ExecutionMode && i[2] === 17 && wg && wg.every((n) => n !== undefined)) i.splice(3, 3, ...wg);
  }
  // resources
  const resources = new Map(), decorate = [];
  let pushVars = 0;
  const strip = (t) => { let count = 1; for (;;) { const d = x.defs.get(t); if (d && opOf(d) === OP.TypeArray) { count *= constValue(x, d[3]) ?? 1; t = d[2]; } else if (d && opOf(d) === OP.TypeRuntimeArray) { count = 0; t = d[2]; } else return [t, count]; } };
  const imageKind = (d) => {
    const [dim, arrayed, ms] = [d[3], d[5], d[6]];
    if (dim === 5) return RK.typed;
    if (dim === 6) return RK.tex2d;
    return [[arrayed ? RK.tex1darray : RK.tex1d], [ms ? (arrayed ? RK.tex2dmsarray : RK.tex2dms) : arrayed ? RK.tex2darray : RK.tex2d], [RK.tex3d], [arrayed ? RK.cubearray : RK.cube], [RK.tex2d]][dim]?.[0] ?? 0;
  };
  for (const i of m.insts) {
    if (opOf(i) !== OP.Variable || x.functions.has(i[2])) continue;
    const id = i[2], sc = i[3];
    if (![SC.UniformConstant, SC.Uniform, SC.PushConstant, SC.StorageBuffer].includes(sc)) continue;
    const [t, count] = strip(ptee(x, i[1])), d = x.defs.get(t), op = d && opOf(d);
    let kind, rk;
    if (sc === SC.PushConstant) {
      i[3] = SC.StorageBuffer; pushVars++;
      for (const p of m.insts) if (opOf(p) === OP.TypePointer && p[2] === SC.PushConstant) p[2] = SC.StorageBuffer;
      for (const dd of [...(x.decos.get(id) || [])]) if (dd[2] === DEC.DescriptorSet || dd[2] === DEC.Binding) m.insts.splice(m.insts.indexOf(dd), 1);
      decorate.push(ins(OP.Decorate, id, DEC.DescriptorSet, GROUP.cbv), ins(OP.Decorate, id, DEC.Binding, PUSH_BINDING), ins(OP.Decorate, id, DEC.NonWritable));
      resources.set(`0/${PUSH_BINDING}`, { kind: 'cbv', space: PUSH_SPACE, register: 0, count: 1, resourceKind: RK.cbuffer, group: GROUP.cbv, binding: PUSH_BINDING, push: true, id });
      continue;
    }
    if (sc === SC.Uniform) { kind = deco(x, t, DEC.BufferBlock) ? 'uav' : 'cbv'; rk = kind === 'cbv' ? RK.cbuffer : RK.structured; }
    else if (sc === SC.StorageBuffer) { kind = 'uav'; rk = RK.structured; }
    else if (op === OP.TypeImage) { kind = d[7] === 2 ? 'uav' : 'srv'; rk = imageKind(d); }
    else if (op === OP.TypeSampler) { kind = 'sampler'; rk = RK.sampler; }
    else if (op === OP.TypeSampledImage) throw new Error(`combined image sampler ${x.names.get(id) || id} was not split (spirv-opt --split-combined-image-sampler)`);
    else throw new Error(`a resource of a kind WebGPU has none of (${x.names.get(id) || `%${id}`}, type op ${op})`);
    const set = deco(x, id, DEC.DescriptorSet), bind = deco(x, id, DEC.Binding);
    const s = set ? set[3] : 0, b = bind ? bind[3] : 0;
    if (s >= PUSH_SPACE || b >= SET_STRIDE) throw new Error(`descriptor set ${s} binding ${b} of ${x.names.get(id) || `%${id}`}: outside the scheme (sets 0 to 8, bindings 0 to 99)`);
    const group = GROUP[kind], binding = b + SET_STRIDE * s;
    if (set) set[3] = group; else decorate.push(ins(OP.Decorate, id, DEC.DescriptorSet, group));
    if (bind) bind[3] = binding; else decorate.push(ins(OP.Decorate, id, DEC.Binding, binding));
    resources.set(`${group}/${binding}`, { kind, space: s, register: b, count, resourceKind: rk, group, binding, id });
  }
  // (StorageBuffer is SPIR-V 1.3's; before, an extension's)
  if (pushVars && m.header[1] < 0x10300 && !m.insts.some((i) => opOf(i) === OP.Extension && literal(i, 1)[0] === 'SPV_KHR_storage_buffer_storage_class')) {
    const k = m.insts.findIndex((i) => opOf(i) !== OP.Capability);
    m.insts.splice(k, 0, ins(OP.Extension, ...words('SPV_KHR_storage_buffer_storage_class')));
  }
  if (pushVars > 1) fixes.push(`${pushVars} push constant blocks, all at @binding(${PUSH_BINDING})`);
  // OpIsNan x  ->  OpFUnordNotEqual x x;  OpIsInf x  ->  x == x && x - x != x - x (infinity less itself is NaN)
  const typeOf = new Map();
  for (const f of x.functions.values()) for (const i of f.body) if (i.length > 2 && !typeOf.has(i[2])) typeOf.set(i[2], i[1]);   // (a definition comes before its uses but OpPhi's)
  for (const [, d] of x.defs) if (resultAt(opOf(d)) === 2) typeOf.set(d[2], d[1]);
  for (let k = 0; k < m.insts.length; k++) {
    const i = m.insts[k], op = opOf(i);
    if (op === OP.IsNan) { m.insts[k] = ins(OP.FUnordNotEqual, i[1], i[2], i[3], i[3]); if (!fixes.includes('isnan')) fixes.push('isnan'); }
    else if (op === OP.IsInf) {
      const t = typeOf.get(i[3]); if (t === undefined) throw new Error('an OpIsInf of a value of no known type');
      const d = m.header[3]++, e = m.header[3]++, u = m.header[3]++;
      m.insts.splice(k, 1, ins(131, t, d, i[3], i[3]), ins(180, i[1], e, i[3], i[3]), ins(OP.FUnordNotEqual, i[1], u, d, d), ins(167, i[1], i[2], e, u));
      k += 3; if (!fixes.includes('isinf')) fixes.push('isinf');
    }
  }
  // a write of gl_PointSize (WebGPU has none: points are one pixel) goes
  const pointSize = new Set(), psMember = new Map();
  for (const [id, l] of x.decos) if (l.some((d) => d[2] === DEC.BuiltIn && d[3] === 1)) pointSize.add(id);
  for (const [id, l] of x.members) for (const d of l) if (d[3] === DEC.BuiltIn && d[4] === 1) psMember.set(id, d[2]);
  if (pointSize.size || psMember.size) {
    const ptrs = new Set(pointSize);
    for (const i of m.insts) {
      if (opOf(i) !== OP.AccessChain && opOf(i) !== OP.InBoundsAccessChain) continue;
      const base = x.defs.get(i[3]); if (!base || opOf(base) !== OP.Variable || base[3] !== SC.Output) continue;
      const st = strip(ptee(x, base[1]))[0], mem = psMember.get(st);
      if (mem === undefined) continue;
      // (gl_PerVertex, or gl_out[] of an array of them: the member's index is the one after the arrays' indices, and
      // only a chain that stops there points at the point size: gl_ClipDistance[1] ends in a 1 too)
      let depth = 0;
      for (let t = ptee(x, base[1]), d = x.defs.get(t); d && (opOf(d) === OP.TypeArray || opOf(d) === OP.TypeRuntimeArray); t = d[2], d = x.defs.get(t)) depth++;
      if (i.length === 5 + depth && constValue(x, i[4 + depth]) === mem) ptrs.add(i[2]);
    }
    // (the stores go, and the access chains that only they used: naga refuses the built-in where any is)
    const before = m.insts.length;
    m.insts = m.insts.filter((i) => !(opOf(i) === OP.Store && ptrs.has(i[1])));
    const named = new Set(), chain = (i) => opOf(i) === OP.AccessChain || opOf(i) === OP.InBoundsAccessChain;
    for (const i of m.insts) for (let k = 1; k < i.length; k++) if (ptrs.has(i[k]) && !(chain(i) && k === 2)) named.add(i[k]);
    m.insts = m.insts.filter((i) => !(chain(i) && ptrs.has(i[2]) && !named.has(i[2])));
    // (a variable of its own that nothing reads now: out of the entry points' interfaces, without its decorations)
    // (read: named by an instruction of a function, OpLine's literals aside)
    const named2 = new Set(), kept = new Set(m.insts);
    for (const f of x.functions.values()) for (const i of f.body) if (kept.has(i) && opOf(i) !== 8) for (let k = 1; k < i.length; k++) if (pointSize.has(i[k])) named2.add(i[k]);
    for (const v of pointSize) {
      if (named2.has(v)) continue;
      m.insts = m.insts.filter((i) => !(opOf(i) === OP.Decorate && i[1] === v));
      for (const i of m.insts) if (opOf(i) === OP.EntryPoint) { const k = literal(i, 3)[1]; const rest = i.slice(k).filter((id) => id !== v); i.splice(k, i.length - k, ...rest); }
    }
    if (m.insts.length < before) fixes.push('pointsize');
  }
  // std140 arrays of scalars and 2-vectors (stride 16) in uniform blocks: WGSL's uniform layout has no such array, and
  // naga writes one of stride 4. Their element becomes a 4-vector, and each access to one an access to its first
  // components (a whole array read at once is refused)
  x = index(m);
  const std140 = std140Arrays(m, x, resources);
  if (std140) fixes.push(std140);
  for (const i of decorate) m.insts.splice(firstDecorate(m), 0, i);
  x = index(m);
  // what the JSON says of the module
  const entries = x.entries.map((e) => ({ name: e.name, stage: MODELS[e.model] === 'fragment' ? 'pixel' : MODELS[e.model] || 'other', model: e.model, uses: uses(x, e.fn) }));
  const inputs = [];
  for (const e of x.entries) {
    if (e.model !== 0) continue;
    for (const v of e.iface) {
      const d = x.defs.get(v); if (!d || opOf(d) !== OP.Variable || d[3] !== SC.Input) continue;
      const loc = deco(x, v, DEC.Location); if (!loc || inputs.some((n) => n.location === loc[3])) continue;
      inputs.push({ semantic: 'LOC', index: loc[3], location: loc[3] });
    }
  }
  inputs.sort((a, b) => a.location - b.location);
  const specs = [];
  for (const [id, d] of x.defs) {
    const op = opOf(d), spec = deco(x, id, DEC.SpecId)?.[3];
    if (SPEC.has(op) && spec !== undefined) specs.push({ id: spec, type: typeName(x, d[1]), bits: op === OP.SpecConstant ? d[3] >>> 0 : op === OP.SpecConstantTrue ? 1 : 0 });
  }
  specs.sort((a, b) => a.id - b.id);
  return { bytes: emit(m), info: { entries, inputs, resources, specs, fixes } };
}
// Types, constants and global variables in an order where each comes after what it names (spirv-opt's
// --split-combined-image-sampler declares the sampler's variable before an existing pointer type it uses, which
// spirv-val and naga refuse): a stable sort, so a module in order stays as it is
const DEPS = { 23: [2], 24: [2], 25: [2], 27: [2], 28: [2, 3], 29: [2], 30: [2, -1], 32: [3], 33: [2, -1], 41: [1], 42: [1], 43: [1], 48: [1], 49: [1], 50: [1],
  44: [1, 3, -1], 51: [1, 3, -1], 52: [1, 4, -1], 59: [1, 4], 1: [1] };   // word indexes of ids; -1: and every word after
function order(m) {
  const first = m.insts.findIndex((i) => opOf(i) >= 19 && opOf(i) <= 39), end = m.insts.findIndex((i) => opOf(i) === OP.Function);
  if (first < 0) return;
  const stop = end < 0 ? m.insts.length : end, part = m.insts.slice(first, stop), defined = new Set(part.map((i) => { const r = resultAt(opOf(i)) || (opOf(i) === 1 ? 2 : 0); return r ? i[r] : -1; }));
  const deps = (i) => { const d = DEPS[opOf(i)] || [], out = []; for (let j = 0; j < d.length; j++) { if (d[j] < 0) { for (let k = d[j - 1] + 1; k < i.length; k++) out.push(i[k]); } else if (d[j] < i.length) out.push(i[d[j]]); } return out.filter((id) => defined.has(id)); };
  const done = new Set(), out = [], pending = [];
  const put = (i) => { out.push(i); const r = resultAt(opOf(i)) || (opOf(i) === 1 ? 2 : 0); if (r) done.add(i[r]); };
  for (const i of part) {
    if (!deps(i).every((id) => done.has(id))) { pending.push(i); continue; }
    put(i);
    for (let again = true; again;) { again = false; for (let k = 0; k < pending.length; k++) if (deps(pending[k]).every((id) => done.has(id))) { put(pending.splice(k, 1)[0]); again = true; break; } }
  }
  m.insts.splice(first, part.length, ...out, ...pending);
}
const firstDecorate = (m) => { const k = m.insts.findIndex((i) => opOf(i) === OP.Decorate || opOf(i) === OP.MemberDecorate); return k < 0 ? m.insts.findIndex((i) => resultAt(opOf(i)) === 1 && opOf(i) >= 19) : k; };

function std140Arrays(m, x, resources) {
  // the arrays: in a struct reached from a uniform block, ArrayStride 16, element a 32-bit scalar or 2-vector
  const arrays = new Map();   // array type -> its old element type
  const seen = new Set();
  const walk = (t) => {
    if (seen.has(t)) return; seen.add(t);
    const d = x.defs.get(t); if (!d) return;
    if (opOf(d) === OP.TypeStruct) for (let k = 2; k < d.length; k++) walk(d[k]);
    else if (opOf(d) === OP.TypeArray) {
      const e = x.defs.get(d[2]), stride = deco(x, t, DEC.ArrayStride)?.[3];
      const small = e && (((opOf(e) === OP.TypeFloat || opOf(e) === OP.TypeInt) && e[2] === 32) || (opOf(e) === OP.TypeVector && e[3] === 2 && x.defs.get(e[2])?.[2] === 32));
      if (stride === 16 && small) arrays.set(t, d[2]); else walk(d[2]);
    }
  };
  for (const r of resources.values()) if (r.kind === 'cbv' && !r.push) walk(ptee(x, x.defs.get(r.id)[1]));
  if (!arrays.size) return null;
  let bound = m.header[3];
  const find = (f) => [...x.defs].find(([, d]) => f(d))?.[0];
  // (a new type or constant goes right after what it is made of: SPIR-V declares before it uses)
  const after = (id, i) => { const k = m.insts.indexOf(x.defs.get(id)); m.insts.splice(k + 1, 0, i); x.defs.set(resultAt(opOf(i)) === 1 ? i[1] : i[2], i); return i; };
  const scalarOf = (t) => { const e = x.defs.get(t); return opOf(e) === OP.TypeVector ? e[2] : t; };
  const vec4Of = (s) => find((d) => opOf(d) === OP.TypeVector && d[2] === s && d[3] === 4) ?? after(s, ins(OP.TypeVector, bound++, s, 4))[1];
  const ptrTo = (t) => find((d) => opOf(d) === OP.TypePointer && d[2] === SC.Uniform && d[3] === t) ?? after(t, ins(OP.TypePointer, bound++, SC.Uniform, t))[1];
  let int0 = null;
  const zero = () => {
    if (int0) return int0;
    let t = find((d) => opOf(d) === OP.TypeInt && d[2] === 32);
    if (!t) { t = bound++; m.insts.splice(firstType(m), 0, ins(OP.TypeInt, t, 32, 1)); x.defs.set(t, m.insts[firstType(m)]); }
    return (int0 = find((d) => opOf(d) === OP.Constant && d[1] === t && d[3] === 0) ?? after(t, ins(OP.Constant, t, bound++, 0))[2]);
  };
  for (const [arr, el] of arrays) {
    const v4 = vec4Of(scalarOf(el)), d = x.defs.get(arr);
    // (the vector must come before the array: moved there when it was declared after it)
    if (m.insts.indexOf(x.defs.get(v4)) > m.insts.indexOf(d)) { m.insts.splice(m.insts.indexOf(x.defs.get(v4)), 1); m.insts.splice(m.insts.indexOf(d), 0, x.defs.get(v4)); }
    d[2] = v4;
  }
  // accesses: a chain that ends at a scalar element gets a last index 0 (the 4-vector's x); one that ends at a 2-vector
  // element points at the 4-vector, and each load through it takes .xy (an OpVectorShuffle after it); one through an
  // element to a component is the same component of the 4-vector. Pointees are followed through chains of chains
  const pointee = new Map();   // pointer id -> the type it points at, as before (old element types)
  for (const [id, d] of x.defs) if (opOf(d) === OP.Variable) pointee.set(id, ptee(x, d[1]));
  const member = (t, idx) => { const d = x.defs.get(t); return opOf(d) === OP.TypeStruct ? d[2 + constValue(x, idx)] : arrays.get(t) ?? d[2]; };
  const wide = new Set(), loads = [];   // pointers to a 2-vector element, now to a 4-vector; the loads through them
  let bad = null;
  for (const f of x.functions.values()) for (const i of f.body) {
    const op = opOf(i);
    if (op === OP.AccessChain || op === OP.InBoundsAccessChain) {
      let t = pointee.get(i[3]); if (t === undefined) continue;
      let ends = false;
      for (let k = 4; k < i.length; k++) { ends = arrays.has(t) && k === i.length - 1; t = member(t, i[k]); }
      if (ends && opOf(x.defs.get(t)) === OP.TypeVector) { i[1] = ptrTo(vec4Of(scalarOf(t))); wide.add(i[2]); }
      else if (ends) i.push(zero());
      pointee.set(i[2], t);
    } else if (op === OP.Load && wide.has(i[3])) loads.push(i);
    else {
      if (op === OP.Load || op === OP.CopyMemory) { const p = op === OP.Load ? i[3] : i[2], t = pointee.get(p); if (t !== undefined && holds(x, t, arrays)) bad ??= `a whole std140 array read at once (${x.names.get(p) || p})`; }
      for (let k = 1; k < i.length; k++) if (wide.has(i[k])) bad ??= `an element of a std140 array of 2-vectors used other than read (op ${op})`;
    }
  }
  for (const i of loads) {   // %r = OpLoad %v2 %p  ->  %n = OpLoad %v4 %p; %r = OpVectorShuffle %v2 %n %n 0 1
    const v2 = i[1], n = bound++, v4 = vec4Of(scalarOf(v2));
    m.insts.splice(m.insts.indexOf(i) + 1, 0, ins(79, v2, i[2], n, n, 0, 1));
    i[1] = v4; i[2] = n;
  }
  m.header[3] = bound;
  if (bad) throw new Error(bad);
  return `std140 arrays (${arrays.size})`;
}
const firstType = (m) => m.insts.findIndex((i) => opOf(i) >= 19 && opOf(i) <= 39);
// does type t hold one of the arrays (is one, or a struct or array with one inside)
function holds(x, t, arrays, seen = new Set()) {
  if (arrays.has(t)) return true; if (seen.has(t)) return false; seen.add(t);
  const d = x.defs.get(t); if (!d) return false;
  if (opOf(d) === OP.TypeStruct) for (let k = 2; k < d.length; k++) if (holds(x, d[k], arrays, seen)) return true;
  if (opOf(d) === OP.TypeArray || opOf(d) === OP.TypeRuntimeArray) return holds(x, d[2], arrays, seen);
  return false;
}
export const needsSplit = (bytes) => { const m = parse(bytes); return m.insts.some((i) => opOf(i) === OP.TypeSampledImage); };

// ---- step 3: the WGSL naga wrote, and the JSON ----
// naga makes y up (it negates the position's y, as Vulkan's clip space has y down): that negation becomes a product
// with the override pisco_ysign (-1 by default; +1 when the pipeline is drawn with a negative-height viewport, which the
// back end makes positive)
export const YSIGN = 'pisco_ysign';
export function finish(wgsl, info, frozen = []) {
  const fns = [...wgsl.matchAll(/@(vertex|fragment|compute)\b[^\n]*\s*fn\s+(\w+)\s*\(/g)].map((m) => ({ stage: m[1] === 'fragment' ? 'pixel' : m[1], wgsl: m[2] }));
  const entries = [];
  for (const e of info.entries) {
    if (!['vertex', 'pixel', 'compute'].includes(e.stage)) throw new Error(`a ${e.stage} entry point (${e.name}): WebGPU has only vertex, fragment and compute shaders`);
    // by name first (naga keeps an entry point's name, made a WGSL identifier), then in order: naga writes the entry
    // points in the order their functions are defined, which need not be OpEntryPoint's
    const id = String(e.name).replace(/[^A-Za-z0-9_]/g, '_');
    let k = fns.findIndex((f) => f.stage === e.stage && !f.taken && (f.wgsl === e.name || f.wgsl === id));
    if (k < 0) k = fns.findIndex((f) => f.stage === e.stage && !f.taken && f.wgsl.startsWith(`${id}_`));
    if (k < 0) k = fns.findIndex((f) => f.stage === e.stage && !f.taken);
    if (k < 0) throw new Error(`entry point ${e.name} is not in naga's WGSL`);
    fns[k].taken = true; entries.push({ name: e.name, stage: e.stage, wgsl: fns[k].wgsl, uses: e.uses });
  }
  let flips = 0;
  if (entries.some((e) => e.stage === 'vertex')) {
    wgsl = wgsl.replace(/(let (_e\d+) = ([\w.]+)\.y;\s*)\3\.y = -\(\2\);/g, (m, a, e, v) => { flips++; return `${a}${v}.y = (${e} * ${YSIGN});`; });
    // naga declares the position in its output struct, before the @vertex function
    const writes = /@builtin\(position\)/.test(wgsl);
    if (writes && !flips) throw new Error('the vertex position\'s y flip is not where naga writes it');
    const at = wgsl.match(/^(?:(?:enable|requires|diagnostic)[^\n]*\n|\s*\n)*/)[0].length;
    wgsl = `${wgsl.slice(0, at)}override ${YSIGN}: f32 = -1f;\n\n${wgsl.slice(at)}`;
  }
  // the resources each entry point uses (WebGPU's 'auto' layout has only those): declared in the WGSL, named again
  // past their declaration, and used by an entry point in the module
  const decl = new Map();
  for (const mm of wgsl.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var(?:<[^>]*>)?\s+(\w+)\s*:/g)) decl.set(`${mm[1]}/${mm[2]}`, mm[3]);
  const used = new Set(entries.flatMap((e) => [...e.uses]));
  const resources = [];
  for (const [key, r] of [...info.resources].sort(([, a], [, b]) => a.group - b.group || a.binding - b.binding)) {
    const name = decl.get(key); if (!name || !used.has(r.id)) continue;
    if ((wgsl.match(new RegExp(`\\b${name}\\b`, 'g')) || []).length < 2) continue;
    const { id, ...rest } = r; resources.push(rest);
  }
  const json = { spirv: 1, stage: entries[0].stage, entry: entries[0].wgsl, entries: entries.map(({ uses, ...e }) => e), inputs: info.inputs, resources };
  const wg = /@compute @workgroup_size\((\d+)(?:, (\d+))?(?:, (\d+))?\)/.exec(wgsl);
  if (wg) json.workgroup = [+wg[1], +(wg[2] || 1), +(wg[3] || 1)];
  if (flips) json.ysign = YSIGN;
  // spec constants: kept as overrides (@id(n) in the WGSL, given by a pipeline's specialization) or frozen
  const kept = new Set([...wgsl.matchAll(/@id\((\d+)\)\s*override/g)].map((mm) => +mm[1]));
  json.specs = info.specs.filter((s) => kept.has(s.id));
  json.frozen = frozen;   // (one naga left out of the WGSL, as nothing read it, is in neither)
  if (info.fixes.length) json.notes = info.fixes;
  return { wgsl, json };
}
