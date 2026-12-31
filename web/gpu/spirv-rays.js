// SPDX-License-Identifier: GPL-2.0-or-later
// spirv-rays: what a SPIR-V module of a ray tracing program has that naga does not read (naga 31 reads neither, and
// writes no ray queries as WGSL), taken out before naga (spirv-prep.js rewrite) and put into its WGSL after (finish).
//
//   bufferPointers  a pointer to a buffer that comes from the push constants (GLSL's buffer_reference; the storage class
//                   PhysicalStorageBuffer): the buffer becomes a storage buffer of the shader's own, at
//                   @group(3) @binding(POINTER_BINDING and up), and the JSON says where in the push constants its address
//                   is ("pointer", in bytes): the back end binds what is at that address. An address worked out in
//                   the shader, or read from a buffer, is refused: nobody could say then what to bind. A storage buffer
//                   is bound at a multiple of 256 bytes, an address may be at any word: where the buffer is an array of
//                   words, the shader adds the address's last 8 bits to its index, and the JSON says so ("words").
//   rayQueries      each operation on a ray query becomes a call of a function pisco_rq_<what>, with a stand-in body,
//                   and a ray query a structure PiscoRayQuery, a variable of the function that uses it (a function that is
//                   given one is put in place of its calls first: spirv-inline.js). raysOut then
//                   puts in place of each call what a device has: 'hardware', WGSL's ray queries as wgpu has them
//                   (enable wgpu_ray_query: naga takes them on a function's own variable only, so no functions of
//                   ours). A top level acceleration structure is `var <name>: acceleration_structure` at the binding
//                   of a sampled image (srv).
import { inlineGiven } from './spirv-inline.js';
export const POINTER_BINDING = 980, RK_STRUCTURE = 16;   // (16: DXIL's kind of a ray tracing acceleration structure)
const OP = { Name: 5, Extension: 10, MemoryModel: 14, EntryPoint: 15, Capability: 17, TypeVoid: 19, TypeBool: 20, TypeInt: 21, TypeFloat: 22, TypeVector: 23, TypeMatrix: 24, TypeStruct: 30, TypePointer: 32, TypeFunction: 33,
  TypeForwardPointer: 39, ConstantFalse: 42, Constant: 43, ConstantNull: 46, Function: 54, FunctionParameter: 55, FunctionEnd: 56, FunctionCall: 57, Variable: 59, Load: 61, Store: 62, AccessChain: 65, InBoundsAccessChain: 66,
  Decorate: 71, MemberDecorate: 72, CopyObject: 83, ConvertUToPtr: 120, Bitcast: 124, Label: 248, Return: 253, ReturnValue: 254, TypeRayQuery: 4472, TypeStructure: 5341 };
const SC = { UniformConstant: 0, Function: 7, PushConstant: 9, StorageBuffer: 12, Physical: 5349 };
const opOf = (i) => i[0] & 0xFFFF, ins = (op, ...w) => [((w.length + 1) << 16) | op, ...w];
const words = (str) => { const b = new TextEncoder().encode(str), w = new Uint32Array(Math.floor(b.length / 4) + 1); new Uint8Array(w.buffer).set(b); return Array.from(w); };
const text = (i, k) => { let s = ''; for (; k < i.length; k++) for (let b = 0; b < 4; b++) { const c = (i[k] >>> (8 * b)) & 0xFF; if (!c) return s; s += String.fromCharCode(c); } return s; };
const isType = (op) => (op >= 19 && op <= 39) || op === OP.TypeStructure || op === OP.TypeRayQuery;
// the module's types by id, and what defines each other id (B.defs() of spirv-prep.js, which knows no ray query)
function known(m) {
  const types = new Map(), defs = new Map(), consts = new Map(); let at = m.insts.findIndex((i) => isType(opOf(i))); if (at < 0) at = 0;
  for (const i of m.insts) if (isType(opOf(i))) types.set(i[1], i);
  for (const i of m.insts.slice(at)) if (i.length > 2 && !isType(opOf(i)) && types.has(i[1]) && !defs.has(i[2])) { defs.set(i[2], i); if (opOf(i) === OP.Constant && i.length === 4) consts.set(i[2], i[3]); }
  return { types, defs, consts };
}
const drop = (m, dead) => { m.insts = m.insts.filter((i) => !dead.has(i)); };

