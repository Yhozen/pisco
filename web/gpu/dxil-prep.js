// SPDX-License-Identifier: GPL-2.0-or-later
// dxil-prep: a DXIL shader's SPIR-V (dxil-spirv's, target/dxil2spv) around naga, on the module's words and on the WGSL's
// text, so that what comes out reads as what dxbc2wgsl.js writes: docs/spec/shaders.md. The back end reads that text and
// changes it (backend.js), whichever shader model it came from.
//   rewriteDxil(bytes, json, container)  before naga: what naga refuses, or reads as something else, is written in another
//                       way; a typed buffer's accesses, and those of a texture with atomics, become calls of functions with a
//                       stand-in body; the stage's inputs and outputs become private variables. json: dxil2spv's.
//                       A geometry shader's is what finishDxil takes for its vertex shader's (dxil-geometry.js trianglesOfDxil).
//   finishDxil(wgsl, made, geometry)  after it: { wgsl, info }. Names by register (cb0, t3, s1, u2), a buffer without the structure
//                       around it, those functions as they are (typedParts), and an entry point with one vec4 a register.
import { parse, emit, builder, order, signs, onlyWritten, opOf, ins, literalWords } from './spirv-prep.js';
import { rayQueries, raysOut } from './spirv-rays.js';
import { sharedBindings } from './dxil-shared.js';
import { waves } from './dxil-waves.js';
import { trianglesOfDxil } from './dxil-geometry.js';
import { pairs, askedIfNearer } from './dxil-pairs.js';
import { groupSyncs } from './dxil-group.js';
import { chunks, signature, typedParts, atomicFunctions, texelWords, texelSize, emitter, cornerOf, noVertices, joinedFits, besideVertex, DRAWN, GEOMETRY_SHIFT, EARLY, LAYER, LAYER_EACH, PRIMITIVE_ID, CB_ROWS } from './dxbc2wgsl.js';

const OP = { Name: 5, MemberName: 6, Line: 8, EntryPoint: 15, ExecutionMode: 16, Capability: 17, TypeVoid: 19, TypeBool: 20, TypeInt: 21, TypeFloat: 22, TypeVector: 23, TypeImage: 25, TypeArray: 28, TypePointer: 32, TypeFunction: 33,
  Constant: 43, Function: 54, FunctionParameter: 55, FunctionEnd: 56, FunctionCall: 57, Variable: 59, ImageTexelPointer: 60, Load: 61, Store: 62, Decorate: 71, MemberDecorate: 72, VectorShuffle: 79, CompositeConstruct: 80,
  CompositeExtract: 81, CopyObject: 83, ImageFetch: 95, ImageRead: 98, ImageWrite: 99, ImageQuerySizeLod: 103, ImageQuerySize: 104, FConvert: 115, Bitcast: 124, IsNan: 156, Select: 169, UGreaterThan: 172, And: 199, Label: 248, Return: 253, ReturnValue: 254 };
const DEC = { Relaxed: 0, BuiltIn: 11, NoPerspective: 13, Flat: 14, Centroid: 16, Sample: 17, Location: 30, Component: 31, Index: 32, Binding: 33, DescriptorSet: 34, NoContraction: 42 };
const PRIVATE = 6, IN = 1, OUT = 3, BUFFER = 5, CLASS = ['cb', 't', 's', 'u'], isType = (op) => op >= 19 && op <= 39;
// (SPIR-V's atomics on a texel: the name of the function that stands for each)
const ATOMICS = { 227: 'get', 228: 'set', 229: 'exchange', 230: 'swap', 232: 'inc', 233: 'dec', 234: 'add', 235: 'sub', 236: 'imin', 237: 'min', 238: 'imax', 239: 'max', 240: 'and', 241: 'or', 242: 'xor' };
const literalText = (i, at) => new TextDecoder().decode(new Uint8Array(new Uint32Array(i.slice(at)).buffer)).split('\0')[0];
const typesOf = (m) => new Map(m.insts.filter((i) => isType(opOf(i))).map((i) => [i[1], i]));

// Which words of a function's instruction are ids it reads. (A number that is none, as the 80 that says NMax, may well be some id's)
const NO_RESULT = new Set([OP.Store, 63, OP.ImageWrite, 218, 219, 224, 225, 228, 246, 247, 249, 250, 251, 252, 253, OP.ReturnValue, 255, 4473, 4474, 4475, 4476, 5380]);
function reads(i) {
  const op = opOf(i), out = []; if (op === OP.Label || op === OP.Line) return out;
  // (from which word on there are only numbers; and the one word that is one: which function, which group operation, the image operands' mask)
  const end = { [OP.Function]: 0, [OP.Load]: 4, [OP.Store]: 3, 63: 3, [OP.VectorShuffle]: 5, [OP.CompositeExtract]: 4, 82: 5, 246: 3, 247: 2, 250: 4 }[op] ?? i.length;
  const not = op === 12 || op === 342 || (op >= 349 && op <= 364) ? 4 : op === OP.Variable ? 3 : op === OP.ImageWrite ? 4 : op >= 87 && op <= 98 ? ([89, 90, 93, 94, 96, 97].includes(op) ? 6 : 5) : 0;
  for (let k = NO_RESULT.has(op) ? 1 : 3; k < end && k < i.length; k++) if (k !== not && !(op === 251 && k > 2 && k % 2)) out.push(k);
  return out;
}

// The functions' instructions, each replaced by those f(i, out) puts out. (Types and constants made meanwhile go to the end of
// what is before the functions: the module is only that while f runs)
export function eachInFunctions(m, f, more = () => []) {
  const at = m.insts.findIndex((i) => opOf(i) === OP.Function); if (at < 0) return;
  const body = m.insts.splice(at), out = []; for (const i of body) f(i, out);
  m.insts = m.insts.concat(out, more());
}

