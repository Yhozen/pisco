// SPDX-License-Identifier: GPL-2.0-or-later
// spirv-prep: what tools/shader-prep.mjs does to a Vulkan SPIR-V module around spirv-opt and naga, on the module's
// words (plain JavaScript, as dxbc2wgsl.js is, so that a back end could run it too). Three steps:
//   freeze(bytes, all)    spec constants naga cannot keep as WGSL overrides become constants: those an array
//                         length or the workgroup size reads (LocalSizeId, the WorkgroupSize built-in), and an
//                         OpSpecConstantOp that is no 32-bit scalar sum of others. One that is becomes a spec
//                         constant of its own (an id from 60000) that finish() writes as an override initialised
//                         from the others. all: every one (when naga refused the module with them kept).
//                         spirv-opt --fold-spec-const-op-composite then folds what reads the frozen ones.
//   rewrite(bytes)        after spirv-opt --split-combined-image-sampler: the bindings (below), push constants as a
//                         read-only storage buffer, what naga refuses that is cheap to change (OpIsNan, OpIsInf, a
//                         logical and or or of vectors, a
//                         write of gl_PointSize, a std140 array of scalars or 2-vectors in a uniform block, a struct
//                         whose first member is past offset 0, an input attachment, a uniform texel buffer, an
//                         array of images or samplers); and what the JSON says.
//                         A variable that only ever holds one constant array is a table (constTables below).
//   finish(wgsl, info)    naga's WGSL with the y of the vertex position times the override pisco_ysign, the derived
//                         overrides, texel buffer reads by format, workgroupUniformLoad for a workgroup atomic
//                         whose value decides whether a barrier runs, each table a constant of the module, the check of where a
//                         derivative is taken off; and the JSON.
// Bindings (the DXIL scheme, so a back end resolves them against a root signature as it does a DXIL shader's): a
// descriptor (set s, binding b) is (space s, register b) of the class of its type, at @binding(b + 100 * s) of the
// class's group: a uniform buffer cbv @group(0), a sampled image, uniform texel buffer or input attachment srv
// @group(1), a sampler @group(2), a storage buffer, storage image or storage texel buffer uav @group(3). A combined
// image sampler is split by spirv-opt into an image (srv) and a sampler (sampler) at the same (s, b). Push constants:
// space 9, register 0, cbv, @group(0) @binding(900), as `var<storage, read>` (their offsets are std430's, which a
// WGSL uniform block cannot always have). An input attachment is a 2D image the shader fetches at its pixel (srv). A
// uniform texel buffer is a read-only storage buffer of words (srv), read by a function that decodes the texel by the
// override <name>_format (the DXGI format of the view, which the back end sets). An array of N images or samplers is
// N of them at registers b to b + N - 1: the first at the array's @binding, the others at 901 and up of the group. A
// storage buffer the shader never writes says so ("readonly" in the JSON): the back end does not read it back.
import { MODELS } from './spirv.js';
import { bufferPointers, rayQueries, raysOut, RK_STRUCTURE } from './spirv-rays.js';

export const SET_STRIDE = 100, PUSH_SPACE = 9, PUSH_BINDING = 900;
const OP = { Name: 5, Extension: 10, Capability: 17, EntryPoint: 15, ExecutionMode: 16, TypeBool: 20, TypeInt: 21, TypeFloat: 22, TypeVector: 23, TypeImage: 25, TypeSampler: 26,
  TypeSampledImage: 27, TypeArray: 28, TypeRuntimeArray: 29, TypeStruct: 30, TypePointer: 32, ConstantTrue: 41, ConstantFalse: 42, Constant: 43,
  ConstantComposite: 44, SpecConstantTrue: 48, SpecConstantFalse: 49, SpecConstant: 50, SpecConstantComposite: 51, SpecConstantOp: 52,
  Function: 54, FunctionEnd: 56, FunctionCall: 57, Variable: 59, Load: 61, Store: 62, CopyMemory: 63, AccessChain: 65, InBoundsAccessChain: 66,
  Decorate: 71, MemberDecorate: 72, IsNan: 156, IsInf: 157, LogicalOr: 166, LogicalAnd: 167, Select: 169, FUnordNotEqual: 183, ExecutionModeId: 331 };
const DEC = { SpecId: 1, Block: 2, BufferBlock: 3, ArrayStride: 6, BuiltIn: 11, NonWritable: 24, NonReadable: 25, Location: 30, Binding: 33, DescriptorSet: 34 };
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

// ---- step 1: spec constants frozen to their defaults, or made WGSL overrides ----
// naga has no OpSpecConstantOp. One of a scalar type whose operation WGSL has (vkQuake's IEqual, LogicalOr, Select on a
// float, IAdd) becomes a spec constant of its own (SpecId DERIVED_ID and up, its value at the defaults) that finish()
// writes as an override computed from the others: `override o: f32 = select(2f, 8f, scaled_lm);`, so a pipeline's
// specialization still decides it. One that sizes an array or the workgroup, or that WGSL cannot say, is frozen as
// before: its spec constants become constants and the operation its value (or spirv-opt folds it).
const SPEC = new Set([OP.SpecConstantTrue, OP.SpecConstantFalse, OP.SpecConstant]);
export const DERIVED_ID = 60000;
// SPIR-V opcode -> [WGSL operator or function, operand class]: 'u' unsigned ints, 's' signed, 'r' the result's type,
// 'b' bools, 'sel' Select, '1' one operand
const SPEC_OPS = {
  128: ['+', 'r'], 130: ['-', 'r'], 132: ['*', 'r'], 134: ['/', 'u'], 135: ['/', 's'], 137: ['%', 'u'], 138: ['%', 's'],
  194: ['>>', 'shu'], 195: ['>>', 'shs'], 196: ['<<', 'shr'], 197: ['|', 'r'], 198: ['^', 'r'], 199: ['&', 'r'], 200: ['~', '1r'], 126: ['-', '1s'],
  164: ['==', 'b'], 165: ['!=', 'b'], 166: ['||', 'b'], 167: ['&&', 'b'], 168: ['!', '1b'], 169: ['select', 'sel'],
  170: ['==', 'u'], 171: ['!=', 'u'], 172: ['>', 'u'], 173: ['>', 's'], 174: ['>=', 'u'], 175: ['>=', 's'], 176: ['<', 'u'], 177: ['<', 's'], 178: ['<=', 'u'], 179: ['<=', 's'],
};
// an operation's value at the operands' bits (32-bit ints and bools; Select takes any bits)
function evalOp(op, a, b, c) {
  const s = (v) => v | 0, u = (v) => v >>> 0, t = (v) => (v ? 1 : 0);
  switch (op) {
  case 128: return u(a + b); case 130: return u(a - b); case 132: return u(Math.imul(a, b));
  case 134: return b ? u(Math.floor(u(a) / u(b))) : 0; case 135: return b ? u(Math.trunc(s(a) / s(b))) : 0;
  case 137: return b ? u(u(a) % u(b)) : 0; case 138: return b ? u(s(a) % s(b)) : 0;
  case 194: return u(a) >>> (b & 31); case 195: return u(s(a) >> (b & 31)); case 196: return u(a << (b & 31));
  case 197: return u(a | b); case 198: return u(a ^ b); case 199: return u(a & b); case 200: return u(~a); case 126: return u(-s(a));
  case 164: return t(!!a === !!b); case 165: return t(!!a !== !!b); case 166: return t(a || b); case 167: return t(a && b); case 168: return t(!a);
  case 169: return a ? b : c;
  case 170: return t(u(a) === u(b)); case 171: return t(u(a) !== u(b)); case 172: return t(u(a) > u(b)); case 173: return t(s(a) > s(b));
  case 174: return t(u(a) >= u(b)); case 175: return t(s(a) >= s(b)); case 176: return t(u(a) < u(b)); case 177: return t(s(a) < s(b));
  case 178: return t(u(a) <= u(b)); case 179: return t(s(a) <= s(b));
  default: return undefined;
  }
}
// a scalar constant's bits (undefined: not a 32-bit-or-less scalar constant)
const scalarBits = (x, d) => {
  const op = opOf(d);
  if (op === OP.ConstantTrue || op === OP.SpecConstantTrue) return 1;
  if (op === OP.ConstantFalse || op === OP.SpecConstantFalse) return 0;
  if ((op === OP.Constant || op === OP.SpecConstant) && d.length === 4) return d[3] >>> 0;
  return undefined;
};
// GLSL.std.450's integer functions and the sign of what each takes: UMin, UMax, UClamp; SMin, SMax, SClamp
const EXT_SIGN = new Map([[38, 0], [41, 0], [44, 0], [39, 1], [42, 1], [45, 1]]);
export function freeze(bytes, all = false) {
  const m = parse(bytes), x = index(m), want = new Set();
  // (the spec constants and operations a value is made of)
  const visit = (id) => {
    const d = x.defs.get(id); if (!d) return; const op = opOf(d);
    if (SPEC.has(op)) want.add(id);
    else if (op === OP.SpecConstantComposite) for (let k = 3; k < d.length; k++) visit(d[k]);
    else if (op === OP.SpecConstantOp) { want.add(id); for (let k = 4; k < d.length; k++) visit(d[k]); }
  };
  // the operations a WGSL override can be: a scalar result of 32 bits or a bool, operands constants, spec constants
  // or such operations
  const scalarType = (t) => { const d = x.defs.get(t); return d && (opOf(d) === OP.TypeBool || ((opOf(d) === OP.TypeInt || opOf(d) === OP.TypeFloat) && d[2] <= 32)); };
  const derivable = new Set();
  for (const i of m.insts) {
    if (opOf(i) !== OP.SpecConstantOp) continue;
    const ok = SPEC_OPS[i[3]] && scalarType(i[1]) && i.slice(4).every((o) => { const d = x.defs.get(o); return d && (derivable.has(o) || (scalarBits(x, d) !== undefined && scalarType(d[1]))); });
    if (ok) derivable.add(i[2]); else visit(i[2]);
  }
  for (const [id, d] of x.defs) {
    const op = opOf(d);
    if (all && (SPEC.has(op) || op === OP.SpecConstantOp)) visit(id);
    if (op === OP.TypeArray) visit(d[3]);
    if (deco(x, id, DEC.BuiltIn)?.[3] === 25) visit(id);   // WorkgroupSize
  }
  for (const i of m.insts) if (opOf(i) === OP.ExecutionModeId && i[2] === 38) for (let k = 3; k < i.length; k++) visit(i[k]);   // LocalSizeId
  // values at the defaults, in the module's order (an operation's operands come before it)
  const val = new Map();
  for (const i of m.insts) {
    const r = resultAt(opOf(i)); if (r !== 2) continue;
    if (opOf(i) === OP.SpecConstantOp) { if (derivable.has(i[2])) val.set(i[2], evalOp(i[3], ...i.slice(4).map((o) => val.get(o)))); }
    else { const b = scalarBits(x, i); if (b !== undefined) val.set(i[2], b); }
  }
  const frozen = [], derived = [];
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Decorate && i[2] === DEC.SpecId && want.has(i[1])));
  let fold = false, next = DERIVED_ID;
  const asConstant = (i, bits) => {   // OpSpecConstantOp -> OpConstant (True, False) of its value
    const bool = opOf(x.defs.get(i[1])) === OP.TypeBool;
    i.splice(0, i.length, ...(bool ? ins(bits ? OP.ConstantTrue : OP.ConstantFalse, i[1], i[2]) : ins(OP.Constant, i[1], i[2], bits >>> 0)));
  };
  const decorate = [];
  for (const i of m.insts) {
    const op = opOf(i);
    if (SPEC.has(op) && want.has(i[2])) {
      const spec = deco(x, i[2], DEC.SpecId)?.[3], type = typeName(x, i[1]);
      frozen.push({ id: spec, type, bits: op === OP.SpecConstant ? i[3] >>> 0 : op === OP.SpecConstantTrue ? 1 : 0 });
      i[0] = { [OP.SpecConstant]: OP.Constant, [OP.SpecConstantTrue]: OP.ConstantTrue, [OP.SpecConstantFalse]: OP.ConstantFalse }[op];
    } else if (op === OP.SpecConstantOp && derivable.has(i[2])) {
      const bits = val.get(i[2]);
      if (want.has(i[2])) { asConstant(i, bits); continue; }
      // (an operand: an override by its SpecId, or a literal)
      const arg = (o) => { const d = x.defs.get(o), spec = deco(x, o, DEC.SpecId)?.[3] ?? derived.find((e) => e.ref === o)?.id;
        return { type: typeName(x, d[1]), bits: val.get(o), ...(spec !== undefined && !want.has(o) ? { spec } : {}) }; };
      const e = { id: next++, ref: i[2], type: typeName(x, i[1]), op: i[3], args: i.slice(4).map(arg), bits };
      derived.push(e);
      const bool = e.type === 'bool';
      i.splice(0, i.length, ...(bool ? ins(bits ? OP.SpecConstantTrue : OP.SpecConstantFalse, i[1], i[2]) : ins(OP.SpecConstant, i[1], i[2], bits >>> 0)));
      decorate.push(ins(OP.Decorate, i[2], DEC.SpecId, e.id));
    } else if (op === OP.SpecConstantComposite || op === OP.SpecConstantOp) fold = true;
  }
  if (decorate.length) m.insts.splice(firstDecorate(m), 0, ...decorate);
  frozen.sort((a, b) => a.id - b.id);
  if (!want.size && !derived.length) return { bytes, frozen: [], fold: false, derived: [] };
  return { bytes: emit(m), frozen, fold, derived: derived.map(({ ref, ...e }) => e) };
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