export function bufferPointers(m, B, fixes) {
  const out = new Map(); let { types, defs, consts } = known(m);
  const physical = new Set([...types.values()].filter((i) => opOf(i) === OP.TypePointer && i[2] === SC.Physical).map((i) => i[1]));
  if (!physical.size) return out;
  const u32 = B.type(OP.TypeInt, 32, 0), pair = B.type(OP.TypeVector, u32, 2);
  // (a pointer kept in memory, a member of the push constants, is its two words)
  for (const i of m.insts) {
    if (opOf(i) === OP.TypeStruct) { for (let k = 2; k < i.length; k++) if (physical.has(i[k])) i[k] = pair; } else if (opOf(i) === OP.TypePointer && i[2] !== SC.Physical && physical.has(i[3])) i[3] = pair;
  }
  const offsets = new Map(); for (const i of m.insts) if (opOf(i) === OP.MemberDecorate && i[3] === 35) offsets.set(`${i[1]}/${i[2]}`, i[4]);
  // where in the push constants the value of an id was loaded from: its offset in bytes
  const place = (id) => {
    const d = defs.get(id); if (!d) return undefined;
    if (opOf(d) === OP.Bitcast || opOf(d) === OP.CopyObject || opOf(d) === OP.ConvertUToPtr) return place(d[3]);
    if (opOf(d) !== OP.Load) return undefined;
    const c = defs.get(d[3]); if (!c || (opOf(c) !== OP.AccessChain && opOf(c) !== OP.InBoundsAccessChain)) return undefined;
    const v = defs.get(c[3]); if (!v || opOf(v) !== OP.Variable || v[3] !== SC.PushConstant) return undefined;
    let t = types.get(v[1])[3], at = 0;
    for (const k of c.slice(4)) { const n = consts.get(k), s = types.get(t); if (n === undefined || opOf(s) !== OP.TypeStruct) return undefined; at += offsets.get(`${t}/${n}`) ?? 0; t = s[2 + n]; }
    return at;
  };
  // (an array of words and nothing else: OpTypeStruct of an OpTypeRuntimeArray, 4 bytes from one to the next)
  const strides = new Map(); for (const i of m.insts) if (opOf(i) === OP.Decorate && i[2] === 6) strides.set(i[1], i[3]);
  const ofWords = (type) => { const st = types.get(types.get(type)[3]), a = st && opOf(st) === OP.TypeStruct && st.length === 3 ? types.get(st[2]) : null; return !!a && opOf(a) === 29 && strides.get(a[1]) === 4 && [OP.TypeInt, OP.TypeFloat].includes(opOf(types.get(a[2]))); };
  const vars = new Map(), same = new Map(), dead = new Set(), low = new Map();   // (low: of a pointer, the chain to its two words)
  for (const i of m.insts) {
    const op = opOf(i);
    if (!physical.has(i[1]) || isType(op) || op === OP.Name || op === OP.Decorate || op === OP.MemberDecorate) continue;
    if (op === OP.AccessChain || op === OP.InBoundsAccessChain) continue;   // (into what a pointer points at)
    if (op !== OP.Bitcast && op !== OP.ConvertUToPtr && op !== OP.Load && op !== OP.CopyObject) throw new Error(`a pointer to a buffer made by op ${op}`);
    const at = place(op === OP.Load ? i[2] : i[3]); if (at === undefined) throw new Error('a pointer to a buffer that is not a push constant as it is');
    const key = `${at}/${i[1]}`; let v = vars.get(key);
    if (!v) { v = B.id(); vars.set(key, v); out.set(v, { pointer: at, binding: POINTER_BINDING + out.size, type: i[1], words: ofWords(i[1]) }); }
    if (out.get(v).words) { let d = op === OP.Load ? i : defs.get(i[3]); while (opOf(d) !== OP.Load) d = defs.get(d[3]); low.set(i[2], defs.get(d[3])); }
    same.set(i[2], v); dead.add(i);
  }
  drop(m, dead);
  if (low.size) {   // the index of each access, and the words the address is past a multiple of 256
    const word = B.type(OP.TypePointer, SC.PushConstant, u32), zero = B.constant(u32, 0), mask = B.constant(u32, 255), two = B.constant(u32, 2), l = [];
    for (const i of m.insts) {
      if ((opOf(i) === OP.AccessChain || opOf(i) === OP.InBoundsAccessChain) && low.has(i[3]) && i.length > 5) {
        const [p, w, a, b, c, n] = [B.id(), B.id(), B.id(), B.id(), B.id(), B.id()], t = defs.get(i[5])[1];
        l.push(ins(OP.AccessChain, word, p, ...low.get(i[3]).slice(3), zero), ins(OP.Load, u32, w, p), ins(199, u32, a, w, mask), ins(194, u32, b, a, two), ins(OP.Bitcast, t, c, b), ins(128, t, n, i[5], c)); i[5] = n;
      }
      l.push(i);
    }
    m.insts = l;
  }
  for (const i of m.insts) {
    const op = opOf(i);
    if (op === OP.TypePointer && i[2] === SC.Physical) i[2] = SC.StorageBuffer;
    else if (op === OP.AccessChain || op === OP.InBoundsAccessChain) { if (same.has(i[3])) i[3] = same.get(i[3]); }
    else if (op === OP.Load) { if (same.has(i[3])) i[3] = same.get(i[3]); if (i.length > 4) i.length = 4; }   // (Aligned: WGSL's is the type's)
    else if (op === OP.Store) { if (same.has(i[1])) i[1] = same.get(i[1]); if (i.length > 3) i.length = 3; }
    else if (op === OP.MemoryModel && i[1] === 5348) i[1] = 0;   // PhysicalStorageBuffer64 -> Logical
    else if (!isType(op) && op !== OP.Name && op !== OP.Decorate && op !== OP.MemberDecorate && i.slice(2).some((id) => same.has(id)) && defs.has(i[2])) throw new Error(`a pointer to a buffer used by op ${op}`);
  }
  for (const [v, { type }] of out) B.global(ins(OP.Variable, type, v, SC.StorageBuffer));
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.TypeForwardPointer || (opOf(i) === OP.Capability && i[1] === 5347) || (opOf(i) === OP.Extension && /physical_storage_buffer|buffer_reference/.test(text(i, 1)))));
  fixes.push(`${out.size} buffers by their addresses`); return out;
}