export const outputsOf = (container) => { const parts = chunks(container); return signature(parts.OSG1 || parts.OSGN, parts.OSG1 ? 'OSG1' : 'OSGN'); };
export function rewriteDxil(bytes, json, container, passed = null) {
  const m = parse(bytes), B = builder(m), parts = chunks(container), { stage } = json, info = { ...json, resources: json.resources.map((r) => ({ ...r })) };
  const made = { info, passed, io: [], typed: [], texels: [], rays: null, early: false, isg: signature(parts.ISG1 || parts.ISGN, parts.ISG1 ? 'ISG1' : 'ISGN'), osg: signature(parts.OSG1 || parts.OSGN, parts.OSG1 ? 'OSG1' : 'OSGN') };
  const makes = made.makes = stage === 'geometry' ? trianglesOfDxil(m, B) : null;
  onlyWritten(m);
  // (names are given below; what is to be exact, and what need not be, WGSL cannot say)
  m.insts = m.insts.filter((i) => ![3, 4, OP.Name, OP.MemberName, 7, OP.Line].includes(opOf(i)) && !(opOf(i) === OP.Decorate && (i[2] === DEC.Relaxed || i[2] === DEC.NoContraction)));
  // (a vertex shader that chooses the layer or the viewport says so as an extension: WGSL has none, entryPoint() below)
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Capability && i[1] === 5254) && !(opOf(i) === 10 && ['SPV_EXT_shader_viewport_index_layer', 'SPV_EXT_shader_image_int64'].includes(literalText(i, 1))) && !(opOf(i) === OP.Capability && i[1] === 5016));
  smallPlaces(m, info); memoryOperands(m); sharedBindings(m, B); waves(m, B); const paired = pairs(m, B); longs(m, B); nans(m, B); discards(m, B); halves(m, B); counts(m, B); signs(m, B); constants(m, B);
  if (m.insts.some((i) => opOf(i) === OP.Capability && i[1] === 4472)) { made.rays = rayQueries(m, B, []); for (const s of made.rays?.structures ?? []) { s.group = s.set; s.binding = s.register; } }
  const decos = new Map(); for (const i of m.insts) if (opOf(i) === OP.Decorate) { const l = decos.get(i[1]) ?? {}; l[i[2]] = i[3] ?? true; decos.set(i[1], l); }
  const types = typesOf(m), numbers = new Map(m.insts.filter((i) => opOf(i) === OP.Constant).map((i) => [i[2], i[3]]));
  const names = [], name = (id, s) => names.push(ins(OP.Name, id, ...literalWords(s))), same = stage === 'compute' && groupSyncs(m, B); if (same) { name(same, 'samex'); made.same = true; }
  const entry = m.insts.find((i) => opOf(i) === OP.EntryPoint); name(entry[2], 'runx'); if (makes) { name(makes.emit, 'emitx'); name(makes.cut, 'cutx'); }
  made.early = m.insts.some((i) => opOf(i) === OP.ExecutionMode && i[2] === 9);

  // the resources, by their registers; a typed buffer, and a texture with atomics, as functions
  const variables = m.insts.filter((i) => opOf(i) === OP.Variable && types.has(i[1])), pointee = (v) => types.get(types.get(v[1])[3]), taken = new Set();
  const pointed = new Set(m.insts.filter((i) => opOf(i) === OP.ImageTexelPointer).map((i) => i[3])), gone = new Set();
  for (const v of variables) {
    const d = decos.get(v[2]), group = d?.[DEC.DescriptorSet], binding = d?.[DEC.Binding]; if (group === undefined || group > 3 || taken.has(`${group}/${binding}`)) continue;
    const n = `${CLASS[group]}${binding}`, t = pointee(v); taken.add(`${group}/${binding}`);
    if (!t || opOf(t) !== OP.TypeImage || (t[3] !== BUFFER && !pointed.has(v[2]))) { name(v[2], `${n}x`); continue; }
    const s = types.get(t[2]), res = info.resources.find((r) => r.group === group && r.binding === binding);
    const x = { name: n, group, binding, cls: opOf(s) === OP.TypeFloat ? 'f' : s[3] ? 'i' : 'u', atomic: pointed.has(v[2]), wide: s[2] === 64, res, dim: t[3], used: new Set() }; if (x.wide && x.dim === BUFFER) throw new Error(`${n}: a typed buffer of 64-bit integers`); if (x.wide && !paired) throw new Error(`${n}: a texture of 64-bit integers, in a shader that does with such integers what there is no pair of 32-bit ones for`);
    (x.dim === BUFFER ? made.typed : made.texels).push(x); asFunctions(m, B, v[2], x, name); gone.add(v[2]);
  }
  if (gone.size) {
    m.insts = m.insts.filter((i) => !(opOf(i) === OP.Variable && gone.has(i[2])) && !(opOf(i) === OP.Decorate && gone.has(i[1])));
    for (const e of m.insts) if (opOf(e) === OP.EntryPoint) for (let k = e.length - 1; k > 3; k--) if (gone.has(e[k])) e.splice(k, 1);
  }
  // a storage texture's format: one its type allows (the back end declares the view's)
  for (const t of types.values()) if (opOf(t) === OP.TypeImage && t[7] === 2 && t[8] === 0) { const s = types.get(t[2]); t[8] = opOf(s) === OP.TypeFloat ? 2 : s[3] ? 21 : 30; }

  // the stage's inputs and outputs: private variables, which the entry point finishDxil writes fills and reads
  if (stage !== 'compute') {
    const own = new Set();
    for (const v of variables) if (v[3] === IN || v[3] === OUT) {
      const d = decos.get(v[2]) ?? {}, out = v[3] === OUT, n = `${out ? 'to' : 'from'}_${made.io.length}`;
      let e = pointee(v), width = 1, array = 0, of = 0; if (makes && !out && opOf(e) === OP.TypeArray && ![7, 8].includes(d[DEC.BuiltIn])) { of = numbers.get(e[3]); e = types.get(e[2]); } if (opOf(e) === OP.TypeArray) { array = numbers.get(e[3]); e = types.get(e[2]); } if (opOf(e) === OP.TypeVector) { width = e[3]; e = types.get(e[2]); }
      const kind = opOf(e) === OP.TypeBool ? 'b' : opOf(e) === OP.TypeFloat ? 'f' : e[3] ? 'i' : 'u';
      if (d[DEC.BuiltIn] === undefined && d[DEC.Location] === undefined) throw new Error(`an ${out ? 'output' : 'input'} at no register`);
      // (an array of a stage's own has an element a register)
      const own1 = d[DEC.BuiltIn] === undefined && array; for (let k = 0; k < (own1 || 1); k++) made.io.push({ name: own1 ? `${n}[${k}]` : n, ...(of ? { of, id: n, element: own1 ? `[${k}]` : '' } : {}), out, builtin: d[DEC.BuiltIn], reg: d[DEC.Location] === undefined ? undefined : d[DEC.Location] + k, at: d[DEC.Component] ?? 0, n: width, array: own1 ? 0 : array, kind, half: kind !== 'b' && e[2] === 16, linear: !!d[DEC.NoPerspective], centroid: !!d[DEC.Centroid], sample: !!d[DEC.Sample] });
      if (d[DEC.Index]) throw new Error('a second source of a blend');
      name(v[2], `${n}x`); v[3] = PRIVATE; v.length = 4; own.add(v[2]);
    }
    for (const t of types.values()) if (opOf(t) === OP.TypePointer && (t[2] === IN || t[2] === OUT)) t[2] = PRIVATE;
    m.insts = m.insts.filter((i) => !(opOf(i) === OP.Decorate && own.has(i[1])));
  }
  // (naga wants a position of a vertex shader, which has none here: finishDxil's entry point has it)
  if (stage === 'vertex' || makes) entry[1] = 4;
  unread(m); shorts(m, B); B.annotate(...names); order(m);
  return { bytes: emit(m), made };
}

// naga reads no constant that is a 16-bit integer: each function that has one makes it of a 32-bit one, first of all it does
function shorts(m, B) {
  const types = typesOf(m), all = new Map(m.insts.filter((i) => opOf(i) === OP.Constant && opOf(types.get(i[1])) === OP.TypeInt && types.get(i[1])[2] === 16).map((i) => [i[2], i])); if (!all.size) return;
  const u32 = B.type(OP.TypeInt, 32, 0), wide = new Map(Array.from(all, ([id, i]) => [id, B.constant(u32, i[3] & 0xffff)]));
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Constant && all.has(i[2])));
  let own = null, at = 0, list = null;
  const close = () => { if (own?.size) list.splice(at, 0, ...Array.from(own, ([id, r]) => ins(113, all.get(id)[1], r, wide.get(id)))); };   // (OpUConvert)
  eachInFunctions(m, (i, out) => {
    const op = opOf(i); if (op === OP.Function) { own = new Map(); at = 0; list = out; }
    if (own) for (const k of reads(i)) if (all.has(i[k])) { if (!own.has(i[k])) own.set(i[k], B.id()); i[k] = own.get(i[k]); }
    out.push(i); if (op === OP.FunctionEnd) { close(); own = null; } else if (!at && op === OP.Label) at = out.length; else if (op === OP.Variable && at === out.length - 1) at = out.length;
  });
}

// Types naga has none of, and what is made of them, when nothing in the functions is of them any more: 16-bit integers, and the
// images that were buffers
function unread(m) {
  const types = typesOf(m), at = m.insts.findIndex((i) => opOf(i) === OP.Function), used = new Set(m.insts.slice(at).map((i) => i[1])), bad = new Set();
  for (const v of m.insts) if (opOf(v) === OP.Variable) used.add(v[1]);
  for (let more = true; more;) {
    more = false;
    for (const [id, t] of types) {
      const op = opOf(t), no = op === OP.TypeInt ? t[2] === 16 : op === OP.TypeImage ? t[3] === BUFFER : op === OP.TypePointer ? t[2] === 11 || bad.has(t[3]) : op === OP.TypeVector || op === OP.TypeArray || op === 27 ? bad.has(t[2]) : false;
      if (no && !bad.has(id)) { bad.add(id); more = true; }
    }
  }
  const is = (id) => bad.has(id) && ![...bad].some((b) => used.has(b) && reaches(b, id)), reaches = (from, to) => from === to || (types.has(from) && [2, 3].some((k) => bad.has(types.get(from)[k]) && types.get(from)[k] !== from && reaches(types.get(from)[k], to)));
  const drop = new Set([...bad].filter(is));
  m.insts = m.insts.filter((i) => !(isType(opOf(i)) && drop.has(i[1])) && !(opOf(i) >= 41 && opOf(i) <= 46 && drop.has(i[1])) && !(opOf(i) === OP.Capability && i[1] === 22 && drop.size));
}

