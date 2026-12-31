// SPDX-License-Identifier: GPL-2.0-or-later
// The 64-bit integers of a shader as pairs of 32-bit ones, the low one first (dxil-prep.js calls this): no browser has such
// integers, and the one atomic operation of 64 bits that WebGPU has (atomic-vec2u-min-max) takes a pair. No function of the module that
// comes out has a 64-bit number. An access to a texture of them has the pair where SPIR-V has the number, which only
// dxil-prep.js reads: it makes functions of those. A module that does something else with them stays as it was, and pairs() says
// false: a device with 64-bit integers runs it (the native host's), a browser refuses it.
import { opOf, ins } from './spirv-prep.js';
import { eachInFunctions, reads } from './dxil-prep.js';

const OP = { Undef: 1, TypeInt: 21, TypeVector: 23, Constant: 43, Null: 46, Function: 54, TexelPointer: 60, Construct: 80, Extract: 81, Copy: 83, Fetch: 95, Read: 98, Write: 99, UConvert: 113, SConvert: 114, Bitcast: 124, IAdd: 128, ISub: 130,
  LogicalOr: 166, LogicalAnd: 167, Select: 169, Equal: 170, Unequal: 171, ULess: 176, Right: 194, RightSigned: 195, Left: 196, Or: 197, Xor: 198, And: 199, Not: 200, Phi: 245 };
// (a comparison: which of the high halves decides, and which of the low ones where those are the same)
const COMPARES = { 172: [172, 172], 173: [173, 172], 174: [172, 174], 175: [173, 174], 176: [176, 176], 177: [177, 176], 178: [176, 178], 179: [177, 178] };
const atomic = (op) => op >= 227 && op <= 242, pointerAt = (op) => (op === 228 ? 1 : 3), valuesAt = (op) => (op === 228 ? [4] : op === 230 ? [7, 8] : op === 227 || op === 232 || op === 233 ? [] : [6]);