// (a buffer that is only written: WebGPU binds one to be read and written. An image's NonReadable stays: it is its access)
function onlyWritten(m) {
  const buffers = new Set(m.insts.filter((i) => opOf(i) === OP.Variable && i[3] !== SC.UniformConstant).map((i) => i[2]));
  m.insts = m.insts.filter((i) => !((opOf(i) === OP.MemberDecorate && i[3] === DEC.NonReadable) || (opOf(i) === OP.Decorate && i[2] === DEC.NonReadable && buffers.has(i[1]))));
}
// ---- step 2: bindings, push constants, and what naga refuses ----
export function rewrite(bytes) {
  const m = parse(bytes); order(m);
  const fixes = [];
  onlyWritten(m);
  // images naga has none of: input attachments, texel buffers, arrays of images (below)
  const B = builder(m), split = new Map(), pointers = bufferPointers(m, B, fixes), rays = rayQueries(m, B, fixes);   // (spirv-rays.js)
  structHoles(m, B, fixes);
  inputAttachments(m, B, fixes);
  const texels = texelBuffers(m, B, fixes);
  imageArrays(m, B, fixes, split);
  if (fixes.length) order(m);
  let x = index(m);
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
  const resources = new Map(), decorate = [], extra = {};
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
    if (pointers.has(id)) {   // (a buffer by its address in the push constants)
      const { pointer, binding, words } = pointers.get(id), mems = x.members.get(t) || [], readonly = mems.some((d) => d[3] === DEC.NonWritable);
      decorate.push(ins(OP.Decorate, id, DEC.DescriptorSet, GROUP.uav), ins(OP.Decorate, id, DEC.Binding, binding), ...(readonly ? [ins(OP.Decorate, id, DEC.NonWritable)] : []));
      resources.set(`${GROUP.uav}/${binding}`, { kind: 'uav', space: PUSH_SPACE, register: binding, count: 1, resourceKind: RK.structured, group: GROUP.uav, binding, id, pointer, ...(words ? { words } : {}), ...(readonly ? { readonly } : {}) });
      continue;
    }
    if (texels.has(id)) { kind = 'srv'; rk = RK.typed; }
    else if (sc === SC.Uniform) { kind = deco(x, t, DEC.BufferBlock) ? 'uav' : 'cbv'; rk = kind === 'cbv' ? RK.cbuffer : RK.structured; }
    else if (sc === SC.StorageBuffer) { kind = 'uav'; rk = RK.structured; }
    else if (op === OP.TypeImage) { kind = d[7] === 2 ? 'uav' : 'srv'; rk = imageKind(d); }
    else if (op === OP.TypeSampler) { kind = 'sampler'; rk = RK.sampler; }
    else if (op === OP.TypeSampledImage) throw new Error(`combined image sampler ${x.names.get(id) || id} was not split (spirv-opt --split-combined-image-sampler)`);
    else throw new Error(`a resource of a kind WebGPU has none of (${x.names.get(id) || `%${id}`}, type op ${op})`);
    const set = deco(x, id, DEC.DescriptorSet), bind = deco(x, id, DEC.Binding);
    const s = set ? set[3] : 0, b = bind ? bind[3] : 0;
    if (s >= PUSH_SPACE || b >= SET_STRIDE) throw new Error(`descriptor set ${s} binding ${b} of ${x.names.get(id) || `%${id}`}: outside the scheme (sets 0 to 8, bindings 0 to 99)`);
    // (an array's element past the first: register b + k, at a @binding of the group's above the scheme's)
    const el = split.get(id), group = GROUP[kind], binding = el?.element ? (extra[group] = (extra[group] ?? ELEMENT_BINDING) + 1) - 1 : b + SET_STRIDE * s;
    if (binding > 999) throw new Error(`more array elements than the bindings above ${ELEMENT_BINDING}`);
    if (set) set[3] = group; else decorate.push(ins(OP.Decorate, id, DEC.DescriptorSet, group));
    if (bind) bind[3] = binding; else decorate.push(ins(OP.Decorate, id, DEC.Binding, binding));
    // (a storage buffer the shader never writes, NonWritable on it or on each member of its struct: the back end does not
    // read it back after the work. vkQuake's indirect.comp reads the visibility the CPU writes for the next frame there;
    // read back, the GPU's old copy went over it, and the world drew few surfaces)
    const mems = x.members.get(t) || [], nmem = d && opOf(d) === OP.TypeStruct ? d.length - 2 : 0;
    const readonly = kind === 'uav' && rk === RK.structured && (!!deco(x, id, DEC.NonWritable) || (nmem > 0 && new Set(mems.filter((m) => m[3] === DEC.NonWritable).map((m) => m[2])).size === nmem));
    resources.set(`${group}/${binding}`, { kind, space: s, register: b + (el?.element ?? 0), count: el ? 1 : count, resourceKind: rk, group, binding, id, ...(readonly ? { readonly } : {}), ...(texels.has(id) ? { texel: texels.get(id) } : {}) });
  }
  for (const s of rays?.structures ?? []) {
    if (s.set >= PUSH_SPACE || s.register >= SET_STRIDE) throw new Error(`descriptor set ${s.set} binding ${s.register} of an acceleration structure: outside the scheme`);
    s.group = GROUP.srv; s.binding = s.register + SET_STRIDE * s.set;
    resources.set(`${s.group}/${s.binding}`, { kind: 'srv', space: s.set, register: s.register, count: 1, resourceKind: RK_STRUCTURE, group: s.group, binding: s.binding, always: true });
  }
  // (StorageBuffer is SPIR-V 1.3's; before, an extension's)
  if ((pushVars || texels.size || pointers.size) && m.header[1] < 0x10300 && !m.insts.some((i) => opOf(i) === OP.Extension && literal(i, 1)[0] === 'SPV_KHR_storage_buffer_storage_class')) {
    const k = m.insts.findIndex((i) => opOf(i) !== OP.Capability);
    m.insts.splice(k, 0, ins(OP.Extension, ...words('SPV_KHR_storage_buffer_storage_class')));
  }
  if (pushVars > 1) fixes.push(`${pushVars} push constant blocks, all at @binding(${PUSH_BINDING})`);
  // OpIsNan x  ->  OpFUnordNotEqual x x;  OpIsInf x  ->  x == x && x - x != x - x (infinity less itself is NaN)
  // OpLogicalAnd a b of vectors  ->  OpSelect a b a;  OpLogicalOr  ->  OpSelect a a b (WGSL's && and || take scalars only,
  // and naga refuses the module)
  const isVector = (t) => { const d = x.defs.get(t); return !!d && opOf(d) === OP.TypeVector; };
  const typeOf = new Map();
  for (const f of x.functions.values()) for (const i of f.body) if (i.length > 2 && !typeOf.has(i[2])) typeOf.set(i[2], i[1]);   // (a definition comes before its uses but OpPhi's)
  for (const [, d] of x.defs) if (resultAt(opOf(d)) === 2) typeOf.set(d[2], d[1]);
  for (let k = 0; k < m.insts.length; k++) {
    const i = m.insts[k], op = opOf(i);
    if (op === OP.IsNan) { m.insts[k] = ins(OP.FUnordNotEqual, i[1], i[2], i[3], i[3]); if (!fixes.includes('isnan')) fixes.push('isnan'); }
    else if (op === OP.IsInf) {
      const t = typeOf.get(i[3]); if (t === undefined) throw new Error('an OpIsInf of a value of no known type');
      const d = m.header[3]++, e = m.header[3]++, u = m.header[3]++;
      m.insts.splice(k, 1, ins(131, t, d, i[3], i[3]), ins(180, i[1], e, i[3], i[3]), ins(OP.FUnordNotEqual, i[1], u, d, d), ins(OP.LogicalAnd, i[1], i[2], e, u));
      k += 2; if (!fixes.includes('isinf')) fixes.push('isinf');
    } else if ((op === OP.LogicalAnd || op === OP.LogicalOr) && isVector(i[1])) {
      const [, t, id, a, b] = i; m.insts[k] = op === OP.LogicalAnd ? ins(OP.Select, t, id, a, b, a) : ins(OP.Select, t, id, a, a, b);
      if (!fixes.includes('logical')) fixes.push('logical');
    } else if (op === 12 && EXT_SIGN.has(i[4])) {   // OpExtInst UMin %int ...: SPIR-V takes either sign, naga the function's only
      const want = EXT_SIGN.get(i[4]), signOf = (t) => { let d = x.defs.get(t); if (d && opOf(d) === 23) d = x.defs.get(d[2]); return d && opOf(d) === 21 ? d[3] : -1; };
      if (signOf(i[1]) !== want) continue;   // (its type is the result's: a result of the other sign is left to naga's word)
      const casts = [];
      for (let a = 5; a < i.length; a++) { const t = typeOf.get(i[a]); if (t !== undefined && t !== i[1] && signOf(t) === 1 - want) { const c = m.header[3]++; casts.push(ins(124, i[1], c, i[a])); i[a] = c; } }
      if (casts.length) { m.insts.splice(k, 0, ...casts); k += casts.length; if (!fixes.includes('extsign')) fixes.push('extsign'); }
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
  const tables = constTables(m, index(m), B);
  if (tables.size) fixes.push(`${tables.size} tables of constants`);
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
  return { bytes: emit(m), info: { entries, inputs, resources, specs, fixes, tables, rays } };
}
// A module of DXIL's (dxil2spv, whose bindings are the back end's already): what naga refuses in it, or reads as something
// else, is rewritten and the rest stays: a buffer that is only written (WebGPU binds one to be read and written), signed
// operations on unsigned types, and ray queries; `rays` is then what raysOut needs for the WGSL naga makes of it. Null when
// it has none of them.
export function rewriteDxil(bytes) {
  const m = parse(bytes), n = m.insts.length, B = builder(m); onlyWritten(m); const cast = signs(m, B);
  const rays = m.insts.some((i) => opOf(i) === OP.Capability && i[1] === 4472) ? rayQueries(m, B, []) : null; if (!rays && !cast && m.insts.length === n) return null;
  if (rays || cast) order(m); for (const s of rays?.structures ?? []) { s.group = s.set; s.binding = s.register; }
  return { bytes: emit(m), rays };
}
// SPIR-V's integers have a sign in the operation, not in the type: OpConvertFToS to a uint is int(x)'s bits, and dxil-spirv
// writes every integer as a uint. naga goes by the type, and int(-9.5) was 0, max(-1, 3) was -1. So what goes into such an
// operation, and what comes out, is of the signed type, with a bit cast on each side. (Division, comparisons, shifts to the
// right: naga casts those itself. Signed atomics on unsigned memory stay wrong: a cast cannot reach them.) How many
const SIGNED = new Map([[110, []], [111, [3]], [114, [3]], [126, [3]], [202, [3]]]), SIGNED_EXT = new Set([5, 7, 39, 42, 45, 74]);   // opcode -> its integer operands; GLSL.std.450's SAbs, SSign, SMin, SMax, SClamp, FindSMsb
function signs(m, B) {
  const x = B.defs(), std = new Set(m.insts.filter((i) => opOf(i) === 11).map((i) => i[1])), out = []; let n = 0;
  const signed = (t) => { const d = x.types.get(t); if (!d) return 0; if (opOf(d) === OP.TypeInt) return d[3] ? 0 : B.type(OP.TypeInt, d[2], 1); const e = opOf(d) === OP.TypeVector ? signed(d[2]) : 0; return e ? B.type(OP.TypeVector, e, d[3]) : 0; };
  for (const i of [...m.insts]) {
    const op = opOf(i), ext = op === 12 && std.has(i[3]) && SIGNED_EXT.has(i[4]), args = ext ? i.slice(5).map((_, k) => k + 5) : SIGNED.get(op); if (!args) continue;
    const before = [], after = [];
    for (const k of args) { const t = signed(x.get(i[k])?.[1]); if (t) { const c = B.id(); before.push(ins(OPI.Bitcast, t, c, i[k])); i[k] = c; } }
    const t = op === 111 ? 0 : signed(i[1]); if (t) { const r = B.id(); after.push(ins(OPI.Bitcast, i[1], i[2], r)); i[1] = t; i[2] = r; }
    if (before.length || after.length) { out.push([i, before, after]); n++; }
  }
  if (n) { const at = new Map(out.map((o) => [o[0], o])); m.insts = m.insts.flatMap((i) => { const o = at.get(i); return o ? [...o[1], i, ...o[2]] : [i]; }); }
  return n;
}
// ---- images naga has none of ----
// Ids, types and constants found or made: a new one goes before the first function, and order() then puts it after
// what it names. A name or a decoration goes before the first decoration.
function builder(m) {
  const B = {
    id: () => m.header[3]++,
    type(op, ...w) {
      const t = m.insts.find((i) => opOf(i) === op && i.length === w.length + 2 && w.every((v, k) => i[k + 2] === v));
      if (t) return t[1];
      const id = B.id(); B.global(ins(op, id, ...w)); return id;
    },
    constant(type, bits) {
      const c = m.insts.find((i) => opOf(i) === OP.Constant && i[1] === type && i.length === 4 && i[3] === bits);
      if (c) return c[2];
      const id = B.id(); B.global(ins(OP.Constant, type, id, bits)); return id;
    },
    global(i) { const k = m.insts.findIndex((j) => opOf(j) === OP.Function); m.insts.splice(k < 0 ? m.insts.length : k, 0, i); },
    annotate(...l) { m.insts.splice(firstDecorate(m), 0, ...l); },
    // (what defines each id that has a type: OpLoad, OpFunctionParameter, a constant, a variable... They come after the
    // names and decorations, whose second word is no id: OpMemberDecorate's is a member's number, OpTypeInt's 32)
    defs() {
      const isType = (i) => (opOf(i) >= 19 && opOf(i) <= 39) || opOf(i) === 5341, d = new Map();
      d.types = new Map(m.insts.filter(isType).map((i) => [i[1], i]));
      for (const i of m.insts.slice(Math.max(m.insts.findIndex(isType), 0))) if (i.length > 2 && !isType(i) && d.types.has(i[1]) && !d.has(i[2])) d.set(i[2], i);
      return d;
    },
  };
  return B;
}
const OPI = { FunctionParameter: 55, Label: 248, ReturnValue: 254, VectorShuffle: 79, CompositeConstruct: 80, ConvertFToS: 110, Bitcast: 124, IAdd: 128,
  SampledImage: 86, ImageFetch: 95, ImageRead: 98, Image: 100, IEqual: 170, Select: 169, MemberName: 6 };
// image operations whose image (or sampled image) is their operand 3 and that have a result
const IMAGE_OPS = new Set([87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 100, 101, 102, 103, 104, 105, 106, 107]);

// naga's WGSL says no offsets: each member is where WGSL's alignment has it, right after the one before, whatever byte
// the SPIR-V gives. vkQuake's modules have holes (the members no stage reads were taken out): a fragment shader's push
// constants are { vec3 fog_color @64; float fog_density @76 }, a vertex shader's { mat4 mvp @0; uint instance_base @84 }.
// So a struct gets members that fill its holes: before the first member, between two, and at the end of one that is an
// array's element when the array's stride is more than its size. Each index into the struct moves with them, at whatever
// level of an access chain (a constant made for the new index) or of an OpCompositeExtract or OpCompositeInsert it is.
function structHoles(m, B, fixes) {
  const offs = new Map(), strides = new Map(), types = B.defs().types;   // struct -> its members' offsets; array -> its stride
  for (const i of m.insts) {
    if (opOf(i) === OP.MemberDecorate && i[3] === 35) { const l = offs.get(i[1]) || []; l[i[2]] = i[4]; offs.set(i[1], l); }
    else if (opOf(i) === OP.Decorate && i[2] === DEC.ArrayStride) strides.set(i[1], i[3]);
  }
  if (!offs.size) return;
  const isArray = (d) => opOf(d) === OP.TypeArray || opOf(d) === OP.TypeRuntimeArray;
  const element = new Map();   // a struct that is an array's element -> the array's stride (the least, of several)
  for (const [t, d] of types) if (isArray(d) && offs.has(d[2]) && strides.has(t)) element.set(d[2], Math.min(strides.get(t), element.get(d[2]) ?? Infinity));
  const uniform = new Set();   // what a uniform block holds: no array of u32 there, and std140Arrays widens its small elements
  const reach = (t) => { const d = types.get(t); if (!d || uniform.has(t)) return; uniform.add(t); if (opOf(d) === OP.TypeStruct) d.slice(2).forEach(reach); else if (isArray(d)) reach(d[2]); };
  for (const i of m.insts) if (opOf(i) === OP.Variable && i[3] === SC.Uniform) reach(types.get(i[1])[3]);
  const up = (n, a) => Math.ceil(n / a) * a, laid = new Map(), plans = new Map();
  const lengthOf = (c) => m.insts.find((i) => opOf(i) === OP.Constant && i[2] === c)?.[3];
  const layout = (t) => {   // WGSL's { size, align } of a type; null where it is not known
    if (laid.has(t)) return laid.get(t);
    const d = types.get(t), op = d && opOf(d); let l = null;
    if (op === OP.TypeInt || op === OP.TypeFloat) l = { size: d[2] / 8, align: d[2] / 8 };
    else if (op === OP.TypePointer) l = { size: 8, align: 8 };   // (a buffer's address)
    else if (op === OP.TypeVector) { const e = layout(d[2]); l = e && { size: d[3] * e.size, align: (d[3] === 2 ? 2 : 4) * e.size }; }
    else if (op === 24) { const c = layout(d[2]); l = c && { size: d[3] * up(c.size, c.align), align: c.align }; }   // (OpTypeMatrix)
    else if (op && isArray(d)) {
      const e = layout(d[2]), small = e && e.size <= 8 && opOf(types.get(d[2])) !== OP.TypeStruct;
      const n = op === OP.TypeArray ? lengthOf(d[3]) : 0;
      if (e && n !== undefined) l = small && uniform.has(t) && strides.get(t) === 16 ? { size: 16 * n, align: 16 } : { size: n * up(e.size, e.align), align: e.align };
    } else if (op === OP.TypeStruct) l = plan(t, d);
    laid.set(t, l); return l;
  };
  const plan = (t, d) => {
    const members = d.slice(2).map(layout), off = offs.get(t), holes = []; let end = 0, align = 1;
    if (members.some((l) => !l)) return null;
    members.forEach((l) => { align = Math.max(align, l.align); });
    members.forEach((l, k) => {
      const at = up(end, l.align), want = off?.[k];
      if (want > at && want % 4 === 0 && end % 4 === 0) { holes.push({ before: k, from: end, to: want }); end = want + l.size; } else end = at + l.size;
    });
    const stride = off && element.get(t);
    if (stride > up(end, align) && stride % 4 === 0 && end % 4 === 0) { holes.push({ before: members.length, from: end, to: stride }); end = stride; }
    if (holes.length) plans.set(t, { holes, wide: uniform.has(t) || align === 16 });
    return { size: up(end, align), align };
  };
  for (const t of offs.keys()) layout(t);
  if (!plans.size) return;
  const u32 = B.type(OP.TypeInt, 32, 0), moved = new Map();   // struct -> the new number of each member
  const words = (n, wide) => {
    const arr = B.id(); B.global(ins(OP.TypeArray, arr, wide ? B.type(OP.TypeVector, u32, 4) : u32, B.constant(u32, n)));
    B.annotate(ins(OP.Decorate, arr, DEC.ArrayStride, wide ? 16 : 4)); return arr;
  };
  let first = 0, inside = 0;
  for (const [t, { holes, wide }] of plans) {
    const st = m.insts.find((i) => opOf(i) === OP.TypeStruct && i[1] === t), old = st.slice(2), now = [], to = [], decos = [];
    const pad = (type, at) => { decos.push(ins(OP.MemberDecorate, t, now.length, 35, at)); now.push(type); };
    for (let k = 0; k <= old.length; k++) {
      const h = holes.find((e) => e.before === k);
      if (h) {
        let at = h.from;
        if (wide) { for (; at < h.to && at % 16; at += 4) pad(u32, at); const n = (h.to - at) >> 4; if (n > 0) { pad(words(n, true), at); at += 16 * n; } for (; at < h.to; at += 4) pad(u32, at); }
        else if (h.to - at > 16) pad(words((h.to - at) >> 2, false), at);
        else for (; at < h.to; at += 4) pad(u32, at);
        if (k === 0) first++; else inside++;
      }
      if (k < old.length) { to[k] = now.length; now.push(old[k]); }
    }
    st.splice(2, old.length, ...now); st[0] = (st.length << 16) | OP.TypeStruct; moved.set(t, to);
    for (const i of m.insts) if ((opOf(i) === OP.MemberDecorate || opOf(i) === OPI.MemberName) && i[1] === t) i[2] = to[i[2]];
    B.annotate(...decos);
  }
  // the indices into them, at every level of an access chain or a composite's literal indices (a struct with a hole
  // may be a member of another, or an array's element): each index steps into the type, and one into such a struct moves
  const def = B.defs(), pointee = (p) => def.types.get(def.get(p)?.[1])?.[3], typeOf = (v) => def.get(v)?.[1];
  const walk = (t, at, n, index) => {   // index(j) -> [the index's value (undefined: not a constant), set(v)]
    for (let j = at; j < at + n; j++) {
      const d = def.types.get(t); if (!d) return;
      const [k, set] = index(j), to = moved.get(t);
      if (opOf(d) !== OP.TypeStruct) { t = d[2]; continue; }   // (a vector, matrix, array or run-time array: its element)
      if (k === undefined) { if (to) throw new Error(`an index into a struct that is no constant (%${t})`); return; }
      if (to && to[k] !== k) set(to[k]);
      t = d[2 + (to ? to[k] : k)];
    }
  };
  for (const i of [...m.insts]) {   // (a constant made goes before the functions: the list moves under a loop by index)
    const op = opOf(i);
    if (op === OP.AccessChain || op === OP.InBoundsAccessChain) {
      walk(pointee(i[3]), 4, i.length - 4, (j) => {
        const c = def.get(i[j]);
        return [c && opOf(c) === OP.Constant ? c[3] : undefined, (v) => { i[j] = B.constant(c[1], v); }];
      });
    } else if (op === 81) walk(typeOf(i[3]), 4, i.length - 4, (j) => [i[j], (v) => { i[j] = v; }]);   // OpCompositeExtract
    else if (op === 82) walk(typeOf(i[4]), 5, i.length - 5, (j) => [i[j], (v) => { i[j] = v; }]);   // OpCompositeInsert
    else if (op === 68) { const to = moved.get(pointee(i[3])); if (to) i[4] = to[i[4]]; }   // OpArrayLength
    else if ((op === OPI.CompositeConstruct || op === OP.ConstantComposite) && moved.has(i[1])) throw new Error('a struct with a hole made whole');
  }
  if (first) fixes.push(`structs that start past 0 (${first})`);
  if (inside) fixes.push(`holes in structs (${inside})`);
}

// An input attachment (Dim SubpassData, read by OpImageRead at an offset from the fragment) becomes a 2D sampled image
// (multisampled where it was) read with OpImageFetch at the fragment's position plus that offset, from a FragCoord
// input made when there is none. Its descriptor is a view of the attachment (rt/windows-x64/vulkan.c writes an input
// attachment's as a sampled image's), bound as a texture: WebGPU forbids it only while it is one of the pass's targets.
function inputAttachments(m, B, fixes) {
  const imgs = new Set(m.insts.filter((i) => opOf(i) === OP.TypeImage && i[3] === 6).map((i) => i[1]));
  if (!imgs.size) return;
  for (const i of m.insts) if (opOf(i) === OP.TypeImage && imgs.has(i[1])) { i[3] = 1; i[7] = 1; i[8] = 0; }
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Capability && i[1] === 40) && !(opOf(i) === OP.Decorate && i[2] === 43));   // InputAttachment, InputAttachmentIndex
  const def = B.defs(), reads = m.insts.filter((i) => opOf(i) === OPI.ImageRead && imgs.has(def.get(i[3])?.[1]));
  fixes.push(`input attachments (${reads.length} reads)`);
  if (!reads.length) return;
  const float = B.type(OP.TypeFloat, 32), v4 = B.type(OP.TypeVector, float, 4), v2 = B.type(OP.TypeVector, float, 2), int = B.type(OP.TypeInt, 32, 1), v2i = B.type(OP.TypeVector, int, 2);
  let fc = m.insts.find((i) => opOf(i) === OP.Decorate && i[2] === DEC.BuiltIn && i[3] === 15 && opOf(def.get(i[1]) || []) === OP.Variable)?.[1];
  if (!fc) {
    fc = B.id(); B.global(ins(OP.Variable, B.type(OP.TypePointer, SC.Input, v4), fc, SC.Input)); B.annotate(ins(OP.Decorate, fc, DEC.BuiltIn, 15));
    for (const e of m.insts) if (opOf(e) === OP.EntryPoint && e[1] === 4) e.push(fc);
  }
  const lod0 = B.constant(int, 0);
  for (const r of reads) {
    const [, rt, res, img, coord, mask = 0, sample] = r;
    if (mask & ~0x40) throw new Error(`an input attachment read with image operands 0x${mask.toString(16)}`);
    const f = B.id(), xy = B.id(), ixy = B.id(), c = B.id();
    m.insts.splice(m.insts.indexOf(r), 1, ins(OP.Load, v4, f, fc), ins(OPI.VectorShuffle, v2, xy, f, f, 0, 1), ins(OPI.ConvertFToS, v2i, ixy, xy), ins(OPI.IAdd, v2i, c, ixy, coord),
      mask & 0x40 ? ins(OPI.ImageFetch, rt, res, img, c, 0x40, sample) : ins(OPI.ImageFetch, rt, res, img, c, 0x2, lod0));
  }
}

