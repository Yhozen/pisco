// SPDX-License-Identifier: GPL-2.0-or-later
// One register that dxil-spirv declares as several variables, made one again: WGSL has one variable a binding. A buffer is read as
// single words and as vectors of them (array<u32>, array<vec2<u32>>, array<vec4<u32>>): every access becomes one of words. A typed
// buffer has one variable for its atomics and one for its loads: both are the same image (its accesses become functions after this).
import { opOf, ins } from './spirv-prep.js';
import { eachInFunctions } from './dxil-prep.js';

const OP = { EntryPoint: 15, TypeInt: 21, TypeVector: 23, TypeImage: 25, TypeRuntimeArray: 29, TypeStruct: 30, TypePointer: 32, Variable: 59, Load: 61, Store: 62, AccessChain: 65, InBounds: 66, ArrayLength: 68, Decorate: 71, MemberDecorate: 72, CompositeConstruct: 80, CompositeExtract: 81, IAdd: 128, UDiv: 134, IMul: 132 };
const BINDING = 33, SET = 34, STORAGE = 12, UNIFORM = 2, IMAGE = 0;

export function sharedBindings(m, B) {
  const { types } = B.defs(), at = new Map(), groups = new Map();
  for (const i of m.insts) if (opOf(i) === OP.Decorate && (i[2] === BINDING || i[2] === SET)) { const p = at.get(i[1]) ?? {}; p[i[2]] = i[3]; at.set(i[1], p); }
  for (const v of m.insts) if (opOf(v) === OP.Variable && at.has(v[2])) { const p = at.get(v[2]), k = `${p[SET]}/${p[BINDING]}`; groups.set(k, [...(groups.get(k) ?? []), v]); }
  const u32 = B.type(OP.TypeInt, 32, 0), gone = new Set(), same = new Map(), split = new Map(), numbers = new Map();
  for (const [k, vs] of groups) {
    if (vs.length < 2) continue;
    const whole = vs.map((v) => types.get(types.get(v[1])[3]));
    if (vs.every((v, n) => v[3] === IMAGE && opOf(whole[n]) === OP.TypeImage)) { for (const v of vs.slice(1)) { same.set(v[2], vs[0][2]); gone.add(v[2]); } continue; }
    if (vs.every((v) => v[3] === UNIFORM)) {   // (constants as rows and as single numbers: numbers of the rows)
      const of = whole.map((s) => { const a = opOf(s) === OP.TypeStruct ? types.get(s[2]) : null, e = a && opOf(a) === 28 ? types.get(a[2]) : null; return !e ? 0 : opOf(e) === OP.TypeVector && e[3] === 4 && types.get(e[2])[2] === 32 ? 4 : opOf(e) !== OP.TypeVector && e[2] === 32 ? 1 : 0; });
      const rows = of.indexOf(4); if (rows < 0 || of.some((n, j) => j !== rows && n !== 1)) throw new Error(`binding ${k} is constants of other sizes`);
      vs.forEach((v, n) => { if (n !== rows) { gone.add(v[2]); numbers.set(v[2], vs[rows][2]); } }); continue;
    }
    if (!vs.every((v) => v[3] === STORAGE)) throw new Error(`binding ${k} is two kinds of thing`);
    const parts = whole.map((s) => { const a = opOf(s) === OP.TypeStruct ? types.get(s[2]) : null, e = a && opOf(a) === OP.TypeRuntimeArray ? a[2] : 0, t = types.get(e); return t && opOf(t) === OP.TypeVector && t[2] === u32 ? { n: t[3], e } : e === u32 ? { n: 1, e } : null; });
    if (parts.includes(null)) throw new Error(`binding ${k} is read as numbers of other sizes`);
    let one = parts.findIndex((p) => p.n === 1);
    if (one < 0) {   // (vectors of two sizes: a variable of words is made)
      const a = B.id(), s = B.id(), v = ins(OP.Variable, 0, B.id(), STORAGE), of = vs.find((x, n) => !m.insts.some((i) => opOf(i) === OP.MemberDecorate && i[1] === types.get(vs[n][1])[3] && i[3] === 24)) ?? vs[0];
      B.global(ins(OP.TypeRuntimeArray, a, u32)); B.global(ins(OP.TypeStruct, s, a)); v[1] = B.type(OP.TypePointer, STORAGE, s); B.global(v); types.set(a, [0, a, u32]); types.set(s, ins(OP.TypeStruct, s, a)); types.set(v[1], ins(OP.TypePointer, v[1], STORAGE, s));
      const old = types.get(of[1])[3];
      B.annotate(ins(OP.Decorate, a, 6, 4), ins(OP.Decorate, s, 2), ...m.insts.filter((i) => opOf(i) === OP.MemberDecorate && i[1] === old).map((i) => { const c = [...i]; c[1] = s; return c; }), ...m.insts.filter((i) => opOf(i) === OP.Decorate && i[1] === of[2]).map((i) => { const c = [...i]; c[1] = v[2]; return c; }));
      for (const e of m.insts) if (opOf(e) === OP.EntryPoint && e.includes(of[2], 3)) { e.push(v[2]); e[0] += 1 << 16; }
      one = vs.length; vs.push(v); parts.push({ n: 1, e: u32 });
    }
    vs.forEach((v, n) => { if (n !== one) { gone.add(v[2]); split.set(v[2], { to: vs[one], ...parts[n] }); } });
  }
  if (!gone.size) return;
  const structs = new Map([...split.values()].map(({ to }) => [types.get(to[1])[3], [...split].filter(([, x]) => x.to === to).map(([v]) => types.get(m.insts.find((i) => opOf(i) === OP.Variable && i[2] === v)[1])[3])]));
  // (what one of them writes, the one that stays may write)
  m.insts = m.insts.filter((i) => !(opOf(i) === OP.Variable && gone.has(i[2])) && !(opOf(i) === OP.Decorate && gone.has(i[1]))
    && !(opOf(i) === OP.MemberDecorate && i[3] === 24 && structs.get(i[1])?.some((s) => !m.insts.some((j) => opOf(j) === OP.MemberDecorate && j[1] === s && j[3] === 24))));
  for (const e of m.insts) if (opOf(e) === OP.EntryPoint) for (let k = e.length - 1; k > 3; k--) if (gone.has(e[k])) e.splice(k, 1);
  const word = B.type(OP.TypePointer, STORAGE, u32), zero = B.constant(u32, 0), number = (n) => B.constant(u32, n), places = new Map();
  eachInFunctions(m, (i, out) => {
    const op = opOf(i), make = (code, type, ...w) => { const r = B.id(); out.push(ins(code, type, r, ...w)); return r; };
    if (same.size) for (let k = op === OP.Store ? 1 : 3; k < i.length; k++) if (same.has(i[k]) && (op === OP.Load || op === 60)) i[k] = same.get(i[k]);
    if ((op === OP.AccessChain || op === OP.InBounds) && numbers.has(i[3])) { out.push(ins(OP.AccessChain, i[1], i[2], numbers.get(i[3]), zero, make(194, u32, i[5], number(2)), make(199, u32, i[5], number(3)))); return; }
    const x = split.get(i[3]), to = (first, k) => make(OP.AccessChain, word, first.v, zero, k ? make(OP.IAdd, u32, first.at, number(k)) : first.at);
    if ((op === OP.AccessChain || op === OP.InBounds) && x) {
      if (i.length === 6) { places.set(i[2], { v: x.to[2], at: make(OP.IMul, u32, i[5], number(x.n)), ...x }); return; }
      out.push(ins(OP.AccessChain, i[1], i[2], x.to[2], zero, make(OP.IAdd, u32, make(OP.IMul, u32, i[5], number(x.n)), i[6]))); return;
    }
    if (op === OP.ArrayLength && x) { out.push(ins(OP.UDiv, i[1], i[2], make(OP.ArrayLength, u32, x.to[2], 0), number(x.n))); return; }
    if (op === OP.Load && places.has(i[3])) { const p = places.get(i[3]); out.push(ins(OP.CompositeConstruct, i[1], i[2], ...Array.from({ length: p.n }, (_, k) => make(OP.Load, u32, to(p, k))))); return; }
    if (op === OP.Store && places.has(i[1])) { const p = places.get(i[1]); for (let k = 0; k < p.n; k++) { const w = make(OP.CompositeExtract, u32, i[2], k); out.push(ins(OP.Store, to(p, k), w)); } return; }
    if ((op === OP.AccessChain || op === OP.InBounds) && places.has(i[3])) { const p = places.get(i[3]); out.push(ins(OP.AccessChain, i[1], i[2], p.v, zero, make(OP.IAdd, u32, p.at, i[4]))); return; }
    out.push(i);
  });
}