// How many of a wave's threads said yes, which naga reads no operation for: the bits of their ballot, or for those before a thread the sum
// of a 1 for each of them
function counts(m, B) {
  if (!m.insts.some((i) => opOf(i) === 342)) return;
  const u32 = B.type(OP.TypeInt, 32, 0), v4 = B.type(OP.TypeVector, u32, 4), said = new Map(m.insts.filter((i) => opOf(i) === 339).map((i) => [i[2], i[4]]));
  eachInFunctions(m, (i, out) => {
    if (opOf(i) !== 342) { out.push(i); return; }
    if (i[4] !== 0) { const yes = said.get(i[5]), v = B.id(); if (yes === undefined) throw new Error('a count of bits that are no ballot'); out.push(ins(OP.Select, u32, v, yes, B.constant(u32, 1), B.constant(u32, 0)), ins(349, i[1], i[2], i[3], i[4], v)); return; }
    const n = B.id(), of = [0, 1, 2, 3].map((k) => [B.id(), k]), a = B.id(), b = B.id();
    out.push(ins(205, v4, n, i[5]), ...of.map(([r, k]) => ins(OP.CompositeExtract, u32, r, n, k)), ins(128, u32, a, of[0][0], of[1][0]), ins(128, u32, b, of[2][0], of[3][0]), ins(128, i[1], i[2], a, b));
  });
}

// Vulkan's memory model has operands on loads and stores: what is visible to whom. naga reads none of them.
function memoryOperands(m) {
  for (const i of m.insts) {
    const op = opOf(i);
    if (op === OP.Load) i.length = 4; else if (op === OP.Store) i.length = 3;
    // (where the image operands' mask is: after the depth a texel is compared with, or the component gathered)
    const at = op === OP.ImageWrite ? 4 : op >= 87 && op <= 98 ? ([89, 90, 93, 94, 96, 97].includes(op) ? 6 : 5) : 0;
    if (!at || i.length <= at || !(i[at] & 0xF00)) continue;
    i.length -= (i[at] & 0x100 ? 1 : 0) + (i[at] & 0x200 ? 1 : 0); i[at] &= ~0xF00; if (!i[at]) i.length = at;
  }
}

// dxil-spirv widens a half through a function that gives a NaN back for a NaN, by the bits of a 16-bit integer, which WGSL does
// not have: the conversion alone does it. Any other question for a NaN is asked of the bits: a compiler may take x != x for
// false. And a constant that is a half in the bits of a 16-bit integer stays what it is where only that function read it
function nans(m, B) {
  const types = typesOf(m), short = new Set(m.insts.filter((i) => opOf(i) === OP.Constant && opOf(types.get(i[1])) === OP.TypeInt && types.get(i[1])[2] === 16).map((i) => i[2]));
  const asked = new Map(), bits = new Set(), typeOf = new Map(), same = new Map();
  for (const i of m.insts) { const op = opOf(i); if (op === OP.IsNan) asked.set(i[2], i[3]); else if (op === OP.Bitcast && short.has(i[3])) bits.add(i[2]); if (op !== OP.Decorate && op !== OP.MemberDecorate && types.has(i[1])) typeOf.set(i[2], i[1]); }
  for (const i of m.insts) if (opOf(i) === OP.Select && bits.has(i[4]) && asked.get(i[3]) === i[5]) same.set(i[2], i[5]);
  const f32 = B.type(OP.TypeFloat, 32), u32 = B.type(OP.TypeInt, 32, 0), answers = new Set([...asked.keys()]);
  if (same.size) {
    eachInFunctions(m, (i, out) => { if (opOf(i) === OP.Select && same.has(i[2])) return; for (const k of reads(i)) if (same.has(i[k])) i[k] = same.get(i[k]); out.push(i); });
    // (what nothing reads any more)
    const read = new Set(); for (const i of m.insts) if (opOf(i) >= OP.Function && opOf(i) !== OP.Decorate) for (const k of reads(i)) read.add(i[k]);
    eachInFunctions(m, (i, out) => { if ((answers.has(i[2]) && opOf(i) === OP.IsNan || bits.has(i[2]) && opOf(i) === OP.Bitcast) && !read.has(i[2])) return; out.push(i); });
  }
  if (!m.insts.some((i) => opOf(i) === OP.IsNan)) return;
  eachInFunctions(m, (i, out) => {
    const t = opOf(i) === OP.IsNan && types.get(typeOf.get(i[3])); if (!t || opOf(t) !== OP.TypeFloat) { out.push(i); return; }
    let v = i[3]; if (t[2] === 16) { v = B.id(); out.push(ins(OP.FConvert, f32, v, i[3])); }
    const a = B.id(), b = B.id(); out.push(ins(OP.Bitcast, u32, a, v), ins(OP.And, u32, b, a, B.constant(u32, 0x7fffffff)), ins(OP.UGreaterThan, i[1], i[2], b, B.constant(u32, 0x7f800000)));
  });
}

// A discard with more of its block after it: a call of a function that does it (WGSL's goes on after one too, as a helper). A
// shader may ask whether it is a helper (IsHelperLane): it is one here once it has discarded. WGSL does not say which are from the start
function discards(m, B) {
  const asks = m.insts.some((i) => opOf(i) === 5381); if (!asks && !m.insts.some((i) => opOf(i) === 5380)) return;
  const nothing = B.type(OP.TypeVoid), type = B.type(OP.TypeFunction, nothing), f = B.id(), bool = B.type(OP.TypeBool), gone = B.id(); let yes = 0;
  if (asks) { const no = B.id(); yes = B.id(); B.global(ins(42, bool, no)); B.global(ins(41, bool, yes)); B.global(ins(OP.Variable, B.type(OP.TypePointer, PRIVATE, bool), gone, PRIVATE, no)); }
  eachInFunctions(m, (i, out) => out.push(opOf(i) === 5380 ? ins(OP.FunctionCall, nothing, B.id(), f) : opOf(i) === 5381 ? ins(OP.Load, i[1], i[2], gone) : i),
    () => [ins(OP.Function, nothing, f, 0, type), ins(OP.Label, B.id()), ...(asks ? [ins(OP.Store, gone, yes)] : []), ins(252), ins(OP.FunctionEnd)]);
}

// The bits of a 64-bit integer as two of 32, and the other way round: naga has no such bit cast in WGSL. And the types of the places in
// images, which naga looks for and does not make
function longs(m, B) {
  const u32 = B.type(OP.TypeInt, 32, 0);
  if (m.insts.some((i) => opOf(i) === OP.TypeImage)) for (const t of [u32, B.type(OP.TypeInt, 32, 1), B.type(OP.TypeFloat, 32)]) for (const n of [2, 3]) B.type(OP.TypeVector, t, n);
  const types = typesOf(m), long = (t) => { const v = types.get(t); return !!v && opOf(v) === OP.TypeInt && v[2] === 64; }; if (![...types.keys()].some(long)) return;
  const typeOf = B.defs(), pair = (t) => { const v = types.get(t); return !!v && opOf(v) === OP.TypeVector && v[3] === 2 && [OP.TypeInt, OP.TypeFloat].includes(opOf(types.get(v[2]))) && types.get(v[2])[2] === 32; }, two = B.type(OP.TypeVector, u32, 2), by = B.constant(u32, 32), fixed = new Map(m.insts.filter((i) => opOf(i) === OP.Constant).map((i) => [i[2], i[3]]));
  eachInFunctions(m, (i, out) => {
    // (by how many bits one is moved is a number of 32 in WGSL)
    if (opOf(i) >= 194 && opOf(i) <= 196 && long(typeOf.get(i[4])?.[1])) { const c = fixed.get(i[4]); if (c !== undefined) i[4] = B.constant(u32, c); else { const n = B.id(); out.push(ins(113, u32, n, i[4])); i[4] = n; } }
    const from = opOf(i) === OP.Bitcast ? typeOf.get(i[3])?.[1] : 0, a = B.id(), b = B.id(), c = B.id(); if (!from) { out.push(i); return; }
    if (long(from) && pair(i[1])) {
      const r = i[1] === two ? i[2] : B.id(); out.push(ins(113, u32, a, i[3]), ins(194, from, c, i[3], by), ins(113, u32, b, c), ins(OP.CompositeConstruct, two, r, a, b)); if (r !== i[2]) out.push(ins(OP.Bitcast, i[1], i[2], r));
    } else if (long(i[1]) && pair(from)) {
      let v = i[3]; if (from !== two) { v = B.id(); out.push(ins(OP.Bitcast, two, v, i[3])); } const x = B.id(), y = B.id(), h = B.id();
      out.push(ins(OP.CompositeExtract, u32, a, v, 0), ins(OP.CompositeExtract, u32, b, v, 1), ins(113, i[1], x, a), ins(113, i[1], y, b), ins(196, i[1], h, y, by), ins(197, i[1], i[2], x, h));
    } else out.push(i);
  });
}

