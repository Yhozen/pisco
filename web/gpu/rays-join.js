// SPDX-License-Identifier: GPL-2.0-or-later
// rays-join: the shaders of a raytracing pipeline (DXR 1.0: Direct3D 12's state objects) as one compute shader with ray
// queries, which WGSL has. Works on SPIR-V (dxil-spirv's, one module a shader), before dxil-prep.js reads the result.
//
//   The ray generation shader is called by an entry point made here, 8x8 threads a group, once for each ray of the
//   dispatch; how many there are comes in a constant buffer of its own (SIZE_SPACE).
//   TraceRay is a function: a ray query, whose loop asks the any-hit shader of each candidate that is not opaque, and
//   then a call of the closest hit shader or of the miss shader. Which one is by the shader tables: they are known as the
//   shader is made (state.miss, state.hits: the record's shader for each index), so another table is another shader.
//   A payload is a private variable, copied before a call and back after it. What a hit shader asks (how far, which
//   triangle) are private variables too, written before its call.
//   WGSL has no recursion: a shader that a ray calls and that traces a ray itself calls copies made for the next level,
//   as many as the pipeline says it goes deep.
// Not here: shaders of boxes (intersection), callable shaders, a structure taken from an array.
import { parse, emit, builder, opOf, ins, literalWords } from './spirv-prep.js';
import { reads } from './dxil-prep.js';
import { parseState, SIZE_SPACE, SIZE_BINDING, THREADS } from './rays-state.js';

const OP = { ExtInstImport: 11, MemoryModel: 14, EntryPoint: 15, ExecutionMode: 16, Capability: 17, Extension: 10, TypeVoid: 19, TypeBool: 20, TypeInt: 21, TypeFloat: 22, TypeVector: 23, TypeMatrix: 24, TypeArray: 28, TypeStruct: 30,
  TypePointer: 32, TypeFunction: 33, Constant: 43, Undef: 1, Function: 54, FunctionEnd: 56, FunctionCall: 57, Variable: 59, Load: 61, Store: 62, AccessChain: 65, Decorate: 71, MemberDecorate: 72, CompositeConstruct: 80, CompositeExtract: 81,
  Label: 248, Branch: 249, BranchConditional: 250, Switch: 251, Return: 253, Unreachable: 255, TraceRay: 4445, IgnoreHit: 4448, EndSearch: 4449, TypeRayQuery: 4472, TypeStructure: 5341 };
const SC = { Constant: 0, Input: 1, Uniform: 2, Private: 6, Function: 7, Payload: 5338, Attribute: 5339, IncomingPayload: 5342 };
const BUILTIN = { LaunchId: 5319, LaunchSize: 5320, WorldOrigin: 5321, WorldDirection: 5322, ObjectOrigin: 5323, ObjectDirection: 5324, TMin: 5325, TMax: 5326, Custom: 5327, Instance: 6, Primitive: 7, Geometry: 5352, HitKind: 5333, Flags: 5351, ToWorld: 5330, ToObject: 5331 };
const isType = (op) => (op >= 19 && op <= 39) || op === OP.TypeStructure || op === OP.TypeRayQuery;
const isConstant = (op) => (op >= 41 && op <= 46) || op === OP.Undef;
const NO_RESULT = new Set([OP.TraceRay, OP.IgnoreHit, OP.EndSearch]);