// what a ray query is asked: opcode -> [name, the result's type, WGSL of the answer from the hit]. Which hit is a constant,
// 0 the candidate, 1 the committed one
const ASK = {
  4479: ['type', 'u32'], 6018: ['t', 'f32', 't'], 6019: ['custom', 'u32', 'instance_custom_data'], 6020: ['instance', 'u32', 'instance_index'], 6021: ['record', 'u32', 'sbt_record_offset'],
  6022: ['geometry', 'u32', 'geometry_index'], 6023: ['primitive', 'u32', 'primitive_index'], 6024: ['barycentrics', 'vec2<f32>', 'barycentrics'], 6025: ['front', 'bool', 'front_face'],
  6031: ['to_world', 'mat4x3<f32>', 'object_to_world'], 6032: ['to_object', 'mat4x3<f32>', 'world_to_object'],
};
// what it began with, which WGSL's query does not answer: kept beside it. opcode -> which of OpRayQueryInitializeKHR's
// operands after the structure (flags, mask, origin, least t, direction, greatest t)
const KEPT = { 6016: 3, 6017: 0, 6029: 4, 6030: 2 }, BEGIN = ['u32', 'u32', 'vec3<f32>', 'f32', 'vec3<f32>', 'f32'];
const DO = { 4474: ['terminate', []], 4475: ['generate', ['f32']], 4476: ['confirm', []] };