// The bits of a 32-bit integer as two halves or two 16-bit integers, and the other way round: naga says that as WGSL does not
function halves(m, B) {
  const types = typesOf(m), typeOf = B.defs(), pair = (t) => { const v = types.get(t), e = v && opOf(v) === OP.TypeVector && v[3] === 2 ? types.get(v[2]) : null; return e && e[2] === 16 ? e : null; };
  const wanted = (i) => opOf(i) === OP.Bitcast && (pair(i[1]) || pair(typeOf.get(i[3])?.[1])) && !(pair(i[1]) && pair(typeOf.get(i[3])?.[1])); if (!m.insts.some(wanted)) return;
  const std = m.insts.find((i) => opOf(i) === 11)?.[1] ?? (() => { const id = B.id(); m.insts.splice(m.insts.findIndex((i) => opOf(i) === 14), 0, ins(11, id, ...literalWords('GLSL.std.450'))); return id; })();
  const u32 = B.type(OP.TypeInt, 32, 0), f2 = B.type(OP.TypeVector, B.type(OP.TypeFloat, 32), 2), sixteen = B.constant(u32, 16);
  const asU = (id, out) => { if (typeOf.get(id)?.[1] === u32) return id; const r = B.id(); out.push(ins(OP.Bitcast, u32, r, id)); return r; };
  eachInFunctions(m, (i, out) => {
    if (!wanted(i)) { out.push(i); return; }
    const to = pair(i[1]), e = to ?? pair(typeOf.get(i[3])[1]), a = B.id(), b = B.id(), c = B.id();
    if (to && opOf(e) === OP.TypeFloat) out.push(ins(12, f2, a, std, 62, asU(i[3], out)), ins(OP.FConvert, i[1], i[2], a));   // (UnpackHalf2x16)
    else if (to) { const u = asU(i[3], out); out.push(ins(113, e[1], a, u), ins(194, u32, c, u, sixteen), ins(113, e[1], b, c), ins(OP.CompositeConstruct, i[1], i[2], a, b)); }
    else {
      const r = i[1] === u32 ? i[2] : B.id();
      if (opOf(e) === OP.TypeFloat) out.push(ins(OP.FConvert, f2, a, i[3]), ins(12, u32, r, std, 58, a));   // (PackHalf2x16)
      else { const x = B.id(), y = B.id(), h = B.id(); out.push(ins(OP.CompositeExtract, e[1], x, i[3], 0), ins(OP.CompositeExtract, e[1], y, i[3], 1), ins(113, u32, a, x), ins(113, u32, b, y), ins(196, u32, h, b, sixteen), ins(197, u32, r, a, h)); }
      if (r !== i[2]) out.push(ins(OP.Bitcast, i[1], i[2], r));
    }
  });
}

// WGSL works out what is made of constants while the shader is made, and refuses what is no number then: a constant that is a NaN or
// an infinity, and a function of constants (log2(0)). These are read from private variables, which it does not look into
function constants(m, B) {
  const types = typesOf(m), all = new Map(m.insts.filter((i) => opOf(i) === OP.Constant && opOf(types.get(i[1])) === OP.TypeFloat).map((i) => [i[2], i])), kept = new Map();
  const wild = (i) => (types.get(i[1])[2] === 32 ? (i[3] & 0x7f800000) === 0x7f800000 : types.get(i[1])[2] === 16 ? (i[3] & 0x7c00) === 0x7c00 : false), odd = new Set([...all].filter(([, i]) => wild(i)).map(([id]) => id));
  const apart = (i) => opOf(i) === 12 && i[4] >= 13 && i[4] <= 32 && i.slice(5).every((a) => all.has(a));   // (GLSL.std.450's Sin to InverseSqrt)
  if (!odd.size && !m.insts.some(apart)) return;
  // (a half's bits are a float's here: no WGSL constant is a half that is no number, nor 16 bits of an integer)
  const u32 = B.type(OP.TypeInt, 32, 0), f32 = B.type(OP.TypeFloat, 32), wide = (h) => ((h & 0x8000) << 16 | 0x7f800000 | (h & 0x3ff) << 13) >>> 0;
  const place = (id) => {
    if (kept.has(id)) return kept.get(id); const c = all.get(id), v = B.id(), no = odd.has(id), t = no ? u32 : c[1], start = no ? B.constant(u32, types.get(c[1])[2] === 16 ? wide(c[3]) : c[3]) : id;
    B.global(ins(OP.Variable, B.type(OP.TypePointer, PRIVATE, t), v, PRIVATE, start)); kept.set(id, { v, t, no }); return kept.get(id);
  };
  let own = null, at = 0, list = null;
  eachInFunctions(m, (i, out) => {
    const op = opOf(i); if (op === OP.Function) { own = new Map(); at = 0; list = out; }
    const all2 = apart(i); for (const k of reads(i)) if (odd.has(i[k]) || (all2 && all.has(i[k]))) { if (!own.has(i[k])) own.set(i[k], B.id()); i[k] = own.get(i[k]); }
    out.push(i); if (!at && op === OP.Label) at = out.length; else if (op === OP.Variable && at === out.length - 1) at = out.length;
    if (op === OP.FunctionEnd) for (const [id, r] of own) {
      const { v, t, no } = place(id), type = all.get(id)[1], l = [];
      if (!no) l.push(ins(OP.Load, type, r, v)); else { const b = B.id(); l.push(ins(OP.Load, t, b, v)); if (type === f32) l.push(ins(OP.Bitcast, f32, r, b)); else { const f = B.id(); l.push(ins(OP.Bitcast, f32, f, b), ins(OP.FConvert, type, r, f)); } }
      list.splice(at, 0, ...l);
    }
  });
  // (nothing else may name one that is no number: a vector of constants would)
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Constant && odd.has(i[2])));
}