// A uniform texel buffer (Dim Buffer, read by OpImageFetch) becomes a read-only storage buffer of 32-bit words at its
// (set, binding), and each fetch a call of a function pisco_texel_<n>(i32) -> vec4<the sampled type>. finish()
// writes that function's body: the texel decoded by the view's format, which the override pisco_texel_<n>_format (a
// DXGI_FORMAT, rt/d3d12_cmd.h's descriptor word 2) says; the back end sets it from the bound view. Returns the
// variables: id -> the override's name.
function texelBuffers(m, B, fixes) {
  const imgs = new Map(m.insts.filter((i) => opOf(i) === OP.TypeImage && i[3] === 5).map((i) => [i[1], i]));
  const out = new Map();
  if (!imgs.size) return out;
  let def = B.defs();
  const pointee = (p) => def.types.get(p)?.[3];
  const vars = m.insts.filter((i) => opOf(i) === OP.Variable && i[3] === SC.UniformConstant && imgs.has(pointee(i[1])));
  const u32 = B.type(OP.TypeInt, 32, 0), i32 = B.type(OP.TypeInt, 32, 1), ptrU = B.type(OP.TypePointer, SC.StorageBuffer, u32), zero = B.constant(i32, 0);
  for (const v of vars) {
    const img = imgs.get(pointee(v[1])), st = img[2], std = def.types.get(st), n = out.size;
    if (img[7] === 2) throw new Error('a storage texel buffer');
    const kind = opOf(std) === OP.TypeFloat ? 'f32' : std[3] ? 'i32' : 'u32', name = `pisco_texel_${n}`;
    const rta = B.id(), struct = B.id(), ptr = B.id();
    B.global(ins(OP.TypeRuntimeArray, rta, u32)); B.global(ins(OP.TypeStruct, struct, rta)); B.global(ins(OP.TypePointer, ptr, SC.StorageBuffer, struct));
    B.annotate(ins(OP.Decorate, rta, DEC.ArrayStride, 4), ins(OP.Decorate, struct, DEC.Block), ins(OP.MemberDecorate, struct, 0, 35, 0), ins(OP.MemberDecorate, struct, 0, DEC.NonWritable), ins(OP.Decorate, v[2], DEC.NonWritable));
    v[1] = ptr; v[3] = SC.StorageBuffer;
    // the function: a stand-in body that reads the word (so that the variable is the entry point's), replaced by finish()
    const v4 = B.type(OP.TypeVector, st, 4), fnT = B.type(33, v4, i32), fn = B.id(), p = B.id(), l = B.id(), a = B.id(), w = B.id(), c = B.id(), r = B.id();
    m.insts.push(ins(OP.Function, v4, fn, 0, fnT), ins(OPI.FunctionParameter, i32, p), ins(OPI.Label, l), ins(OP.AccessChain, ptrU, a, v[2], zero, p), ins(OP.Load, u32, w, a),
      ...(kind === 'u32' ? [] : [ins(OPI.Bitcast, st, c, w)]), ins(OPI.CompositeConstruct, v4, r, ...Array(4).fill(kind === 'u32' ? w : c)), ins(OPI.ReturnValue, r), ins(OP.FunctionEnd));
    m.insts.splice(firstDecorate(m), 0, ins(OP.Name, fn, ...words(name)), ins(OPI.MemberName, struct, 0, ...words('texels')));
    // its uses: the loads of it (and a sampled image or OpImage of those) go; a fetch is the call
    def = B.defs();
    const of = new Set(), gone = new Set();
    for (let k = 0; k < m.insts.length; k++) {
      const i = m.insts[k], op = opOf(i);
      if (op === OP.Load && i[3] === v[2]) { of.add(i[2]); gone.add(i); }
      else if ((op === OPI.SampledImage || op === OPI.Image) && of.has(i[3])) { of.add(i[2]); gone.add(i); }
      else if (op === OPI.ImageFetch && of.has(i[3])) {
        let coord = i[4];
        if (def.get(coord)?.[1] !== i32) { const cc = B.id(); m.insts.splice(k++, 0, ins(OPI.Bitcast, i32, cc, coord)); coord = cc; }
        m.insts[k] = ins(OP.FunctionCall, i[1], i[2], fn, coord);
      } else if (op !== OP.Name && i.slice(1).some((id) => of.has(id))) throw new Error(`a texel buffer used by op ${op}`);
    }
    m.insts = m.insts.filter((i) => !gone.has(i));
    out.set(v[2], `${name}_format`);
  }
  // (the buffer image types go: naga refuses the type itself)
  const dead = new Set(imgs.keys());
  for (const i of m.insts) if (opOf(i) === OP.TypeSampledImage && dead.has(i[2])) dead.add(i[1]);
  for (const i of m.insts) if (opOf(i) === OP.TypePointer && dead.has(i[3])) dead.add(i[1]);
  if ([...dead].some((t) => m.insts.some((i) => opOf(i) === OP.Variable && i[1] === t))) throw new Error('a texel buffer of a kind not rewritten (an array of them)');
  m.insts = m.insts.filter((i) => !(((opOf(i) >= 19 && opOf(i) <= 39) && dead.has(i[1])) || (opOf(i) === OP.Capability && (i[1] === 46 || i[1] === 47))));   // SampledBuffer, ImageBuffer
  fixes.push(`texel buffers (${vars.length})`);
  return out;
}