export function pairs(m, B) {
  const defs = B.defs(), { types } = defs, isInt = (t, bits) => { const v = types.get(t); return !!v && opOf(v) === OP.TypeInt && v[2] === bits; }, long = (t) => isInt(t, 64), four = (t) => { const v = types.get(t); return !!v && opOf(v) === OP.TypeVector && long(v[2]); };
  const typeOf = (id) => defs.get(id)?.[1], two32 = (t) => { const v = types.get(t); return !!v && opOf(v) === OP.TypeVector && v[3] === 2 && [21, 22].includes(opOf(types.get(v[2]))) && types.get(v[2])[2] === 32; };
  const body = m.insts.slice(m.insts.findIndex((i) => opOf(i) === OP.Function)), read = new Set(), of = (t) => long(t) || four(t);
  for (const i of body) for (const k of reads(i)) read.add(i[k]);
  const result = (i) => (defs.get(i[2]) === i ? i[1] : 0), concerned = (i) => of(result(i)) || reads(i).some((k) => of(typeOf(i[k]))), number = (id) => { const c = defs.get(id); return c && opOf(c) === OP.Constant ? c[3] : undefined; };
  if (!body.some(concerned)) return true;
  // what is done with them here
  const known = (i) => {
    const op = opOf(i), t = result(i);
    if (atomic(op)) return opOf(defs.get(i[pointerAt(op)]) ?? [0]) === OP.TexelPointer;
    if (op === OP.UConvert || op === OP.SConvert) return long(t) ? isInt(typeOf(i[3]), 32) || (op === OP.UConvert && isInt(typeOf(i[3]), 16)) || long(typeOf(i[3])) : isInt(t, 32) || isInt(t, 16);
    if (op === OP.Bitcast) return long(t) ? two32(typeOf(i[3])) || long(typeOf(i[3])) : two32(t);
    if (op === OP.Left || op === OP.RightSigned || op === OP.Right) return long(t) && number(i[4]) < 64;
    if (op === OP.Construct || op === OP.Fetch || op === OP.Read) return four(t);
    if (op === OP.Extract) return i.length === 5 && four(typeOf(i[3]));
    return [OP.Undef, OP.Copy, OP.Write, OP.IAdd, OP.ISub, OP.Select, OP.Equal, OP.Unequal, OP.Or, OP.Xor, OP.And, OP.Not, OP.Phi].includes(op) || !!COMPARES[op];
  };
  // (and only numbers a function works out, and constants)
  const here = new Set(body.filter((i) => of(result(i))).map((i) => i[2])), plain = (id) => here.has(id) || (long(typeOf(id)) && [OP.Constant, OP.Null].includes(opOf(defs.get(id))));
  if (body.some((i) => concerned(i) && !(known(i) && reads(i).every((k) => !of(typeOf(i[k])) || plain(i[k]))))) return false;

  const u32 = B.type(OP.TypeInt, 32, 0), two = B.type(OP.TypeVector, u32, 2), zero = B.constant(u32, 0), bool = () => B.type(20), half = new Map(), promised = new Set();
  // (the two halves of a number; of one that comes later, which a phi may name: the ids they will have)
  const halves = (id) => { if (!half.has(id)) { const c = defs.get(id); if (opOf(c) === OP.Constant) half.set(id, [B.constant(u32, c[3]), B.constant(u32, c[4])]); else if (opOf(c) === OP.Null) half.set(id, [zero, zero]); else { half.set(id, [B.id(), B.id()]); promised.add(id); } } return half.get(id); };
  eachInFunctions(m, (i, out) => {
    if (!concerned(i)) { out.push(i); return; }
    const op = opOf(i), id = i[2], make = (code, type, ...w) => { const r = B.id(); out.push(ins(code, type, r, ...w)); return r; };
    const is = (lo, hi) => { if (promised.has(id)) half.get(id).forEach((r, k) => out.push(ins(OP.Copy, u32, r, k ? hi : lo))); else half.set(id, [lo, hi]); }, pairOf = (x) => make(OP.Construct, two, ...halves(x)), parts = (x) => [make(OP.Extract, u32, x, 0), make(OP.Extract, u32, x, 1)];
    const either = (a, b) => (a === zero ? b : b === zero ? a : make(OP.Or, u32, a, b)), bits = (x) => (typeOf(x) === u32 ? x : make(OP.Bitcast, u32, x));
    if (atomic(op)) { const c = [...i]; for (const k of valuesAt(op)) if (c[k] !== undefined) c[k] = pairOf(c[k]); if (op !== 228) c[1] = two; out.push(c); if (op !== 228 && read.has(id)) is(...parts(id)); return; }
    if (op === OP.Fetch || op === OP.Read) { const c = [...i]; c[1] = two; out.push(c); is(...parts(id)); return; }
    if (op === OP.Write) { const c = [...i]; c[3] = pairOf(c[3]); out.push(c); return; }
    if (op === OP.Construct) { half.set(id, halves(i[3])); return; }   // (a texel: the first of its four is all there is of it)
    if (op === OP.Extract) { if (i[4] === 0) is(...halves(i[3])); else is(i[4] === 3 ? B.constant(u32, 1) : zero, zero); return; }
    if (op === OP.Undef) { is(zero, zero); return; }
    if (op === OP.Copy) { is(...halves(i[3])); return; }
    if (op === OP.UConvert || op === OP.SConvert) {
      if (!of(i[1])) { const [lo] = halves(i[3]); out.push(i[1] === u32 ? ins(OP.Copy, u32, id, lo) : isInt(i[1], 32) ? ins(OP.Bitcast, i[1], id, lo) : ins(OP.UConvert, i[1], id, lo)); return; }
      if (long(typeOf(i[3]))) { is(...halves(i[3])); return; }
      const lo = isInt(typeOf(i[3]), 16) ? make(OP.UConvert, u32, i[3]) : bits(i[3]); is(lo, op === OP.UConvert ? zero : make(OP.RightSigned, u32, lo, B.constant(u32, 31))); return;
    }
    if (op === OP.Bitcast) {
      if (!of(i[1])) { if (i[1] === two) out.push(ins(OP.Construct, two, id, ...halves(i[3]))); else out.push(ins(OP.Bitcast, i[1], id, pairOf(i[3]))); return; }
      if (long(typeOf(i[3]))) { is(...halves(i[3])); return; }
      is(...parts(typeOf(i[3]) === two ? i[3] : make(OP.Bitcast, two, i[3]))); return;
    }
    if (op === OP.Phi) { const [lo, hi] = promised.has(id) ? half.get(id) : [B.id(), B.id()]; half.set(id, [lo, hi]); promised.delete(id); [lo, hi].forEach((r, h) => out.push(ins(OP.Phi, u32, r, ...i.slice(3).map((w, k) => (k % 2 ? w : halves(w)[h]))))); return; }
    if (op === OP.Select) { const a = halves(i[4]), b = halves(i[5]); is(make(OP.Select, u32, i[3], a[0], b[0]), make(OP.Select, u32, i[3], a[1], b[1])); return; }
    const [a, b] = halves(i[3]);
    if (op === OP.Not) { is(make(OP.Not, u32, a), make(OP.Not, u32, b)); return; }
    if (op === OP.Left || op === OP.RightSigned || op === OP.Right) {
      const n = number(i[4]), by = (k) => B.constant(u32, k), move = (code, x, k) => (k === 0 || x === zero ? x : make(code, u32, x, by(k))), high = op === OP.RightSigned ? () => move(OP.RightSigned, b, 31) : () => zero;
      if (n === 0) is(a, b); else if (op === OP.Left) is(n < 32 ? move(OP.Left, a, n) : zero, n < 32 ? either(move(OP.Left, b, n), move(OP.Right, a, 32 - n)) : move(OP.Left, a, n - 32));
      else is(n < 32 ? either(move(OP.Right, a, n), move(OP.Left, b, 32 - n)) : move(op, b, n - 32), n < 32 ? move(op, b, n) : high());
      return;
    }
    const [c, d] = halves(i[4]);
    if (op === OP.Or) { is(either(a, c), either(b, d)); return; }
    if (op === OP.And || op === OP.Xor) { is(make(op, u32, a, c), make(op, u32, b, d)); return; }
    if (op === OP.IAdd) { const lo = make(OP.IAdd, u32, a, c), more = make(OP.Select, u32, make(OP.ULess, bool(), lo, a), B.constant(u32, 1), zero); is(lo, make(OP.IAdd, u32, make(OP.IAdd, u32, b, d), more)); return; }
    if (op === OP.ISub) { const lo = make(OP.ISub, u32, a, c), less = make(OP.Select, u32, make(OP.ULess, bool(), a, c), B.constant(u32, 1), zero); is(lo, make(OP.ISub, u32, make(OP.ISub, u32, b, d), less)); return; }
    if (op === OP.Equal || op === OP.Unequal) { out.push(ins(op === OP.Equal ? OP.LogicalAnd : OP.LogicalOr, i[1], id, make(op, i[1], a, c), make(op, i[1], b, d))); return; }
    // (signed numbers are compared by their high halves as signed ones)
    const [high, low] = COMPARES[op], signed = high === 173 || high === 177, s = (x) => (signed ? make(OP.Bitcast, B.type(OP.TypeInt, 32, 1), x) : x);
    out.push(ins(OP.LogicalOr, i[1], id, make(high, i[1], s(b), s(d)), make(OP.LogicalAnd, i[1], make(OP.Equal, i[1], b, d), make(low, i[1], a, c))));
  });
  return true;
}

// Whether all that is asked of a texel read as a pair is if its high half is less than a number: what is nearest so far, before
// something nearer is written there (Unreal Engine's Nanite)
export function askedIfNearer(m, texel) {
  const parts = new Map([[texel, [0, 1]]]);   // (what has them: which half each of its numbers is, -1 for none)
  for (const i of m.insts.slice(m.insts.findIndex((j) => opOf(j) === OP.Function))) {
    const op = opOf(i), at = reads(i).filter((k) => parts.has(i[k])); if (!at.length) continue;
    const of = (id) => parts.get(id) ?? [-1];
    if (op === OP.Extract && i.length === 5) parts.set(i[2], [of(i[3])[i[4]] ?? -1]);
    else if (op === OP.Construct) { const all = []; for (const id of i.slice(3)) all.push(...of(id)); parts.set(i[2], all); }
    else if (op === OP.Copy) parts.set(i[2], of(i[3]));
    else if (!((op === OP.ULess && at.length === 1 && at[0] === 3) || (op === 172 && at.length === 1 && at[0] === 4)) || of(i[at[0]]).some((h) => h !== 1)) { if (at.some((k) => of(i[k]).some((h) => h >= 0))) return false; }
  }
  return true;
}