// which words of an instruction outside of a function are ids
const globalIds = (i) => {
  const op = opOf(i), all = (k) => i.map((_, n) => n).slice(k);
  if (op === OP.Decorate || op === OP.MemberDecorate || op === OP.ExtInstImport) return [1];
  if (op === OP.TypeStruct || op === OP.TypeFunction) return all(1);
  if (op === OP.TypeArray) return [1, 2, 3]; if (op === OP.TypePointer) return [1, 3];
  if (isType(op)) return [OP.TypeVector, OP.TypeMatrix, 25, 27, 29].includes(op) ? [1, 2] : [1];
  if (op === OP.Variable) return i.length > 4 ? [1, 2, 4] : [1, 2]; if (op === 44) return all(1); if (isConstant(op)) return [1, 2];
  throw new Error(`op ${op} outside of a function`);
};
const localIds = (i) => {
  const op = opOf(i); if (op === OP.Label) return [1]; if (op === OP.Function) return [1, 2, 4]; if (op === OP.FunctionEnd) return [];
  if (NO_RESULT.has(op)) return i.map((_, n) => n).slice(1);
  const l = reads(i); return l[0] === 1 || [OP.Return, OP.Unreachable, 252].includes(op) || (op === OP.Store) ? l : [1, 2, ...l];
};
const NONE = new Set([63, OP.Store, 99, 218, 219, 224, 225, 228, 246, 247, 249, 250, 251, 252, 253, 254, 255]);
const idsOf = (i, within) => (!within ? globalIds(i) : NONE.has(opOf(i)) ? reads(i) : localIds(i));

// a module in parts
function open(bytes) {
  const m = parse(bytes), at = m.insts.findIndex((i) => opOf(i) === OP.Function), head = m.insts.slice(0, at), body = m.insts.slice(at);
  const keep = (f) => head.filter((i) => f(opOf(i)));
  return { bound: m.header[3], version: m.header[1], entry: head.find((i) => opOf(i) === OP.EntryPoint)[2], capabilities: keep((op) => op === OP.Capability), extensions: keep((op) => op === OP.Extension), imports: keep((op) => op === OP.ExtInstImport), model: keep((op) => op === OP.MemoryModel),
    decorations: keep((op) => op === OP.Decorate || op === OP.MemberDecorate), globals: keep((op) => isType(op) || isConstant(op) || op === OP.Variable), body, traces: body.some((i) => opOf(i) === OP.TraceRay) };
}
const copyOf = (p) => ({ ...p, imports: p.imports.map((i) => [...i]), decorations: p.decorations.map((i) => [...i]), globals: p.globals.map((i) => [...i]), body: p.body.map((i) => [...i]) });