// Each access of the image variable v as a call: <name>_load(place) -> vec4<u32>, _store(place, vec4<u32>), _len() of a
// buffer or _dims() of a texture, and an atomic's, <name>_<what>(place, value). A buffer's place is a u32, a texture's a
// vec3<u32>. (The body here only gives something back: naga keeps the function, and finishDxil writes another in its place)
function asFunctions(m, B, v, x, name) {
  const u32 = B.type(OP.TypeInt, 32, 0), v4 = B.type(OP.TypeVector, u32, 4), v3 = B.type(OP.TypeVector, u32, 3), nothing = B.type(OP.TypeVoid), place = x.dim === BUFFER ? u32 : v3;
  // (one: a texel's number; of 64 bits it is a pair, dxil-pairs.js, and a texel is that alone)
  const one = x.wide ? B.type(OP.TypeVector, u32, 2) : u32, four = x.wide ? one : v4;
  const defs = B.defs(), types = defs.types, fns = new Map(), bodies = [], loaded = new Set(), pointers = new Map(), typeOf = (id) => defs.get(id)[1], widthOf = (t) => (opOf(types.get(t)) === OP.TypeVector ? types.get(t)[3] : 1);
  const uints = (n) => (n === 1 ? u32 : n === 4 ? v4 : n === 3 ? v3 : B.type(OP.TypeVector, u32, n));
  const fn = (what, ret, ...args) => {
    let f = fns.get(what); if (f) return f; f = B.id(); fns.set(what, f); x.used.add(what); name(f, `${x.name}_${what}x`);
    const seven = B.constant(u32, 7), r = B.id(), wide = ret === v4 ? 4 : ret === v3 ? 3 : ret !== nothing && ret !== u32 ? 2 : 0;
    bodies.push(ins(OP.Function, ret, f, 0, B.type(OP.TypeFunction, ret, ...args)), ...args.map((a) => ins(OP.FunctionParameter, a, B.id())), ins(OP.Label, B.id()),
      ...(ret === nothing ? [ins(OP.Return)] : wide ? [ins(OP.CompositeConstruct, ret, r, ...Array(wide).fill(seven)), ins(OP.ReturnValue, r)] : [ins(OP.ReturnValue, seven)]), ins(OP.FunctionEnd));
    return f;
  };
  // (an integer or a float, or a vector of them, as so many u32: what is missing is 0)
  const bitsOf = (id, n, out) => {
    const has = widthOf(typeOf(id)); let r = id; if (typeOf(id) !== uints(has)) { r = B.id(); out.push(ins(OP.Bitcast, uints(has), r, id)); }
    if (has === n) return r; const w = B.id(); out.push(ins(OP.CompositeConstruct, uints(n), w, r, ...Array(n - has).fill(B.constant(u32, 0)))); return w;
  }, valueOf = (id, n, out) => (x.wide ? id : bitsOf(id, n, out));
  // (and back: the first of them, as the type that was asked for)
  const give = (i, r, n, out) => {
    const want = widthOf(i[1]); let w = r;
    if (want < n) { w = B.id(); out.push(want === 1 ? ins(OP.CompositeExtract, u32, w, r, 0) : ins(OP.VectorShuffle, uints(want), w, r, r, ...Array.from({ length: want }, (_, k) => k))); }
    out.push(i[1] === uints(want) ? ins(OP.CopyObject, i[1], i[2], w) : ins(OP.Bitcast, i[1], i[2], w));
  };
  // (an atomic of 64 bits gives nothing back where nothing asks for it: a browser's cannot)
  const asked = new Set(); if (x.wide) for (const i of m.insts) if (opOf(i) >= OP.Function && opOf(i) !== OP.Decorate && opOf(i) !== OP.MemberDecorate) for (const k of reads(i)) asked.add(i[k]);
  const gives = new Set(m.insts.filter((i) => x.wide && ATOMICS[opOf(i)] && asked.has(i[2])).map((i) => opOf(i))); x.gives = new Set([...gives].map((op) => ATOMICS[op]));
  const at = (id, out) => bitsOf(id, x.dim === BUFFER ? 1 : 3, out), m0 = { insts: m.insts.slice() };
  eachInFunctions(m, (i, out) => {
    const op = opOf(i), target = op === 228 ? i[1] : i[3];
    if (op === OP.Load && i[3] === v) { loaded.add(i[2]); return; }
    if (op === OP.ImageTexelPointer && i[3] === v) { pointers.set(i[2], at(i[4], out)); return; }
    if ((op === OP.ImageFetch || op === OP.ImageRead) && loaded.has(i[3])) { const p = at(i[4], out), r = B.id(); if (x.wide) { x.nearest = x.nearest !== false && askedIfNearer(m0, i[2]); out.push(ins(OP.FunctionCall, four, i[2], fn('load', four, place), p)); return; } out.push(ins(OP.FunctionCall, four, r, fn('load', four, place), p)); give(i, r, 4, out); return; }
    if (op === OP.ImageWrite && loaded.has(i[1])) { const p = at(i[2], out), w = valueOf(i[3], 4, out); out.push(ins(OP.FunctionCall, nothing, B.id(), fn('store', nothing, place, four), p, w)); return; }
    if ((op === OP.ImageQuerySize || op === OP.ImageQuerySizeLod) && loaded.has(i[3])) {
      const r = B.id(), buffer = x.dim === BUFFER; out.push(ins(OP.FunctionCall, buffer ? u32 : v3, r, buffer ? fn('len', u32) : fn('dims', v3))); give(i, r, buffer ? 1 : 3, out); return;
    }
    if (ATOMICS[op] && pointers.has(target)) {
      const p = pointers.get(target), silent = op === 228 || (x.wide && !gives.has(op)), args = (op === 228 ? [i[4]] : i.slice(op === 230 ? 7 : 6)).map((a) => valueOf(a, 1, out)), f = fn(ATOMICS[op], silent ? nothing : one, place, ...args.map(() => one));
      if (silent) { out.push(ins(OP.FunctionCall, nothing, B.id(), f, p, ...args)); return; } if (x.wide) { out.push(ins(OP.FunctionCall, one, i[2], f, p, ...args)); return; }
      const r = B.id(); out.push(ins(OP.FunctionCall, one, r, f, p, ...args)); give(i, r, 1, out); return;
    }
    out.push(i);
  }, () => bodies);
}

// ---- after naga ----
const T = { f: 'f32', u: 'u32', i: 'i32' }, XYZW = 'xyzw', vec = (ty, n) => (n === 1 ? T[ty] : `vec${n}<${T[ty]}>`);
export function finishDxil(wgsl, made, geometry = null) {
  const { info } = made, { stage } = info, notes = new Set(info.notes ?? []);
  let code = made.rays ? raysOut(wgsl, made.rays) : wgsl;
  code = code.replace(/(@binding\(\d+\))\s*\n\s*var/g, '$1 var').replace(/\b(cb|t|s|u)(\d+)(_[a-z]+)?x\b/g, (x, c, n, f) => `${c}${n}${f ?? ''}`).replace(/\b(run|emit|cut|same)x\b/g, '$1').replace(/\b(from|to)_(\d+)x\b/g, '$1_$2');
  const enables = []; code = code.replace(/^enable [^\n]*;\n/gm, (l) => { enables.push(l.trim()); return ''; }).replaceAll('subgroupBallot()', 'subgroupBallot(true)');   // (all of a wave: a browser wants it said)
  // a buffer in a structure of one array is that array; constants read at a row the shader works out are Direct3D's largest
  // buffer (docs/spec/shaders.md#the-rows-of-a-constant-buffer)
  const structs = new Map(Array.from(code.matchAll(/^struct (\w+) \{\n\s*(\w+): (array<[^;\n]*>),?\n\}\n/gm), (x) => [x[1], { member: x[2], type: x[3] }])), flat = [];
  code = code.replace(/^(@group\(\d\) @binding\(\d+\) var<(?:uniform|storage[^>]*)> ((?:cb|t|u)\d+): )(\w+);/gm, (x, head, n, type) => { const s = structs.get(type); if (!s) return x; flat.push({ n, ...s }); return `${head}${s.type};`; });
  for (const { n, member } of flat) code = code.replace(new RegExp(`\\(?\\b${n}\\.${member}\\b\\)?`, 'g'), (x) => (x.startsWith('(') && x.endsWith(')') ? n : x.replace(`.${member}`, '')));
  for (const { n } of flat) if (n.startsWith('cb') && new RegExp(`\\b${n}\\[(?!\\d+[iu]?\\])`).test(code)) code = code.replace(new RegExp(`(var<uniform> ${n}: array<.*), \\d+>;`), `$1, ${CB_ROWS}>;`);
  for (const s of structs.keys()) if (code.split(new RegExp(`\\b${s}\\b`)).length === 2) code = code.replace(new RegExp(`^struct ${s} \\{\\n[^}]*\\}\\n+`, 'm'), '');
  // (naga leaves the access out where it is only read. Direct3D's u registers are bound to be written all the same)
  code = code.replace(/^(@group\((\d)\) @binding\(\d+\) var<storage)>/gm, (x, head, g) => `${head}, ${g === '3' ? 'read_write' : 'read'}>`);
  // storage textures: the format the back end reads and changes, by the shader's type
  code = code.replace(/^(@group\(3\) @binding\((\d+)\) var u\d+: texture_storage_\w+)<(\w+), ?(\w+)>;/gm, (x, head, b, was, access) => {
    const rw = access !== 'write', ty = /uint$/.test(was) ? 'u' : /sint$/.test(was) ? 'i' : 'f', format = rw ? { f: 'r32float', u: 'r32uint', i: 'r32sint' }[ty] : { f: 'rgba16float', u: 'rgba32uint', i: 'rgba32sint' }[ty];
    const res = info.resources.find((r) => r.group === 3 && r.binding === +b); if (res) res.format = format;
    return `${head}<${format}, ${rw ? 'read_write' : 'write'}>;`;
  });
  // (which buffers it writes and reads too)
  for (const { n } of flat) if (n[0] === 'u') { const res = info.resources.find((r) => r.group === 3 && r.binding === +n.slice(1)); if (res && new RegExp(`(?:=|\\()[^=\\n]*\\b${n}\\[`).test(code)) res.loads = true; }

  // the functions that stand for accesses, as they are
  const head = [], functions = [];
  for (const x of [...made.typed, ...made.texels]) for (const what of x.used) code = code.replace(new RegExp(`^(?:@must_use\\s*\\n)?fn ${x.name}_${what}\\([^]*?^\\}\\n+`, 'm'), '');
  if (made.typed.length) {
    const others = (code.match(/ var<uniform> /g) || []).length + (code.match(/ var u\d+: texture_storage_/g) || []).length + made.texels.length;
    const t = typedParts(stage, made.typed, others); head.push(...t.head); functions.push(...t.functions); if (t.places) info.resources.push(t.places); for (const n of t.notes) notes.add(n);
  }
  for (const x of made.texels) {
    if (x.cls === 'f') throw new Error(`${x.name}: atomics on a texture of floats`);
    const words = texelWords(x.name, x.binding, true), p = `&${x.name}[${x.name}_at(p)]`; if (x.wide) words[0] = words[0].replace('atomic<u32>', 'atomic<u64>'); head.push(words[0], words[1]); functions.push(words[2]);
    if (x.used.has('dims')) functions.push(`fn ${x.name}_dims() -> vec3<u32> { return ${x.name}_size.xyz; }`);
    if (x.wide) functions.push(...wideFunctions(x, p));
    else {
      if (x.used.has('load')) functions.push(`fn ${x.name}_load(p: vec3<u32>) -> vec4<u32> { return vec4<u32>(atomicLoad(${p}), 0u, 0u, 1u); }`);
      if (x.used.has('store')) functions.push(`fn ${x.name}_store(p: vec3<u32>, v: vec4<u32>) { atomicStore(${p}, v.x); }`);
      functions.push(...atomicFunctions(x.name, x.used, 'p: vec3<u32>', `${x.name}_at(p)`));
    }
    Object.assign(x.res, { texels: true, ...(x.wide ? { wide: true, ...(x.nearest ? { nearest: true } : {}) } : {}), ...(x.used.has('load') ? { loads: true } : {}) }); delete x.res.format; info.resources.push(texelSize(x.binding));
    notes.add(`${x.name}: a texture with atomics, bound as a buffer of its texels (one word each) and its size at binding ${64 + x.binding}`);
  }
  if (stage === 'compute') code = asParameters(code, made.same, head, functions); else code = code.slice(0, code.lastIndexOf('@fragment'));
  // a geometry shader's: its vertex shader's module has it (geometry)
  if (made.makes) return besideVertexDxil(made, [...head, code.trim(), ...functions].join('\n'), notes, enables);
  const main = stage === 'compute' ? '' : entryPoint(made, notes, enables, geometry);
  if (geometry) { info.resources.push(...geometry.resources); joinedFits([...head, code, geometry.text].join('\n'), info.resources, geometry.resources); functions.push(geometry.text); for (const e of geometry.enables) if (!enables.includes(e)) enables.push(e); for (const n of geometry.notes) notes.add(n); }
  if (notes.size) info.notes = [...notes];
  return { wgsl: ['// generated by tools/shader-prep.mjs (web/gpu/dxil-prep.js)', ...enables, 'diagnostic(off, derivative_uniformity);', '', ...head, code.trim(), '', ...functions, ...(main ? [main] : [])].join('\n') + '\n', info };
}