// A constant-size array of images (WGSL has binding arrays only as an extension WebGPU lacks) becomes a variable for
// each element: element k is register b + k of the binding's (set, binding), the first at the binding's own @binding,
// the others at @binding(ELEMENT_BINDING) and up of the class's group. An element by a constant index is that
// variable; by an index known only at run time, each image operation on it is made for every element and the results
// picked with OpSelect on the index (N reads instead of one). split: variable -> { element }.
export const ELEMENT_BINDING = 901;
function imageArrays(m, B, fixes, split) {
  let def = B.defs();
  const pointee = (p) => def.types.get(p)?.[3];
  const isArray = (t) => { const d = def.types.get(t); return d && opOf(d) === OP.TypeArray && [OP.TypeImage, OP.TypeSampler].includes(opOf(def.types.get(d[2]) || [])); };
  const vars = m.insts.filter((i) => opOf(i) === OP.Variable && i[3] === SC.UniformConstant && isArray(pointee(i[1])));
  if (!vars.length) return;
  const cvalue = (id) => { const d = def.get(id); return d && opOf(d) === OP.Constant ? d[3] : undefined; };
  let dynamic = 0;
  for (const v of vars) {
    const arr = def.types.get(pointee(v[1])), el = arr[2], n = cvalue(arr[3]);
    if (!n || n > 16) throw new Error(`an array of ${n} images`);
    const ptrEl = B.type(OP.TypePointer, SC.UniformConstant, el), decos = m.insts.filter((i) => opOf(i) === OP.Decorate && i[1] === v[2]);
    const els = [];
    for (let k = 0; k < n; k++) {
      const id = B.id(); els.push(id); split.set(id, { element: k });
      B.global(ins(OP.Variable, ptrEl, id, SC.UniformConstant));
      B.annotate(...decos.map((d) => [d[0], id, ...d.slice(2)]));
    }
    m.insts = m.insts.filter((i) => i !== v && !decos.includes(i));
    // (the array type goes, with its pointer types, when nothing else names them: naga enables binding arrays for it)
    const ptrs = m.insts.filter((i) => opOf(i) === OP.TypePointer && i[3] === arr[1]).map((i) => i[1]);
    const named = (id) => m.insts.some((i) => i.slice(1).includes(id) && i[1] !== id && !(opOf(i) === OP.TypePointer && i[3] === id) && opOf(i) !== OP.Name && opOf(i) !== OP.Decorate);
    if (![arr[1], ...ptrs].some(named)) m.insts = m.insts.filter((i) => !((opOf(i) === OP.TypeArray && i[1] === arr[1]) || (opOf(i) === OP.TypePointer && ptrs.includes(i[1])) || ((opOf(i) === OP.Name || opOf(i) === OP.Decorate) && [arr[1], ...ptrs].includes(i[1]))));
    for (const e of m.insts) if (opOf(e) === OP.EntryPoint) { const k = literal(e, 3)[1]; if (e.slice(k).includes(v[2])) e.splice(k, e.length - k, ...e.slice(k).filter((id) => id !== v[2]), ...els); }
    def = B.defs();
    // the access chains: by a constant, the element's variable; else the index
    const fixed = new Map(), byIndex = new Map(), loads = new Map();
    for (const i of m.insts) {
      const op = opOf(i);
      if ((op === OP.AccessChain || op === OP.InBoundsAccessChain) && i[3] === v[2]) {
        if (i.length !== 5) throw new Error('an array of images indexed twice');
        const c = cvalue(i[4]); if (c !== undefined) fixed.set(i[2], els[c]); else byIndex.set(i[2], i[4]);
      } else if (op === OP.Load && fixed.has(i[3])) i[3] = fixed.get(i[3]);
      else if (op === OP.Load && byIndex.has(i[3])) loads.set(i[2], { load: i, index: byIndex.get(i[3]) });
    }
    m.insts = m.insts.filter((i) => !((opOf(i) === OP.AccessChain || opOf(i) === OP.InBoundsAccessChain) && (fixed.has(i[2]) || byIndex.has(i[2]))));
    if (!loads.size) continue;
    dynamic++;
    const bool = B.type(OP.TypeBool);
    // values made from such a load (a sampled image of it), then the operations on them
    const from = new Map(loads), gone = new Set([...loads.values()].map((l) => l.load));
    for (let k = 0; k < m.insts.length; k++) {
      const i = m.insts[k], op = opOf(i);
      if (gone.has(i)) continue;
      if (op === OPI.SampledImage && from.has(i[3])) { from.set(i[2], { ...from.get(i[3]), sampled: i }); gone.add(i); continue; }
      const at = i.slice(1).findIndex((id) => from.has(id)); if (at < 0 || op === OP.Name) continue;
      if (!IMAGE_OPS.has(op) || at + 1 !== 3) throw new Error(`an element of an array of images used by op ${op}`);
      const f = from.get(i[3]), it = def.get(f.index)?.[1], made = [];
      let acc = null;
      for (let e = 0; e < n; e++) {
        const l = B.id(); made.push(ins(OP.Load, el, l, els[e]));
        let img = l; if (f.sampled) { img = B.id(); made.push(ins(OPI.SampledImage, f.sampled[1], img, l, f.sampled[4])); }
        const r = B.id(); made.push([i[0], i[1], r, img, ...i.slice(4)]);
        if (!acc) { acc = r; continue; }
        const c = B.id(), s = e === n - 1 ? i[2] : B.id();
        made.push(ins(OPI.IEqual, bool, c, f.index, B.constant(it, e)), ins(OPI.Select, i[1], s, c, r, acc));
        acc = s;
      }
      k = m.insts.indexOf(i);   // (constants made before the functions moved it)
      m.insts.splice(k, 1, ...made); k += made.length - 1;
    }
    m.insts = m.insts.filter((i) => !gone.has(i));
  }
  fixes.push(`arrays of images (${vars.length}${dynamic ? `, ${dynamic} indexed at run time` : ''})`);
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
// ---- tables of constants ----
// SPIR-V has no way to index a constant with a value: a compiler puts the array into a variable of the function
// before each read (glslang's "indexable"), and naga writes that as it is. The GPU then fills the whole array for each
// pixel and each read (docs/spec/shaders.md, "A table of constants"). A variable of a function or of the module
// (Private) is a table when all it is ever given is one constant array, and all that is done with it is reading
// elements. It gets a name finish() finds in naga's WGSL, where the array becomes a `const` of the module; two
// variables of the same constant share it. What a table is read as before it is given its value is undefined, so where
// the store stands does not matter.
const TABLE = 'pisco_table_', PART_ROWS = 1024, MAX_ROWS = 2047, MAX_BYTES = 32768;
// the ids an instruction of a function names (not its literals, where those can be taken for ids)
const LITERALS_FROM = { 8: 1, 61: 4, 62: 3, 79: 5, 81: 4, 82: 5, 251: 2 };   // OpLine, OpLoad, OpStore, OpVectorShuffle, OpCompositeExtract, OpCompositeInsert, OpSwitch
function constTables(m, x, B) {
  const vars = new Map(), chains = new Map(), body = [...x.functions.values()].flatMap((f) => f.body), out = new Map();
  const isConst = (id) => { const d = x.defs.get(id), op = d && opOf(d); return op === OP.ConstantComposite ? d.slice(3).every(isConst) : op === OP.Constant || op === OP.ConstantTrue || op === OP.ConstantFalse || op === 46; };
  const consider = (i) => {
    if (opOf(i) !== OP.Variable || (i[3] !== 7 && i[3] !== 6)) return;   // Function, Private
    const t = x.defs.get(ptee(x, i[1])), rows = t && opOf(t) === OP.TypeArray ? constValue(x, t[3]) : 0;
    if (rows) vars.set(i[2], { rows, elem: t[2], values: new Set(i.length > 4 ? [i[4]] : []), chains: [] });
  };
  for (const d of x.defs.values()) consider(d);
  for (const i of body) consider(i);
  if (!vars.size) return out;
  for (const i of body) {
    const op = opOf(i), chain = op === OP.AccessChain || op === OP.InBoundsAccessChain;
    if (op === OP.Variable) continue;
    if (op === OP.Store && vars.has(i[1])) vars.get(i[1]).values.add(i[2]);
    else if (chain && i.length > 4 && vars.has(i[3])) { vars.get(i[3]).chains.push(i); chains.set(i[2], i[3]); }
    else if (chain && chains.has(i[3])) chains.set(i[2], chains.get(i[3]));
    else if (op === OP.Load && chains.has(i[3])) continue;
    else for (let k = 1, end = LITERALS_FROM[op] ?? i.length; k < end && k < i.length; k++) vars.delete(chains.get(i[k]) ?? i[k]);   // (used some other way)
  }
  for (const [id, v] of vars) {
    const [value] = v.values, stride = v.values.size === 1 && v.chains.length && opOf(x.defs.get(value) ?? [0]) === OP.ConstantComposite && isConst(value) ? layoutOf(x, v.elem)?.stride : 0;
    if (!stride || stride > MAX_BYTES) continue;
    // (a constant row past the end: undefined, but only where it is reached, and naga refuses the shader for it)
    for (const c of v.chains) { const row = constValue(x, c[4]); if (row !== undefined && row >>> 0 >= v.rows) c[4] = B.constant(x.defs.get(c[4])[1], v.rows - 1); }
    const name = `${TABLE}${id}_v`;
    for (const n of m.insts.filter((i) => opOf(i) === OP.Name && i[1] === id)) m.insts.splice(m.insts.indexOf(n), 1);
    B.annotate(ins(OP.Name, id, ...words(name)));
    if (!out.has(value)) out.set(value, { name: `${TABLE}${value}`, rows: v.rows, stride, vars: [] });
    out.get(value).vars.push(name);
  }
  return out;
}
// a type's size and alignment in WGSL, and the stride of an array of it (undefined: a type a table has not)
function layoutOf(x, t) {
  const d = x.defs.get(t), up = (n, a) => Math.ceil(n / a) * a;
  const made = (size, align) => ({ size, align, stride: up(size, align) });
  const vector = (e, n) => e && made(e.size * n, e.size * (n === 3 ? 4 : n));
  switch (d && opOf(d)) {
  case OP.TypeBool: return made(4, 4);
  case OP.TypeInt: case OP.TypeFloat: return made(d[2] / 8, d[2] / 8);
  case OP.TypeVector: return vector(layoutOf(x, d[2]), d[3]);
  case 24: { const c = layoutOf(x, d[2]); return c && made(c.stride * d[3], c.align); }   // OpTypeMatrix
  case OP.TypeArray: { const e = layoutOf(x, d[2]), n = constValue(x, d[3]); return e && n && n <= MAX_ROWS ? made(e.stride * n, e.align) : undefined; }
  case OP.TypeStruct: {
    let size = 0, align = 1;
    for (const f of d.slice(2)) { const e = layoutOf(x, f); if (!e) return undefined; size = up(size, e.align) + e.size; align = Math.max(align, e.align); }
    return made(up(size, align), align);
  }
  default: return undefined;
  }
}
// the tables in naga's WGSL: the variable's declaration and its stores go, `const pisco_table_<n> = array<...>(...);`
// comes, and a read `<variable>[row]` is one of the constant. WGSL keeps a row inside the array, so a changing row past
// the end reads some row of the table (SPIR-V: undefined). An array's constructor has at most 2,047 elements and Tint
// reads no constant of more than 32,768 bytes: a larger table is constants of up to 1,024 rows behind a function, and a
// row past its end is zeros. Each read must be a `let` of its own, as naga writes every load that is used (naga 30:
// Load in back/mod.rs's bake_ref_count, Statement::Emit in back/wgsl/writer.rs). A `let` is known only when it runs. In
// an expression, WGSL would work out `1f / <table>[0i]` while the shader is made, and refuse it for a row of zero. A
// variable that is not as naga writes it stays: the picture is the same.
function tablesOut(wgsl, tables) {
  let left = 0; const head = [];
  for (const t of tables.values()) {
    let made = null, type = '';
    const parts = t.rows > MAX_ROWS || t.rows * t.stride > MAX_BYTES;
    for (const v of t.vars) {
      const count = (re) => (wgsl.match(re) || []).length, all = count(new RegExp(`\\b${v}\\b`, 'g'));
      if (!all) continue;   // (naga left it out)
      const decl = new RegExp(`^ *var(?:<private>)? ${v}: (array<.*>)(?: = (array<.*\\)))?;[ \\t]*\\n`, 'm'), store = new RegExp(`^ *${v} = (array<.*\\));[ \\t]*\\n`, 'gm'), read = new RegExp(`(?<=^ *let \\w+(?:: [^=;]+)? = )${v}\\[`, 'gm');
      const d = decl.exec(wgsl), value = d && (d[2] ?? store.exec(wgsl)?.[1]); store.lastIndex = 0;
      if (!value || 1 + count(store) + count(read) !== all) { left++; continue; }
      if (made === null) {
        made = value; type = d[1];
        if (!parts) head.push(`const ${t.name} = ${value};`);
        else {
          const rows = topLevel(value.slice(value.indexOf('>(', type.length - 1) + 2, -1)), per = Math.min(PART_ROWS, Math.floor(MAX_BYTES / t.stride)), elem = type.slice(6, type.lastIndexOf(','));
          if (rows.length !== t.rows) { made = null; left++; continue; }
          const tests = [];
          for (let at = 0, k = 0; at < rows.length; at += per, k++) {
            const l = rows.slice(at, at + per);
            head.push(`const ${t.name}_${k}p = array<${elem}, ${l.length}>(${l.join(', ')});`);
            tests.push(`if (i < ${at + l.length}u) { return ${t.name}_${k}p[${at ? `i - ${at}u` : 'i'}]; }`);
          }
          head.push(`fn ${t.name}_at(i: u32) -> ${elem} { ${tests.join(' ')} return ${elem}(); }`);
        }
      }
      wgsl = wgsl.replace(decl, '').replace(store, '');
      if (!parts) { wgsl = wgsl.replace(read, `${t.name}[`); continue; }
      for (let at; (at = wgsl.search(read)) >= 0;) {
        const open = at + v.length; let k = open, depth = 0;
        for (; k < wgsl.length; k++) if (wgsl[k] === '[') depth++; else if (wgsl[k] === ']' && !--depth) break;
        wgsl = `${wgsl.slice(0, at)}${t.name}_at(u32(${wgsl.slice(open + 1, k)}))${wgsl.slice(k + 1)}`;
      }
    }
  }
  if (head.length) { const top = wgsl.match(/^(?:(?:enable|requires|diagnostic)[^\n]*\n|\s*\n)*/)[0].length; wgsl = `${wgsl.slice(0, top)}${head.join('\n')}\n${wgsl.slice(top)}`; }
  return { wgsl, left };
}
// the arguments of a call, split at the commas that are not inside another's
function topLevel(args) {
  const out = []; let depth = 0, from = 0;
  for (let k = 0; k < args.length; k++) { const c = args[k]; if (c === '(' || c === '<') depth++; else if (c === ')' || c === '>') depth--; else if (c === ',' && !depth) { out.push(args.slice(from, k).trim()); from = k + 1; } }
  const last = args.slice(from).trim(); if (last) out.push(last);
  return out;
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
// (pointers to buffers kept in local variables, as glslang writes them when it does not optimize: the values themselves)
export const passesFor = (bytes, fold = false) => {
  const m = parse(bytes), has = (op, v) => m.insts.some((i) => opOf(i) === op && (v === undefined || i[1] === v));
  return [...(has(OP.TypeSampledImage) ? ['--split-combined-image-sampler'] : []), ...(fold ? ['--fold-spec-const-op-composite'] : []), ...(has(OP.Capability, 5347) ? ['--eliminate-local-single-block', '--eliminate-local-single-store', '--ssa-rewrite', '--eliminate-dead-code-aggressive'] : [])];
};

// ---- step 3: the WGSL naga wrote, and the JSON ----
// naga makes y up (it negates the position's y, as Vulkan's clip space has y down): that negation becomes a product
// with the override pisco_ysign (-1 by default; +1 when the pipeline is drawn with a negative-height viewport, which the
// back end makes positive)
export const YSIGN = 'pisco_ysign';
// a WGSL literal of a scalar's bits
function literal32(type, bits) {
  switch (type) {
  case 'bool': return bits ? 'true' : 'false';
  case 'u32': return `${bits >>> 0}u`;
  case 'i32': return `${bits | 0}i`;
  case 'f32': { const v = new Float32Array(new Uint32Array([bits]).buffer)[0]; return Number.isFinite(v) ? `${v}f` : `bitcast<f32>(${bits >>> 0}u)`; }
  case 'f16': {
    const e = (bits >> 10) & 31, f = bits & 1023, v = (bits & 0x8000 ? -1 : 1) * (e ? (1024 + f) * 2 ** (e - 25) : f * 2 ** -24);
    if (e === 31) throw new Error('a half spec constant that is not finite');
    return `${v}h`;
  }
  default: throw new Error(`a spec constant of type ${type}`);
  }
}
// a derived spec constant's override expression (DERIVED_ID; name: an override's WGSL name by its @id)
function derivedExpr(e, name) {
  const [sym, cls] = SPEC_OPS[e.op];
  const a = e.args.map((g) => ({ ...g, x: g.spec !== undefined && name.has(g.spec) ? name.get(g.spec) : literal32(g.type, g.bits) }));
  // (between u32 and i32 a conversion is the bits as they are; naga has no bitcast in a constant expression)
  const as = (g, t) => (g.type === t ? g.x : g.spec === undefined || !name.has(g.spec) ? literal32(t, g.bits) : `${t}(${g.x})`), R = e.type;
  switch (cls) {
  case 'r': return `(${as(a[0], R)} ${sym} ${as(a[1], R)})`;
  case 'b': return `(${a[0].x} ${sym} ${a[1].x})`;
  case 'u': case 's': { const t = cls === 'u' ? 'u32' : 'i32', v = `(${as(a[0], t)} ${sym} ${as(a[1], t)})`; return R === 'bool' || R === t ? v : `${R}${v}`; }
  case 'shu': case 'shs': { const t = cls === 'shu' ? 'u32' : 'i32', v = `(${as(a[0], t)} >> ${as(a[1], 'u32')})`; return R === t ? v : `${R}${v}`; }
  case 'shr': return `(${as(a[0], R)} << ${as(a[1], 'u32')})`;
  case '1r': return `(${sym}${as(a[0], R)})`;
  case '1s': return R === 'i32' ? `(-${as(a[0], 'i32')})` : `${R}(-${as(a[0], 'i32')})`;
  case '1b': return `(!${a[0].x})`;
  case 'sel': return `select(${a[2].x}, ${a[1].x}, ${a[0].x})`;
  default: throw new Error(`spec constant operation ${e.op}`);
  }
}
// A texel buffer's formats (DXGI_FORMAT, as a buffer view's descriptor says it): [class, bits a component, components,
// swizzle]. The function of a float texel buffer decodes the float classes, an integer one's the integer classes
const TEXEL_FORMATS = {
  2: ['float', 32, 4], 6: ['float', 32, 3], 16: ['float', 32, 2], 41: ['float', 32, 1], 10: ['half', 16, 4], 34: ['half', 16, 2], 54: ['half', 16, 1],
  11: ['unorm', 16, 4], 35: ['unorm', 16, 2], 56: ['unorm', 16, 1], 13: ['snorm', 16, 4], 37: ['snorm', 16, 2], 58: ['snorm', 16, 1],
  28: ['unorm', 8, 4], 29: ['unorm', 8, 4], 49: ['unorm', 8, 2], 61: ['unorm', 8, 1], 87: ['unorm', 8, 4, '.zyxw'], 31: ['snorm', 8, 4], 51: ['snorm', 8, 2], 63: ['snorm', 8, 1], 24: ['unorm', [10, 10, 10, 2], 4],
  3: ['uint', 32, 4], 7: ['uint', 32, 3], 17: ['uint', 32, 2], 42: ['uint', 32, 1], 12: ['uint', 16, 4], 36: ['uint', 16, 2], 57: ['uint', 16, 1], 30: ['uint', 8, 4], 50: ['uint', 8, 2], 62: ['uint', 8, 1],
  4: ['sint', 32, 4], 8: ['sint', 32, 3], 18: ['sint', 32, 2], 43: ['sint', 32, 1], 14: ['sint', 16, 4], 38: ['sint', 16, 2], 59: ['sint', 16, 1], 32: ['sint', 8, 4], 52: ['sint', 8, 2], 64: ['sint', 8, 1],
};
export const TEXEL_DEFAULT_FORMAT = 28;   // R8G8B8A8_UNORM
// the function's body: texel i of the words `buf` in the format the override `fmt` says (a format of another class:
// zeros)
function texelBody(kind, buf, fmt, i) {
  const T = kind === 'f32' ? 'f32' : kind, cases = [];
  for (const [f, [cls, bits, n, swz = '']] of Object.entries(TEXEL_FORMATS)) {
    if ((kind === 'f32') !== ['float', 'half', 'unorm', 'snorm'].includes(cls)) continue;
    const size = Array.isArray(bits) ? bits : Array(n).fill(bits), tb = size.reduce((a, b) => a + b, 0);
    const comps = [];
    for (let c = 0, at = 0; c < n; at += size[c++]) {
      // (a component's bits: the word of the texel's first bit plus its own offset, shifted; no component spans words)
      const b = size[c], w = tb >= 32 ? `${buf}[t * ${tb / 32}u + ${at >> 5}u]` : `${buf}[(t * ${tb}u + ${at}u) / 32u]`, sh = tb >= 32 ? `${at & 31}u` : `((t * ${tb}u + ${at}u) % 32u)`;
      comps.push(cls === 'float' ? `bitcast<f32>(${w})` : cls === 'half' ? `unpack2x16float(${w} >> ${sh}).x`
        : cls === 'unorm' ? `f32(extractBits(${w}, ${sh}, ${b}u)) / ${2 ** b - 1}.0`
        : cls === 'snorm' ? `max(f32(extractBits(bitcast<i32>(${w}), ${sh}, ${b}u)) / ${2 ** (b - 1) - 1}.0, -1.0)`
        : b === 32 ? `bitcast<${T}>(${w})` : cls === 'uint' ? `bitcast<${T}>(extractBits(${w}, ${sh}, ${b}u))` : `bitcast<${T}>(extractBits(bitcast<i32>(${w}), ${sh}, ${b}u))`);
    }
    while (comps.length < 4) comps.push(comps.length === 3 ? (T === 'f32' ? '1.0' : `${T}(1)`) : `${T}(0)`);
    cases.push(`    case ${f}u: { return vec4<${T}>(${comps.join(', ')})${swz}; }`);
  }
  return `{\n  let t = u32(max(${i}, 0));\n  switch ${fmt} {\n${cases.join('\n')}\n    default: { return vec4<${T}>(); }\n  }\n}`;
}
// A barrier in control flow that depends on workgroup memory (vkQuake's update_lightmap: `if (!dlights) { ...
// barrier(); }`, dlights read from shared atomics) is uniform in SPIR-V only because every invocation reads the same
// value; WGSL's uniformity analysis (Chrome's Tint) refuses it unless the value comes from workgroupUniformLoad. So an
// atomicLoad of a workgroup atomic whose value decides whether a barrier runs becomes one: its `let`, and what is
// computed or stored from it in the same function (lets, variables, naga's phi variables), followed to the condition
// of an if or switch whose braces hold a barrier. No other load changes: workgroupUniformLoad must itself be in
// uniform control flow, and a load in a branch only some invocations take (thread 0 reading a reduction's sum) is
// valid WGSL as an atomicLoad. (A value that leaves the function, or a condition that only breaks out of a loop that
// holds a barrier, is not followed: such a load stays as it was.)
const BARRIER = /\b(?:workgroupBarrier|storageBarrier|textureBarrier|workgroupUniformLoad)\(/;
function uniformLoads(wgsl) {
  const shared = new Set([...wgsl.matchAll(/var<workgroup>\s+(\w+)\s*:\s*(?:array<)?atomic</g)].map((mm) => mm[1]));
  if (!shared.size || !BARRIER.test(wgsl)) return { wgsl, count: 0 };
  // the end of the block whose `{` is at k
  const close = (s, k) => { for (let d = 0; k < s.length; k++) { if (s[k] === '{') d++; else if (s[k] === '}' && !--d) return k + 1; } return s.length; };
  const loads = [];   // positions of the atomicLoad calls to change
  for (const f of wgsl.matchAll(/\bfn\s+\w+\s*\([^{]*\{/g)) {
    const body = wgsl.slice(f.index, close(wgsl, f.index + f[0].length - 1));
    const sets = [...body.matchAll(/^\s*(?:let\s+|var\s+)?(\w+)(?:\.\w+|\[[^\]\n]*\])*(?:\s*:\s*[\w<>, ]+)?\s*=(?!=)([^;\n]*);/gm)].map((mm) => [mm[1], new Set(mm[2].match(/\b[A-Za-z_]\w*\b/g) || [])]);
    // the conditions of ifs and switches whose blocks (an if's else branches with it) hold a barrier
    const guards = [];
    for (const c of body.matchAll(/\b(if|switch)\b([^{\n]*)\{/g)) {
      if (c[1] === 'if' && /\belse\s*$/.test(body.slice(0, c.index))) continue;   // (an else if: its if's block has it)
      let end = close(body, c.index + c[0].length - 1), e;
      while ((e = /^\s*else\b[^{\n]*\{/.exec(body.slice(end)))) end = close(body, end + e[0].length - 1);
      if (BARRIER.test(body.slice(c.index + c[0].length, end))) guards.push(new Set(c[2].match(/\b[A-Za-z_]\w*\b/g) || []));
    }
    if (!guards.length) continue;
    for (const l of body.matchAll(/\blet\s+(\w+)\s*=\s*atomicLoad\(\(?&(\w+)/g)) {
      if (!shared.has(l[2])) continue;
      const tainted = new Set([l[1]]);
      for (let grew = true; grew;) {
        grew = false;
        for (const [to, from] of sets) if (!tainted.has(to) && [...from].some((v) => tainted.has(v))) { tainted.add(to); grew = true; }
      }
      if (guards.some((g) => [...g].some((v) => tainted.has(v)))) loads.push(f.index + l.index + l[0].indexOf('atomicLoad'));
    }
  }
  for (const at of loads.sort((a, b) => b - a)) wgsl = `${wgsl.slice(0, at)}workgroupUniformLoad${wgsl.slice(at + 'atomicLoad'.length)}`;
  return { wgsl, count: loads.length };
}

export function finish(wgsl, info, frozen = [], derived = []) {
  wgsl = raysOut(wgsl, info.rays);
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
  // Vulkan lets a pixel shader take a derivative where the pixels of a quad may part (undefined there, no error); WGSL
  // refuses the module unless it says so, as dxbc2wgsl.js does. A directive may follow `enable`, and comes before all else.
  if (entries.some((e) => e.stage === 'pixel') && /\b(?:textureSample(?:Bias|Compare)?|dpd[xy]\w*|fwidth\w*)\(/.test(wgsl)) {
    const at = wgsl.match(/^(?:(?:enable|requires|diagnostic)[^\n]*\n|\s*\n)*/)[0].length;
    wgsl = `${wgsl.slice(0, at)}diagnostic(off, derivative_uniformity);\n${wgsl.slice(at)}`;
  }
  // the resources each entry point uses (WebGPU's 'auto' layout has only those): declared in the WGSL, named again
  // past their declaration, and used by an entry point in the module
  const decl = new Map();
  for (const mm of wgsl.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var(?:<[^>]*>)?\s+(\w+)\s*:/g)) decl.set(`${mm[1]}/${mm[2]}`, mm[3]);
  const used = new Set(entries.flatMap((e) => [...e.uses]));
  const resources = [];
  for (const [key, r] of [...info.resources].sort(([, a], [, b]) => a.group - b.group || a.binding - b.binding)) {
    const name = decl.get(key); if (!name || !(used.has(r.id) || r.always)) continue;
    if ((wgsl.match(new RegExp(`\\b${name}\\b`, 'g')) || []).length < 2) continue;
    const { id, always, ...rest } = r; resources.push(rest);
  }
  const json = { spirv: 1, stage: entries[0].stage, entry: entries[0].wgsl, entries: entries.map(({ uses, ...e }) => e), inputs: info.inputs, resources };
  const wg = /@compute @workgroup_size\((\d+)(?:, (\d+))?(?:, (\d+))?\)/.exec(wgsl);
  if (wg) json.workgroup = [+wg[1], +(wg[2] || 1), +(wg[3] || 1)];
  if (flips) json.ysign = YSIGN;
  const ul = uniformLoads(wgsl);
  if (ul.count) { wgsl = ul.wgsl; (info.fixes = [...info.fixes]).push(`${ul.count} workgroup atomic loads uniform`); }
  if (info.tables?.size) {
    const t = tablesOut(wgsl, info.tables); wgsl = t.wgsl;
    if (t.left) (info.fixes = [...info.fixes]).push(`${t.left} tables left as variables`);
  }
  // texel buffers: the functions' bodies, and the overrides of the views' formats
  for (const r of info.resources.values()) {
    if (!r.texel) continue;
    const fn = r.texel.replace(/_format$/, ''), buf = decl.get(`${r.group}/${r.binding}`);
    if (!buf) continue;
    // (naga names it pisco_texel_<n>_: a name that ends in a digit gets an underscore)
    const at = wgsl.search(new RegExp(`fn ${fn}_?\\(`)), sig = at < 0 ? null : /^fn \w+\((\w+): i32\) -> vec4<(\w+)> /.exec(wgsl.slice(at));
    if (!sig) throw new Error(`${fn} is not where naga writes it`);
    let end = wgsl.indexOf('{', at), depth = 0;
    for (let k = end; k < wgsl.length; k++) { if (wgsl[k] === '{') depth++; else if (wgsl[k] === '}' && !--depth) { end = k + 1; break; } }
    const body = texelBody(sig[2], `${buf}.texels`, r.texel, sig[1]), open = wgsl.indexOf('{', at);
    wgsl = `${wgsl.slice(0, open)}${body}${wgsl.slice(end)}`;
    const top = wgsl.match(/^(?:(?:enable|requires|diagnostic)[^\n]*\n|\s*\n)*/)[0].length;
    wgsl = `${wgsl.slice(0, top)}override ${r.texel}: u32 = ${TEXEL_DEFAULT_FORMAT}u;\n${wgsl.slice(top)}`;
  }
  // spec constant operations: overrides computed from the others (naga declares one as `@id(n) override name: T = v;`)
  if (derived.length) {
    const name = new Map([...wgsl.matchAll(/@id\((\d+)\)\s*override\s+(\w+)/g)].map((mm) => [+mm[1], mm[2]]));
    for (const e of derived) {
      if (!name.has(e.id)) continue;
      wgsl = wgsl.replace(new RegExp(`@id\\(${e.id}\\)\\s*override\\s+(\\w+)\\s*:\\s*([\\w<>]+)[^;]*;`), (mm, n, t) => `override ${n}: ${t} = ${derivedExpr(e, name)};`);
    }
  }
  // spec constants: kept as overrides (@id(n) in the WGSL, given by a pipeline's specialization) or frozen
  const kept = new Set([...wgsl.matchAll(/@id\((\d+)\)\s*override/g)].map((mm) => +mm[1]));
  json.specs = info.specs.filter((s) => kept.has(s.id));
  json.frozen = frozen;   // (one naga left out of the WGSL, as nothing read it, is in neither)
  if (info.fixes.length) json.notes = info.fixes;
  return { wgsl, json };
}