// what says that a module traces rays: a capability, an extension
const saysRays = (i) => (opOf(i) === OP.Capability ? [4471, 4472, 4478].includes(i[1]) : opOf(i) === OP.Extension && /ray_query|ray_tracing|acceleration/.test(text(i, 1)));
export function rayQueries(m, B, fixes) {
  const { types, consts } = known(m), queries = [...types.values()].filter((i) => opOf(i) === OP.TypeRayQuery).map((i) => i[1]);
  const tops = [...types.values()].filter((i) => opOf(i) === OP.TypeStructure).map((i) => i[1]);
  // (said by a module that has neither: wgpu says it of each shader of a file in which one traces)
  if (!queries.length && !tops.length) { drop(m, new Set(m.insts.filter(saysRays))); return null; }
  // (naga takes a query on a function's own variable only: a function that is given one goes in place of its calls)
  const inlined = queries.length ? inlineGiven(m, B, (t) => types.get(t)?.[2] === SC.Function && queries.includes(types.get(t)[3])) : 0; if (inlined) fixes.push(`${inlined} calls that give a ray query, put in place`);
  const T = { u32: B.type(OP.TypeInt, 32, 0), f32: B.type(OP.TypeFloat, 32), bool: B.type(OP.TypeBool), void: B.type(OP.TypeVoid) };
  T['vec2<f32>'] = B.type(OP.TypeVector, T.f32, 2); T['vec3<f32>'] = B.type(OP.TypeVector, T.f32, 3);
  if (m.insts.some((i) => opOf(i) === 6031 || opOf(i) === 6032)) T['mat4x3<f32>'] = B.type(OP.TypeMatrix, T['vec3<f32>'], 4);
  // the query: a structure of one word, by this name in the WGSL
  const q = queries[0], ptr = queries.length ? B.type(OP.TypePointer, SC.Function, q) : 0;
  for (const i of m.insts) if (opOf(i) === OP.TypeRayQuery) i.splice(0, i.length, ...ins(OP.TypeStruct, i[1], T.u32));
  if (q !== undefined) B.annotate(ins(OP.Name, q, ...words('PiscoRayQuery')));
  // the structures: out of the module, their bindings kept
  const structures = new Map(), dead = new Set(), decoration = (id, d) => m.insts.find((i) => opOf(i) === OP.Decorate && i[1] === id && i[2] === d)?.[3] ?? 0;
  for (const i of m.insts) if (opOf(i) === OP.Variable && i[3] === SC.UniformConstant && tops.includes(types.get(i[1])?.[3])) { structures.set(i[2], { set: decoration(i[2], 34), register: decoration(i[2], 33), name: `pisco_structure_${structures.size}_` }); dead.add(i); }
  const loaded = new Map(); for (const i of m.insts) if (opOf(i) === OP.Load && structures.has(i[3])) { loaded.set(i[2], i[3]); dead.add(i); }
  // a query of the module (GLSL's rayQueryEXT outside of a function; Private): a variable of the one function that uses it
  const globals = new Map(); for (const i of m.insts) if (opOf(i) === OP.Variable && i[3] !== SC.Function && queries.includes(types.get(i[1])?.[3])) { globals.set(i[2], null); dead.add(i); }
  const gone = (id) => structures.has(id) || globals.has(id);
  let within = null;
  for (const i of m.insts) {
    const op = opOf(i);
    if (op === OP.Function) within = i;
    if ((op === OP.Name || op === OP.Decorate) && (structures.has(i[1]) || loaded.has(i[1]))) dead.add(i);
    else if (op === OP.EntryPoint) { let k = 3; while (k < i.length && (i[k] >>> 24) !== 0) k++; k++; const l = i.slice(k).filter((id) => !gone(id)); i.splice(k, i.length - k, ...l); }
    else if (isType(op) && (tops.includes(i[1]) || (op === OP.TypePointer && tops.includes(i[3])))) dead.add(i);
    else if (saysRays(i)) dead.add(i);
    else if (within && !dead.has(i)) {
      if (op === OP.FunctionCall && i.slice(4).some((id) => globals.has(id) || queries.includes(types.get(known(m).defs.get(id)?.[1])?.[3]))) throw new Error('a ray query given to a function');
      for (const id of i.slice(1)) if (globals.has(id) && (op >= 4472 && op <= 6032)) { if (globals.get(id) && globals.get(id) !== within) throw new Error('a ray query of the module that two functions use'); globals.set(id, within); }
    }
  }
  // the stand-ins, each made at its first call. (What they add goes in front of the functions: the list is made anew)
  const made = new Map(), stands = [], calls = new Map();
  const call = (name, result, args, what) => {
    let f = made.get(name); if (f) return f; f = B.id(); made.set(name, f); calls.set(name, what);
    const ft = B.type(OP.TypeFunction, T[result], ptr, ...args.map((a) => T[a])); let end = ins(OP.Return);
    if (result !== 'void') { const c = B.id(); B.global(ins(OP.ConstantNull, T[result], c)); end = ins(OP.ReturnValue, c); }
    stands.push(ins(OP.Function, T[result], f, 0, ft), ins(OP.FunctionParameter, ptr, B.id()), ...args.map((a) => ins(OP.FunctionParameter, T[a], B.id())), ins(OP.Label, B.id()), end, ins(OP.FunctionEnd));
    B.annotate(ins(OP.Name, f, ...words(name))); return f;
  };
  const local = new Map(); for (const i of m.insts) if (opOf(i) === OP.Variable && i[3] === SC.Function) local.set(i[2], i);
  const kept = new Map(), keptOf = (query, k) => { const at = `${query}/${k}`; if (!kept.has(at)) { if (!local.has(query) && !globals.has(query)) throw new Error('what a ray began with, asked of a query given to a function'); kept.set(at, { v: B.id(), type: T[BEGIN[k]], query, k }); } return kept.get(at).v; };
  for (const i of [...m.insts]) if (KEPT[opOf(i)] !== undefined) keptOf(i[3], KEPT[opOf(i)]);
  const which = (id) => { const c = consts.get(id); if (c === undefined) throw new Error('a ray query asked for a hit that is not a constant'); return c ? 'committed' : 'candidate'; };
  const tell = (f, ...a) => ins(OP.FunctionCall, T.void, B.id(), f, ...a), other = new Map();
  for (const i of m.insts.slice()) {
    const op = opOf(i); if (dead.has(i)) continue;
    if (op === 4473) {
      const s = structures.get(loaded.get(i[2])); if (!s) throw new Error('a ray traced through a structure that is not a binding of its own');
      other.set(i, [tell(call(`pisco_rq_begin_${s.name}`, 'void', BEGIN, { begin: s.name }), i[1], ...i.slice(3, 9)), ...[...kept.values()].filter((x) => x.query === i[1]).map((x) => ins(OP.Store, x.v, i[3 + x.k]))]);
    } else if (op === 4477) other.set(i, [ins(OP.FunctionCall, i[1], i[2], call('pisco_rq_proceed_', 'bool', [], { proceed: true }), i[3])]);
    else if (DO[op]) other.set(i, [tell(call(`pisco_rq_${DO[op][0]}_`, 'void', DO[op][1], { act: DO[op][0] }), ...i.slice(1))]);
    else if (ASK[op]) { const [name, result, of] = ASK[op], hit = which(i[4]); const f = call(`pisco_rq_${name}_${hit}_`, result, [], { hit, of }), n = i[1] === T[result] ? i[2] : B.id(); other.set(i, [ins(OP.FunctionCall, T[result], n, f, i[3]), ...(n === i[2] ? [] : [ins(OP.Bitcast, i[1], i[2], n)])]); }   // (GLSL's numbers are signed)
    else if (KEPT[op] !== undefined) other.set(i, [ins(OP.Load, i[1], i[2], keptOf(i[3], KEPT[op]))]);
    else if (op >= 6016 && op <= 6032) throw new Error(`a ray query asked by op ${op}`);
  }
  // (the variables of what is kept go beside their query, first in its function)
  const beside = (query) => [...kept.values()].filter((x) => x.query === query).map((x) => ins(OP.Variable, B.type(OP.TypePointer, SC.Function, x.type), x.v, SC.Function));
  const first = new Map(); for (const [query, f] of globals) if (f) first.set(f, [...(first.get(f) ?? []), ins(OP.Variable, ptr, query, SC.Function), ...beside(query)]);
  for (const [query, i] of local) { const l = beside(query); if (l.length) other.set(i, [i, ...l]); }
  let into = null; const out = [];
  for (const i of m.insts) {
    if (dead.has(i)) continue; if (opOf(i) === OP.Function) into = first.get(i) ?? null;
    out.push(...(other.get(i) ?? [i])); if (into && opOf(i) === OP.Label) { out.push(...into); into = null; }
  }
  m.insts = [...out, ...stands];
  fixes.push(`ray queries through ${structures.size} structures`); return { structures: [...structures.values()], calls };
}