// The functions of a texture of 64-bit integers, whose numbers are pairs, the low half first (dxil-pairs.js); p: the word
export const LONG = '(u64(v.y) << 32u) | u64(v.x)', PAIR = 'return vec2<u32>(u32(w), u32(w >> 32u));';
function wideFunctions({ name, used, gives }, p) {
  const plain = { add: 'atomicAdd', min: 'atomicMin', max: 'atomicMax', and: 'atomicAnd', or: 'atomicOr', xor: 'atomicXor', exchange: 'atomicExchange' }, out = [];
  for (const w of used) {
    if (w === 'dims') continue;
    if (w === 'load') out.push(`fn ${name}_load(p: vec3<u32>) -> vec2<u32> { let w = atomicLoad(${p}); ${PAIR} }`);
    else if (w === 'store') out.push(`fn ${name}_store(p: vec3<u32>, v: vec2<u32>) { atomicStore(${p}, ${LONG}); }`);
    else if (!plain[w]) throw new Error(`${name}: the atomic operation "${w}" on 64 bits`);
    else out.push(`fn ${name}_${w}(p: vec3<u32>, v: vec2<u32>)${gives.has(w) ? ` -> vec2<u32> { let w = ${plain[w]}(${p}, ${LONG}); ${PAIR} }` : ` { ${plain[w]}(${p}, ${LONG}); }`}`);
  }
  return out;
}