// shaders: name -> { bytes, json } (dxil2spv's), of each that state names. state: { raygen, miss: [name or null], hits:
// [{ any, closest } or null], depth }. Gives { bytes, json } as dxil2spv does, for a compute shader
export function joinRays(shaders, state) {
  const opened = new Map([...shaders].map(([n, s]) => [n, open(s.bytes)])), first = opened.get(state.raygen); if (!first) throw new Error('no ray generation shader');
  const out = { capabilities: new Map(), extensions: new Map(), imports: new Map(), decorations: [], globals: [], bodies: [] };
  let bound = 1; const seen = new Map(), bindings = new Map(), launch = new Map(), sizes = new Map(), id = () => bound++;
  const typeOf = new Map(), global = (i) => { out.globals.push(i); if (isType(opOf(i))) typeOf.set(i[1], i); return i; };
  // a type or a constant, once (SPIR-V has no type twice): what is decorated is another type
  const same = (i, more = '') => {
    const at = isType(opOf(i)) ? 1 : 2, key = `${opOf(i)}|${i.slice(1).filter((_, k) => k + 1 !== at).join(',')}|${more}`, was = seen.get(key);
    if (was) return was; if (!i[at]) i[at] = id(); seen.set(key, i[at]); global(i); return i[at];
  };
  const T = (op, ...w) => same(ins(op, 0, ...w)), C = (type, bits) => same(ins(OP.Constant, type, 0, bits)), pointer = (sc, t) => T(OP.TypePointer, sc, t);
  const variable = (sc, t) => { const v = id(); global(ins(OP.Variable, pointer(sc, t), v, sc)); return v; };
  const void_ = T(OP.TypeVoid), bool = T(OP.TypeBool), u32 = T(OP.TypeInt, 32, 0), f32 = T(OP.TypeFloat, 32), u3 = T(OP.TypeVector, u32, 3), f2 = T(OP.TypeVector, f32, 2), f3 = T(OP.TypeVector, f32, 3), plain = T(OP.TypeFunction, void_);

  // A shader put in: its ids made anew, its inputs, payload and attributes private. Gives its function and those variables
  const put = (name) => {
    const s = copyOf(opened.get(name)), to = new Map(), n = (x) => { let y = to.get(x); if (y === undefined) { y = id(); to.set(x, y); } return y; };
    for (const i of s.capabilities) out.capabilities.set(i[1], i); for (const i of s.extensions) out.extensions.set(i.join(), i);
    for (const i of s.imports) { const k = i.slice(2).join(); if (!out.imports.has(k)) out.imports.set(k, ins(OP.ExtInstImport, id(), ...i.slice(2))); to.set(i[1], out.imports.get(k)[1]); }
    const decorated = new Map(); for (const i of s.decorations) decorated.set(i[1], [...(decorated.get(i[1]) ?? []), i]);
    const x = { name, builtins: new Map(), payloads: new Map(), incoming: 0, attribute: 0, structures: new Map() }, types = new Map();
    for (const i of s.globals) {
      const op = opOf(i), own = op === OP.Variable ? i[2] : isType(op) ? i[1] : i[2], d = decorated.get(own) ?? [];
      if (op !== OP.Variable) {
        if (op === OP.TypePointer && [SC.Input, SC.Payload, SC.Attribute, SC.IncomingPayload].includes(i[2])) i[2] = SC.Private;
        for (const k of globalIds(i)) if (i[k] !== own) i[k] = n(i[k]);
        const more = d.map((e) => [opOf(e), ...e.slice(2)].join()).sort().join(';'), at = isType(op) ? 1 : 2; i[at] = 0;
        const was = bound, made = same(i, more); to.set(own, made); types.set(own, i);
        if (made >= was) for (const e of d) out.decorations.push([e[0], made, ...e.slice(2)]);
        continue;
      }
      const sc = i[3], builtin = d.find((e) => e[2] === 11)?.[3], t = n(i[1]), pointee = typeOf.get(t)[3]; let v;
      if (builtin === BUILTIN.LaunchId || builtin === BUILTIN.LaunchSize) { v = launch.get(builtin) ?? variable(SC.Private, u3); launch.set(builtin, v); } else if (builtin !== undefined) { v = variable(SC.Private, pointee); x.builtins.set(builtin, { v, t: pointee }); } else if (sc === SC.Payload) { v = variable(SC.Private, pointee); x.payloads.set(v, pointee); } else if (sc === SC.IncomingPayload) { v = variable(SC.Private, pointee); x.incoming = v; x.payload = pointee; } else if (sc === SC.Attribute) { v = variable(SC.Private, pointee); x.attribute = v; x.attributes = pointee; } else {
        // (a resource: one variable for all that have it of the same type. A constant buffer has the rows its shader reads: the longest)
        const set = d.find((e) => e[2] === 34)?.[3], binding = d.find((e) => e[2] === 33)?.[3], place = set === undefined ? null : `${set}/${binding}`, others = place ? bindings.get(place) ?? [] : [];
        const was = others.find((o) => o.t === t || (set === 0 && longest(o, pointee))); if (was) v = was.v;
        else { v = id(); global(ins(OP.Variable, t, v, sc, ...i.slice(4).map(n))); for (const e of d) out.decorations.push([e[0], v, ...e.slice(2)]); if (place) bindings.set(place, [...others, { v, t, pointee }]); }
        if (opOf(typeOf.get(pointee)) === OP.TypeStructure) x.structures.set(v, pointee);
      }
      to.set(i[2], v);
    }
    x.f = n(s.entry); x.body = []; let into = false;
    for (const i of s.body) { for (const k of idsOf(i, true)) i[k] = n(i[k]); x.body.push(i); if (opOf(i) === OP.Function) into = i[2] === x.f; else if (!into && [OP.TraceRay, OP.IgnoreHit, OP.EndSearch].includes(opOf(i))) throw new Error(`${name}: a ray traced or a hit refused in a function`); }
    out.bodies.push(x.body); return x;
  };
  // (of two constant buffers that are arrays of the same rows, the longer one's array for both)
  const longest = (o, t) => {
    const array = (s) => { const d = typeOf.get(s); return opOf(d) === OP.TypeStruct && d.length === 3 && opOf(typeOf.get(d[2])) === OP.TypeArray ? typeOf.get(d[2]) : null; }, a = array(o.pointee), b = array(t); if (!a || !b || a[2] !== b[2]) return false;
    const many = (x) => out.globals.find((i) => opOf(i) === OP.Constant && i[2] === x[3])[3]; if (many(b) > many(a)) { const v = out.globals.find((i) => opOf(i) === OP.Variable && i[2] === o.v); v[1] = pointer(SC.Uniform, t); o.t = v[1]; o.pointee = t; order.add(v); } return true;
  };
  const order = new Set();

  // The function TraceRay is for one structure and one payload, at a level
  const trace = (structure, structureType, payload, payloadType, level) => {
    // (a table has the shaders of other rays too: one whose payload is of another type is none this ray may call)
    const mine = (n) => { const s = put(n); if (!s.incoming || s.payload === payloadType) return s; out.bodies.splice(out.bodies.indexOf(s.body), 1); return null; };
    const hit = (h) => (h ? { any: h.any ? mine(h.any) : null, closest: h.closest ? mine(h.closest) : null } : null), once = new Map(), groups = state.hits.map((h) => { const k = h ? `${h.any}|${h.closest}` : ''; if (!once.has(k)) once.set(k, hit(h)); return once.get(k); });
    const missed = new Map(), misses = state.miss.map((n) => { if (n && !missed.has(n)) missed.set(n, mine(n)); return n ? missed.get(n) : null; });
    if (state.miss.some(Boolean) && !misses.some(Boolean) && !groups.some((g) => g?.any || g?.closest)) throw new Error('no shader in the tables has the payload of a ray');
    const f = id(), P = { flags: id(), mask: id(), offset: id(), stride: id(), miss: id(), origin: id(), tmin: id(), direction: id(), tmax: id() }, code = [], e = (op, ...w) => { code.push(ins(op, ...w)); }, r = (op, t, ...w) => { const v = id(); e(op, t, v, ...w); return v; };
    const q = id(), queryType = T(OP.TypeRayQuery), k = [C(u32, 0), C(u32, 1)], n32 = (v) => C(u32, v), refused = variable(SC.Private, bool), ended = variable(SC.Private, bool), no = same(ins(42, bool, 0)), yes = same(ins(41, bool, 0));
    const head = [ins(OP.Function, void_, f, 0, T(OP.TypeFunction, void_, u32, u32, u32, u32, u32, f3, f32, f3, f32)), ...Object.values(P).map((v, n) => ins(55, [u32, u32, u32, u32, u32, f3, f32, f3, f32][n], v)), ins(OP.Label, id()), ins(OP.Variable, pointer(SC.Function, queryType), q, SC.Function)];
    // what a shader is told: of the ray, and of hit c (0 the candidate, 1 the committed one; null: a miss)
    const tell = (s, c) => {
      const ask = (op, t) => r(op, t, q, k[c]), object = () => r(6032, T(OP.TypeMatrix, f3, 4), q, k[c]);
      const turned = (v, w) => r(145, f3, object(), r(OP.CompositeConstruct, T(OP.TypeVector, f32, 4), v, C(f32, w)));
      for (const [b, { v, t }] of s.builtins) {
        const value = b === BUILTIN.WorldOrigin ? P.origin : b === BUILTIN.WorldDirection ? P.direction : b === BUILTIN.TMin ? P.tmin : b === BUILTIN.Flags ? P.flags : b === BUILTIN.TMax ? (c === null ? P.tmax : ask(6018, f32))
          : c === null ? null : b === BUILTIN.Custom ? ask(6019, u32) : b === BUILTIN.Instance ? ask(6020, u32) : b === BUILTIN.Geometry ? ask(6022, u32) : b === BUILTIN.Primitive ? ask(6023, u32) : b === BUILTIN.HitKind ? r(169, u32, ask(6025, bool), n32(254), n32(255))
            : b === BUILTIN.ToWorld ? r(6031, t, q, k[c]) : b === BUILTIN.ToObject ? r(6032, t, q, k[c]) : b === BUILTIN.ObjectOrigin ? turned(P.origin, 0x3F800000) : b === BUILTIN.ObjectDirection ? turned(P.direction, 0) : null;
        if (value === null) throw new Error(`${s.name}: asks for built-in ${b}`); e(OP.Store, v, value);
      }
      if (s.attribute && c !== null) {   // (two floats, in a structure of whatever names)
        const d = typeOf.get(s.attributes), b = ask(6024, f2); if (s.attributes === f2) e(OP.Store, s.attribute, b); else if (opOf(d) === OP.TypeStruct && d.length === 3 && d[2] === f2) e(OP.Store, s.attribute, r(OP.CompositeConstruct, s.attributes, b)); else throw new Error(`${s.name}: attributes that are not a triangle's`);
      }
    };
    const call = (s, c) => {
      tell(s, c); if (s.incoming) { e(OP.Store, s.incoming, r(OP.Load, payloadType, payload)); }
      r(OP.FunctionCall, void_, s.f); if (s.incoming) e(OP.Store, payload, r(OP.Load, payloadType, s.incoming));
    };
    // one of the records, by its index: each different shader's code once (body: null is a record with nothing to do)
    const choose = (index, list, body) => {
      const cases = new Map(); list.forEach((s, n) => { if (s) cases.set(s, [...(cases.get(s) ?? []), n]); }); if (!cases.size) return;
      if (cases.size === 1 && [...cases.values()][0].length === list.length) { body(list[0]); return; }
      const end = id(), labels = [...cases].map(([s, l]) => ({ s, l, at: id() })), at0 = index(); e(247, end, 0); e(OP.Switch, at0, end, ...labels.flatMap(({ l, at }) => l.flatMap((n) => [n, at])));
      for (const { s, at } of labels) { e(OP.Label, at); body(s); e(OP.Branch, end); } e(OP.Label, end);
    };
    const when = (condition, body) => { const a = id(), b = id(); e(247, b, 0); e(OP.BranchConditional, condition, a, b); e(OP.Label, a); body(); e(OP.Branch, b); e(OP.Label, b); };
    const record = (c) => r(128, u32, r(6021, u32, q, k[c]), r(128, u32, r(199, u32, P.offset, n32(15)), r(132, u32, r(6022, u32, q, k[c]), r(199, u32, P.stride, n32(15)))));
    // (the flag that skips the closest hit shader is done here: a ray query has no such shader)
    e(4473, q, r(OP.Load, structureType, structure), r(199, u32, P.flags, n32(0x1F7)), r(199, u32, P.mask, n32(255)), P.origin, P.tmin, P.direction, P.tmax);
    const loop = id(), test = id(), body = id(), next = id(), done = id(); e(OP.Branch, loop); e(OP.Label, loop); e(246, done, next, 0); e(OP.Branch, test); e(OP.Label, test); e(OP.BranchConditional, r(4477, bool, q), body, done); e(OP.Label, body);
    when(r(170, bool, r(4479, u32, q, k[0]), n32(0)), () => {
      const asked = groups.map((g) => g?.any ?? null); if (asked.some(Boolean)) e(OP.Store, refused, no), e(OP.Store, ended, no);
      choose(() => record(0), asked, (s) => call(s, 0));
      if (!asked.some(Boolean)) { e(4476, q); return; }
      when(r(168, bool, r(OP.Load, bool, refused)), () => e(4476, q)); when(r(OP.Load, bool, ended), () => e(4474, q));
    });
    e(OP.Branch, next); e(OP.Label, next); e(OP.Branch, loop); e(OP.Label, done);
    const found = id(), none = id(), end = id(), nothing = r(170, bool, r(4479, u32, q, k[1]), n32(0)); e(247, end, 0); e(OP.BranchConditional, nothing, none, found);
    e(OP.Label, none); choose(() => r(199, u32, P.miss, n32(0xFFFF)), misses, (s) => call(s, null)); e(OP.Branch, end);
    e(OP.Label, found); if (groups.some((g) => g?.closest)) when(r(170, bool, r(199, u32, P.flags, n32(8)), n32(0)), () => choose(() => record(1), groups.map((g) => g?.closest ?? null), (s) => call(s, 1))); e(OP.Branch, end);
    e(OP.Label, end); e(OP.Return); e(OP.FunctionEnd); out.bodies.push([...head, ...code]);
    for (const s of missed.values()) if (s) traced(s, level + 1); for (const g of once.values()) for (const s of [g?.any, g?.closest]) if (s) { traced(s, level + 1); s.body.splice(0, s.body.length, ...s.body.flatMap((i) => (opOf(i) === OP.IgnoreHit ? [ins(OP.Store, refused, yes), ins(OP.Return)] : opOf(i) === OP.EndSearch ? [ins(OP.Store, ended, yes), ins(OP.Return)] : [i]))); }
    return f;
  };
  // the rays a shader traces, as calls. Past the last level there are none (Direct3D says not what happens there)
  const traced = (s, level) => {
    const loads = new Map(s.body.filter((i) => opOf(i) === OP.Load).map((i) => [i[2], i[3]])), made = new Map();
    s.body.splice(0, s.body.length, ...s.body.flatMap((i) => {
      if (opOf(i) !== OP.TraceRay) return [i]; if (level >= state.depth) return [];
      const structure = loads.get(i[1]), payload = i[11], key = `${structure}/${payload}`; if (!s.structures.has(structure)) throw new Error(`${s.name}: a ray through a structure that is not a binding of its own`); if (!s.payloads.has(payload)) throw new Error(`${s.name}: a payload that is no variable`);
      if (!made.has(key)) made.set(key, trace(structure, s.structures.get(structure), payload, s.payloads.get(payload), level));
      return [ins(OP.FunctionCall, void_, id(), made.get(key), ...i.slice(2, 11))];
    }));
  };
  const raygen = put(state.raygen); traced(raygen, 0);

  // the entry point
  const thread = variable(SC.Input, u3), row = T(OP.TypeVector, u32, 4), one = C(u32, 1), rows = id(), block = id(), size = id(); out.decorations.push(ins(OP.Decorate, thread, 11, 28), ins(OP.Decorate, rows, 6, 16), ins(OP.MemberDecorate, block, 0, 35, 0), ins(OP.Decorate, block, 2), ins(OP.Decorate, size, 34, 0), ins(OP.Decorate, size, 33, SIZE_BINDING));
  global(ins(OP.TypeArray, rows, row, one)); global(ins(OP.TypeStruct, block, rows)); global(ins(OP.Variable, pointer(SC.Uniform, block), size, SC.Uniform));
  const main = id(), v = Array.from({ length: 6 }, id), b3 = T(OP.TypeVector, bool, 3), l = [id(), id(), id()], zero = C(u32, 0);
  const body = [ins(OP.Function, void_, main, 0, plain), ins(OP.Label, l[0]), ins(OP.Load, u3, v[0], thread), ins(OP.AccessChain, pointer(SC.Uniform, row), v[1], size, zero, zero), ins(OP.Load, row, v[2], v[1]), ins(79, u3, v[3], v[2], v[2], 0, 1, 2), ins(174, b3, v[4], v[0], v[3]), ins(154, bool, v[5], v[4]),
    ins(247, l[2], 0), ins(OP.BranchConditional, v[5], l[2], l[1]), ins(OP.Label, l[1]), ...(launch.has(BUILTIN.LaunchId) ? [ins(OP.Store, launch.get(BUILTIN.LaunchId), v[0])] : []), ...(launch.has(BUILTIN.LaunchSize) ? [ins(OP.Store, launch.get(BUILTIN.LaunchSize), v[3])] : []),
    ins(OP.FunctionCall, void_, id(), raygen.f), ins(OP.Branch, l[2]), ins(OP.Label, l[2]), ins(OP.Return), ins(OP.FunctionEnd)];
  // (types and constants come before what is made of them: a variable whose type was made longer goes last)
  const globals = [...out.globals.filter((i) => !order.has(i)), ...order];
  out.capabilities.delete(4479); out.capabilities.delete(5336); out.capabilities.set(4472, ins(OP.Capability, 4472)); for (const [k2, i] of out.extensions) if (/ray_tracing/.test(name(i))) out.extensions.delete(k2);
  const ext = 'SPV_KHR_ray_query'; out.extensions.set(ext, ins(OP.Extension, ...literalWords(ext)));
  const insts = [...out.capabilities.values(), ...out.extensions.values(), ...out.imports.values(), first.model[0], ins(OP.EntryPoint, 5, main, ...literalWords('main'), ...globals.filter((i) => opOf(i) === OP.Variable).map((i) => i[2])), ins(OP.ExecutionMode, main, 17, THREADS, THREADS, 1), ...out.decorations, ...globals, ...out.bodies.flat(), ...body];
  const resources = []; for (const n of new Set([state.raygen, ...state.miss, ...state.hits.flatMap((h) => [h?.any, h?.closest])])) for (const x of (n && shaders.get(n)?.json.resources) || []) if (!resources.some((y) => y.group === x.group && y.binding === x.binding)) resources.push(x);
  resources.push({ kind: 'cbv', space: SIZE_SPACE, register: 0, count: 1, resourceKind: 13, group: 0, binding: SIZE_BINDING });
  return { bytes: emit({ header: [0x07230203, first.version, 0, bound, 0], insts }), json: { stage: 'compute', inputs: [], resources, workgroup: [THREADS, THREADS, 1] } };
}

// A pipeline as rays-state.js packs it, to the same: spirvOf(library's bytes, the shader's name there) gives dxil2spv's { bytes, json }
export function joinPacked(packed, spirvOf) {
  const s = parseState(packed.text), hits = s.hits.map((n) => (n === null ? null : s.names[n])), shaders = new Map();
  const add = (name) => { if (!name || shaders.has(name)) return; const x = s.names.find((y) => y?.kind === 'shader' && y.name === name); if (!x) throw new Error(`no shader ${name} in the pipeline`); shaders.set(name, spirvOf(packed.libraries[x.library], x.entry)); };
  const miss = s.miss.map((n) => (n === null ? null : s.names[n].name)), raygen = s.names[s.raygen].name;
  add(raygen); miss.forEach(add); for (const h of hits) if (h) { if (h.box) throw new Error(`${h.name}: a hit group of boxes`); add(h.any); add(h.closest); }
  return joinRays(shaders, { raygen, miss, hits, depth: s.depth });
}
const name = (i) => { let s = ''; for (const w of i.slice(1)) for (let b = 0; b < 4; b++) { const c = w >>> (8 * b) & 255; if (!c) return s; s += String.fromCharCode(c); } return s; };