// naga's WGSL with the real operations in place of the calls
const closing = (s, at, open, close) => { let n = 0; for (let k = at; k < s.length; k++) { if (s[k] === open) n++; else if (s[k] === close && !--n) return k; } return -1; };
const parts = (s) => { const l = []; let n = 0, from = 0; for (let k = 0; k < s.length; k++) { if ('(<['.includes(s[k])) n++; else if (')>]'.includes(s[k])) n--; else if (s[k] === ',' && !n) { l.push(s.slice(from, k)); from = k + 1; } } l.push(s.slice(from)); return l.map((x) => x.trim()); };
export function raysOut(wgsl, rays, how = 'hardware') {
  if (!rays) return wgsl;
  if (how !== 'hardware') throw new Error(`no ray queries by ${how}`);
  wgsl = wgsl.replace(/struct PiscoRayQuery_? \{[^}]*\}\s*/, '');
  for (const [name, what] of rays.calls) {
    const fn = new RegExp(`(?:@must_use\\s+)?fn ${name.replace(/_$/, '')}(?:_\\d*)?\\([^{]*\\{`).exec(wgsl); if (fn) wgsl = wgsl.slice(0, fn.index) + wgsl.slice(closing(wgsl, fn.index + fn[0].length - 1, '{', '}') + 1).replace(/^\s+/, '');
    const written = fn ? /fn (\w+)/.exec(fn[0])[1] : name, find = new RegExp(`\\b${written}\\(`);
    for (let f; (f = find.exec(wgsl));) {
      const from = f.index + f[0].length - 1, to = closing(wgsl, from, '(', ')'), a = parts(wgsl.slice(from + 1, to)), q = a[0], hit = `rayQueryGet${what.hit === 'committed' ? 'Committed' : 'Candidate'}Intersection(${q})`;
      // (which kind of hit: Vulkan numbers a candidate's 0 a triangle, 1 a box, WGSL 1 and 3. The committed one's are the same)
      wgsl = wgsl.slice(0, f.index) + (what.begin ? `rayQueryInitialize(${q}, ${what.begin}, RayDesc(${[a[1], a[2], a[4], a[6], a[3], a[5]].join(', ')}))`
        : what.proceed ? `rayQueryProceed(${q})` : what.act ? `rayQuery${{ terminate: 'Terminate', confirm: 'ConfirmIntersection', generate: 'GenerateIntersection' }[what.act]}(${a.join(', ')})`
          : what.of ? `${hit}.${what.of}` : what.hit === 'committed' ? `${hit}.kind` : `select(0u, 1u, ${hit}.kind == RAY_QUERY_INTERSECTION_AABB)`) + wgsl.slice(to + 1);
    }
  }
  if (/\bpisco_rq_/.test(wgsl)) throw new Error(`a ray query's stand-in is left: ${/\bpisco_rq_\w*/.exec(wgsl)[0]}`);   // (its answer would be a miss, silently)
  return `enable wgpu_ray_query;\n\n${rays.structures.map((s) => `@group(${s.group}) @binding(${s.binding})\nvar ${s.name}: acceleration_structure;\n`).join('')}\n${wgsl.replace(/\bPiscoRayQuery_?\b/g, 'ray_query')}`;
}