// A compute shader's entry point: what a thread is told of itself (its group's number, its own) goes to the shader's function as
// parameters. naga keeps it in private variables, and what is in one a browser takes for another thing in each thread of the group:
// it then refuses a barrier in a loop that counts from the group's number. same: the group's conditions are asked for (dxil-group.js)
function asParameters(code, same, head, functions) {
  const main = /^(@compute[^\n]*\n)fn main\((.*)\) \{\n([^]*?)^\}\n/m.exec(code); if (!main) return code;
  let params = main[2]; const rest = code.replace(main[0], ''), parts = rest.split(/^(?=fn )/m), own = parts.findIndex((t) => t.startsWith('fn run() {')), taken = [], keep = []; if (own < 0) return code;
  for (const line of main[3].split('\n')) {
    const set = /^ *(\w+) = (\w+);$/.exec(line), type = set && new RegExp(`^var<private> ${set[1]}: ([^=;\\n]+);\\n`, 'm').exec(rest)?.[1], says = set && new RegExp(`\\b${set[1]}\\b`);
    if (type && parts.every((t, k) => k === own || !says.test(t.replace(new RegExp(`^var<private> ${set[1]}: .*\\n`, 'm'), ''))) && !new RegExp(`^ *${set[1]}\\b[^=\\n]* = `, 'm').test(parts[own])) taken.push({ name: set[1], type, from: set[2] }); else keep.push(line);
  }
  if (same) {
    let index = /@builtin\(local_invocation_index\) (\w+)/.exec(params)?.[1]; if (!index) { index = '_i'; params += `${params && ', '}@builtin(local_invocation_index) _i: u32`; }
    keep.unshift(`    _index = ${index};`); head.push('var<workgroup> _first: u32;', 'var<private> _index: u32;');
    functions.push('fn _same(v: u32) -> u32 { if (_index == 0u) { _first = v; } return workgroupUniformLoad(&_first); }');
  }
  parts[own] = parts[own].replace('fn run() {', `fn run(${taken.map((v) => `${v.name}: ${v.type}`).join(', ')}) {`); let text = parts.join('');
  for (const v of taken) text = text.replace(new RegExp(`^var<private> ${v.name}: .*\\n`, 'm'), '');
  if (same) text = text.replace(/^(?:@must_use\s*\n)?fn same\([^]*?^\}\n+/m, '').replace(/\bsame\(/g, '_same(');
  return `${text}${main[1]}fn main(${params}) {\n${keep.join('\n').replace(/\brun\(\);/, `run(${taken.map((v) => v.from).join(', ')});`)}}\n`;
}

// WebGPU's bindings are below 1,000, and those of a pixel shader's own go up by 500 (backend.js). dxil2spv puts register r of space s at r + 100 s, and
// Unreal Engine has samplers in space 1000: a register whose binding would be 1,000 or more, in a pixel shader 500 or more, goes where space 4's are, or to
// the next place there that is free
export function smallPlaces(m, info) {
  const end = info.stage === 'pixel' ? 500 : 1000, sets = new Map(m.insts.filter((i) => opOf(i) === OP.Decorate && i[2] === DEC.DescriptorSet).map((i) => [i[1], i[3]])), at = m.insts.filter((i) => opOf(i) === OP.Decorate && i[2] === DEC.Binding && sets.get(i[1]) < 4), taken = new Map();
  if (!at.some((i) => i[3] >= end) || m.insts.some((i) => opOf(i) === OP.Capability && i[1] === 4472)) return;   // (rays: the native host's alone, with places of their own)
  const places = (set) => taken.get(set) ?? taken.set(set, new Map(at.filter((i) => sets.get(i[1]) === set && i[3] < end).map((i) => [i[3], i[3]]))).get(set);   // (of a set: what has each place)
  const small = (set, b) => {
    if (b < end) return b; const l = places(set);
    for (let n = 0; n < 100; n++) { const p = 400 + (b + n) % 100; if (!l.has(p) || l.get(p) === b) { l.set(p, b); return p; } }
    throw new Error(`no place for binding ${b} of set ${set}`);
  };
  for (const i of at) i[3] = small(sets.get(i[1]), i[3]);
  for (const r of info.resources) r.binding = small(r.group, r.binding);
}

// (the register of the layer, in a geometry shader's outputs and a pixel shader's inputs)
const LAYER_NAME = 'SV_RENDERTARGETARRAYINDEX';
// A geometry shader's code for its vertex shader's module (dxbc2wgsl.js besideVertex): the functions emit() and cut() with what
// they do, and what is kept of a vertex, its outputs as they were when it was emitted
function besideVertexDxil({ info, io, osg, makes }, code, notes, enables) {
  const outs = new Set(io.filter((v) => v.out).map((v) => v.name.replace(/\[\d+\]$/, ''))), layer = io.find((v) => v.out && v.builtin === 9), kept = [];
  for (const n of outs) kept.push(`var<private> ${n.replace('to', 'kept')}: ${new RegExp(`^var<private> ${n}: ([^=;]+)`, 'm').exec(code)[1].trim()};`);
  const save = [...outs].map((n) => `${n.replace('to', 'kept')} = ${n}; `).join(''), text = code.replace(/^(?:@must_use\s*\n)?fn (?:emit|cut)\([^]*?^\}\n*/gm, '');
  const own = [...kept, ...emitter(makes, save, layer ? (layer.kind === 'i' ? `bitcast<u32>(${layer.name})` : layer.name) : ''), 'fn emit() { if (!_whole) { _ = _emit(); } }', `fn cut() {${makes.length ? '' : ' if (!_whole) { _since = 0u; }'} }`];
  const { text: named, resources } = besideVertex([text, ...own].join('\n'), info), g = (n) => `g_${n}`;
  return { text: named, resources, notes, enables, makes, osg, ins: io.filter((v) => !v.out).map((v) => ({ ...v, name: g(v.name), id: v.id && g(v.id) })), outs: io.filter((v) => v.out).map((v) => ({ ...v, name: v === layer ? 'g__lead' : g(v.name.replace('to', 'kept')), kind: v === layer ? 'u' : v.kind })) };
}
function entryPoint({ info, passed, io: mine, isg, osg: gives, early }, notes, enables, geometry = null) {
  // (geometry: of a vertex shader whose geometry shader makes triangles, whose outputs are the shader's)
  const io = geometry ? [...mine.filter((v) => !v.out), ...geometry.outs] : mine, osg = geometry ? geometry.osg : gives;
  const own = [], vertex = info.stage === 'vertex', ins = [], outs = [], before = [], after = [], byReg = (out) => { const l = new Map(); for (const v of io) if (v.out === out && v.builtin === undefined) l.set(v.reg, [...(l.get(v.reg) ?? []), v]); return [...l].sort((a, b) => a[0] - b[0]); };
  const typeOf = (vs) => (vs.every((v) => v.kind === 'f') ? 'f' : vs.find((v) => v.kind !== 'f').kind), once = (l, x) => { if (!l.includes(x)) l.push(x); };
  // a private variable from its components of a register, and the other way round
  const take = (v, ty, from) => {
    const part = v.n === 4 ? from : `${from}.${XYZW.slice(v.at, v.at + v.n)}`, e = v.kind === ty ? part : `bitcast<${vec(v.kind, v.n)}>(${part})`;
    before.push(`${v.name} = ${v.half ? `${v.n === 1 ? 'f16' : `vec${v.n}<f16>`}(${e})` : e};`);
  };
  const give = (vs, ty) => {
    const c = Array(4).fill(ty === 'f' ? '0.0f' : ty === 'u' ? '0u' : '0i');
    for (const v of vs) for (let k = 0; k < v.n; k++) { const e = v.n === 1 ? v.name : `${v.name}.${XYZW[k]}`, w = v.half ? `f32(${e})` : e; c[v.at + k] = v.kind === ty ? w : `bitcast<${T[ty]}>(${w})`; }
    return vs.length === 1 && vs[0].n === 4 && !vs[0].half && vs[0].kind === ty ? vs[0].name : `vec4<${T[ty]}>(${c.join(', ')})`;
  };
  if (early && !vertex) { info.early = true; once(ins, '@builtin(position) pos: vec4<f32>'); before.push(EARLY); }
  for (const v of io) if (!v.out && v.builtin !== undefined) {
    const as = (e) => (v.kind === 'i' ? `bitcast<i32>(${e})` : e);
    switch (v.builtin) {
    case 42: case 5: if (geometry) { before.push(`${v.name} = ${as('_id[k]')};`); break; } once(ins, '@builtin(vertex_index) vid: u32'); before.push(`${v.name} = ${as('i.vid')};`); notes.add('SV_VertexID is WebGPU\'s vertex_index: the host draws with a base vertex of 0'); break;
    case 43: case 6: once(ins, '@builtin(instance_index) iid: u32'); before.push(`${v.name} = ${as('i.iid')};`); notes.add('SV_InstanceID is WebGPU\'s instance_index: the host draws with a first instance of 0'); break;
    case 15: once(ins, '@builtin(position) pos: vec4<f32>'); before.push(`${v.name} = i.pos${v.n < 4 ? `.${XYZW.slice(0, v.n)}` : ''};`); break;
    case 17: once(ins, '@builtin(front_facing) ff: bool'); before.push(`${v.name} = i.ff;`); break;
    case 18: once(ins, '@builtin(sample_index) si: u32'); before.push(`${v.name} = ${as('i.si')};`); break;
    case 20: once(ins, '@builtin(sample_mask) cov: u32'); before.push(`${v.name}${v.array ? '[0]' : ''} = ${as('i.cov')};`); break;
    case 7: info.primitiveId = true; before.push(`${v.name} = ${as('0u')};${PRIMITIVE_ID}`); notes.add('SV_PrimitiveID reads 0, but where a geometry shader writes it'); break;
    // (the layer: a varying at the register the signatures give it, which a vertex shader joined to a geometry shader writes)
    case 9: { const e = isg.find((x) => x.name.toUpperCase() === LAYER_NAME); if (e && !vertex) { const r = e.register, shared = byReg(false).find(([q]) => q === r), at = `i.l${r}.${XYZW[Math.log2(e.mask & -e.mask) | 0]}`; if (!shared) ins.push(`@location(${r}) @interpolate(flat) l${r}: vec4<u32>`); before.push(`${v.name} = ${as(shared && typeOf(shared[1]) !== 'u' ? `bitcast<u32>(${at})` : at)};`); if (!shared) own.push({ semantic: e.name, index: e.index, location: r, interpolation: 'flat' }); break; } }   // eslint-disable-line no-fallthrough
    case 10: before.push(`${v.name} = ${as('0u')};`); notes.add(`${v.builtin === 9 ? 'SV_RenderTargetArrayIndex' : 'SV_ViewportArrayIndex'} reads 0`); break;
    case 4424: case 4425: before.push(`${v.name} = ${as('0u')};`); break;   // (the first vertex and instance: Direct3D's numbers do not count them)
    default: throw new Error(`an input of SPIR-V's built-in ${v.builtin}`);
    }
  }
  if (vertex) {
    // (with a geometry shader: from what _inputs() leaves, the bits of its input at a register)
    for (const [r, vs] of byReg(false)) { const ty = typeOf(vs); if (geometry) { for (const v of vs) take(v, 'u', `v${r}`); for (const x of info.inputs) if (x.location === r) x.type = ty; continue; } ins.push(`@location(${r}) a${r}: vec4<${T[ty]}>`); for (const v of vs) take(v, ty, `i.a${r}`); }
    let layer = null; const pos = io.find((v) => v.out && v.builtin === 0);
    // (invariant: two shaders that work a position out alike give the same bits, as Direct3D promises)
    if (pos) { outs.push('@builtin(position) @invariant pos: vec4<f32>'); after.push(`o.pos = ${pos.name};`); }
    else { outs.push('@builtin(position) pos: vec4<f32>'); after.push('o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f);'); notes.add('a vertex shader without a position (for a geometry or hull shader): nothing it draws is seen'); }
    const all = byReg(true), regs = passed ? all.filter(([r]) => passed.regs.has(r)) : all; for (const [r, vs] of regs) { const ty = typeOf(vs); outs.push(`@location(${r}) ${ty === 'f' ? '@interpolate(perspective, center) ' : '@interpolate(flat) '}l${r}: vec4<${T[ty]}>`); after.push(`o.l${r} = ${give(vs, ty)};`); }
    for (const v of io) if (v.out && v.builtin !== undefined && v.builtin !== 0) {
      if (v.builtin === 3) { info.clipDistances = v.array || 1; enables.push('enable clip_distances;'); outs.push(`@builtin(clip_distances) clip: array<f32, ${v.array || 1}>`); after.push(`o.clip = ${v.array ? v.name : `array<f32, 1>(${v.name})`};`); }
      else if (v.builtin === 4) notes.add('SV_CullDistance is dropped: WebGPU has no cull distances');
      else if (v.builtin === 9) layer = v.kind === 'i' ? `bitcast<u32>(${v.name})` : v.name;
      else if (v.builtin === 10) notes.add('SV_ViewportArrayIndex is dropped: every triangle goes to the first viewport');
      else if (v.builtin !== 1) throw new Error(`a vertex output of SPIR-V's built-in ${v.builtin}`);
    }
    // (a geometry shader joined to it, dxil-geometry.js: the others are those it passes on, and the layer one of its own)
    const own = geometry && layer ? { to: osg.find((e) => e.name.toUpperCase() === LAYER_NAME) } : passed?.layer; if (own) layer = null;
    if (own) {
      const { reg, c, to } = own, vs = all.find(([r]) => r === reg)?.[1], v = geometry ? { n: 1, name: 'g__lead', kind: 'u' } : vs?.find((x) => c >= x.at && c < x.at + x.n); if (!v) throw new Error(`no output ${reg} for the layer`);
      const e = v.n === 1 ? v.name : `${v.name}.${XYZW[c - v.at]}`, at = Math.log2(to.mask & -to.mask) | 0, bits = v.kind === 'u' ? e : `bitcast<u32>(${e})`, shares = regs.find(([r]) => r === to.register), ty = shares && typeOf(shares[1]);
      if (shares) { after.push(`o.l${to.register}.${XYZW[at]} = ${ty === 'u' ? bits : `bitcast<${T[ty]}>(${bits})`};`); layer = ty === 'u' ? `o.l${to.register}.${XYZW[at]}` : `bitcast<u32>(o.l${to.register}.${XYZW[at]})`; }
      else outs.push(`@location(${to.register}) @interpolate(flat) l${to.register}: vec4<u32>`);
      if (!shares) after.push(`o.l${to.register} = vec4<u32>(${[0, 1, 2, 3].map((k) => (k !== at ? '0u' : bits)).join(', ')});`); layer ??= `o.l${to.register}.${XYZW[at]}`;
    }
    if (passed?.each) {   // (each of the first n layers: the pass's own, which layered() puts in the place of the 0)
      info.layer = true; after.push('var layer = 0u;', `${LAYER_EACH}${passed.each.n})`);
      const at = new Map(); for (const { reg, c } of passed.each.at) at.set(reg, [...(at.get(reg) ?? []), c]);
      for (const [r, cs] of at) { outs.push(`@location(${r}) @interpolate(flat) l${r}: vec4<u32>`); after.push(`o.l${r} = vec4<u32>(${[0, 1, 2, 3].map((k) => (cs.includes(k) ? 'layer' : '0u')).join(', ')});`); }
    }
    if (layer) { info.layer = true; after.push(`${LAYER}${layer})`); }
    info.outputs = osg.filter((e) => regs.some(([r]) => r === e.register)).map((e) => ({ semantic: e.name, index: e.index, location: e.register }));
  } else {
    info.varyings = own;
    for (const [r, vs] of byReg(false)) {
      const ty = typeOf(vs), v = vs[0], mode = ty !== 'f' ? 'flat' : `${v.linear ? 'linear' : 'perspective'}, ${v.sample ? 'sample' : v.centroid ? 'centroid' : 'center'}`;
      ins.push(`@location(${r}) @interpolate(${mode}) l${r}: vec4<${T[ty]}>`); for (const w of vs) take(w, ty, `i.l${r}`);
      for (const e of isg) if (e.register === r) info.varyings.push({ semantic: e.name, index: e.index, location: r, interpolation: mode });
    }
    info.outputs = [];
    for (const [r, vs] of byReg(true)) { const ty = typeOf(vs); outs.push(`@location(${r}) t${r}: vec4<${T[ty]}>`); after.push(`o.t${r} = ${give(vs, ty)};`); for (const e of osg) if (e.register === r) info.outputs.push({ semantic: e.name, index: e.index, location: r }); }
    for (const v of io) if (v.out && v.builtin !== undefined) {
      if (v.builtin === 22) { outs.push('@builtin(frag_depth) depth: f32'); after.push(`o.depth = ${v.name};`); }
      else if (v.builtin === 20) { outs.push('@builtin(sample_mask) mask: u32'); const e = `${v.name}${v.array ? '[0]' : ''}`; after.push(`o.mask = ${v.kind === 'i' ? `bitcast<u32>(${e})` : e};`); }
      else throw new Error(`a pixel output of SPIR-V's built-in ${v.builtin}`);
    }
  }
  if (geometry) return ofTriangles();
  const [I, O, attribute] = vertex ? ['VsIn', 'VsOut', '@vertex'] : ['PsIn', 'PsOut', '@fragment'];
  // the entry point of a vertex shader with a geometry shader that makes triangles: for each vertex of the primitive the vertex shader
  // and what the other reads of it, then the geometry shader up to this call's corner
  function ofTriangles() {
    const { makes, ins: reads } = geometry, { vertices, calls, triangles, instances } = makes, given = new Map(), pos = mine.find((v) => v.out && v.builtin === 0), lines = [], bits = new Map();
    for (const v of mine) if (v.out && v.builtin === undefined) given.set(v.reg, [...(given.get(v.reg) ?? []), v]);
    info.primitives = { vertices, calls }; notes.add(`with a geometry shader: at most ${triangles * instances} triangles of each primitive, ${calls} calls for them, and in each the vertex shader ${vertices === 1 ? 'once' : `${vertices} times`}`);
    if (info.resources.some((b) => ['cbv', 'srv', 'uav', 'sampler'].includes(b.kind) && b.binding >= GEOMETRY_SHIFT)) throw new Error('a vertex shader with a register past those of its geometry shader');
    const alone = []; for (const v of reads) if (v.builtin === 7) alone.push(`${v.name} = ${v.kind === 'i' ? 'bitcast<i32>(_prim)' : '_prim'};`); else if (v.builtin === 8) { const e = `(i.vid % ${calls}u) / ${3 * triangles}u`; alone.push(`${v.name} = ${v.kind === 'i' ? `bitcast<i32>(${e})` : e};`); } else if (v.builtin === 0) { if (pos) bits.set(v, pos.name); } else if (v.builtin !== undefined) throw new Error(`a geometry shader's input of SPIR-V's built-in ${v.builtin}`);
    for (let k = 0; k < vertices; k++) {
      lines.push(`_inputs(_id[${k}], i.iid);`, ...before.map((x) => x.replace('_id[k]', `_id[${k}]`)), 'run();');
      for (const v of reads) if (v.of) {
        const to = `${v.id}[${k}]${v.element}`; if (v.builtin === 0) { if (pos) lines.push(`${to} = ${pos.name};`); continue; }
        const from = given.get(v.reg); if (!from) continue; const e = give(from, 'u'), part = v.n === 4 ? e : `${e.startsWith('vec4') ? e : `(${e})`}.${XYZW.slice(v.at, v.at + v.n)}`, x = v.kind === 'u' ? part : `bitcast<${vec(v.kind, v.n)}>(${part})`;
        lines.push(`${to} = ${v.half ? `${v.n === 1 ? 'f16' : `vec${v.n}<f16>`}(${x})` : x};`);
      }
    }
    const inputs = [...new Set(io.filter((v) => !v.out && v.builtin === undefined).map((v) => v.reg))].map((r) => `var<private> v${r}: vec4<u32>;`), numbers = ['@builtin(vertex_index) vid: u32', '@builtin(instance_index) iid: u32'];
    return [...inputs, ...noVertices(vertices), 'struct VsIn {', ...numbers.map((s) => `  ${s},`), '}', 'struct VsOut {', ...outs.map((s) => `  ${s},`), '}', '@vertex', 'fn main(i: VsIn) -> VsOut {', '  var o: VsOut;', '  o.pos = vec4<f32>(2.0f, 2.0f, 2.0f, 1.0f);   // (no triangle: outside the clip volume)', DRAWN, `  if (!_primitive(i.vid / ${calls}u)) { return o; }`,
      ...lines.map((s) => `  ${s}`), `  let call = i.vid % ${calls}u;`, ...alone.map((s) => `  ${s}`), ...cornerOf(makes), '  g_run();', '  if (!g__whole) { return o; }', ...after.map((s) => `  ${s}`), '  return o;', '}'].join('\n');
  }
  return [...(ins.length ? [`struct ${I} {`, ...ins.map((s) => `  ${s},`), '}'] : []), ...(outs.length ? [`struct ${O} {`, ...outs.map((s) => `  ${s},`), '}'] : []), attribute,
    `fn main(${ins.length ? `i: ${I}` : ''})${outs.length ? ` -> ${O}` : ''} {`, ...before.map((s) => `  ${s}`), '  run();', ...(outs.length ? [`  var o: ${O};`, ...after.map((s) => `  ${s}`), '  return o;'] : []), '}'].join('\n');
}

export { reads };
