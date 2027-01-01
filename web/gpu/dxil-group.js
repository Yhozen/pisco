// SPDX-License-Identifier: GPL-2.0-or-later
// Barriers inside control flow (dxil-prep.js calls this; docs/spec/shaders.md#barriers). A browser lets a barrier of the
// thread group be only where it can see that every thread of the group comes, and it does not see it in what a wave of threads
// agreed on, in what is read from shared memory or in a texture the shader writes. Direct3D wants of the app that all come. So of
// each condition that decides whether, or how often, such a barrier is reached the group's first thread's is taken, and every thread
// reads that: a call of _same(), whose body finishDxil writes. Not where the browser sees it itself: a call is two barriers more.
import { opOf, ins } from './spirv-prep.js';
import { eachInFunctions, reads } from './dxil-prep.js';

const OP = { TypeInt: 21, TypeVector: 23, TypeFunction: 33, Constant: 43, Function: 54, Parameter: 55, FunctionEnd: 56, Call: 57, Variable: 59, TexelPointer: 60, Load: 61, AccessChain: 65, InBounds: 66, ArrayLength: 68, Decorate: 71, MemberDecorate: 72, Read: 98, Select: 169, Unequal: 171, Barrier: 224, Phi: 245, LoopMerge: 246, SelectionMerge: 247, Label: 248, Branch: 249, Conditional: 250, Switch: 251, ReturnValue: 254 };
const WORKGROUP = 2, INPUT = 1, UNIFORM = 2, STORAGE = 12, CONSTANT = 0, NON_WRITABLE = 24, BUILTIN = 11, EVEN_INPUTS = [24, 26];   // (NumWorkgroups, WorkgroupId)

// The blocks of a function, and on which conditions each depends: those that decide whether it runs
function blocks(list) {
  const all = new Map(); let b = null;
  list.forEach((i, at) => {
    const op = opOf(i); if (op === OP.Label) { b = { id: i[1], next: [], last: null, body: [] }; all.set(i[1], b); return; } if (!b) return;
    b.body.push(i); if (op < OP.Branch || op > 255) return;
    b.last = i; b.next = [...new Set(op === OP.Branch ? [i[1]] : op === OP.Conditional ? [i[2], i[3]] : op === OP.Switch ? i.slice(2).filter((_, k) => k % 2 === 0) : [])]; b = null;
  });
  // what every way from a block to the end goes through first (its immediate post-dominator; END: nothing but the end)
  const END = { id: -1, next: [] }, back = new Map([[END, []]]); for (const x of all.values()) back.set(x, []);
  for (const x of all.values()) for (const n of x.next.length ? x.next.map((k) => all.get(k)) : [END]) back.get(n).push(x);
  const order = [], seen = new Set([END]), stack = [[END, 0]];
  while (stack.length) { const top = stack.at(-1), from = back.get(top[0]); if (top[1] < from.length) { const x = from[top[1]++]; if (!seen.has(x)) { seen.add(x); stack.push([x, 0]); } } else { order.push(top[0]); stack.pop(); } }
  order.reverse(); order.forEach((x, k) => { x.at = k; }); END.after = END;
  for (let more = true; more;) {
    more = false;
    for (const x of order) {
      if (x === END) continue; let to = null;
      for (const n of x.next.length ? x.next.map((k) => all.get(k)) : [END]) if (n.after) { if (!to) to = n; else { let a = n, c = to; while (a !== c) { while (a.at > c.at) a = a.after; while (c.at > a.at) c = c.after; } to = a; } }
      if (to && x.after !== to) { x.after = to; more = true; }
    }
  }
  for (const x of all.values()) x.on = new Set();
  for (const x of all.values()) if (x.next.length > 1) for (const k of x.next) for (let r = all.get(k); r && r !== x.after && r !== END; r = r.after) r.on.add(x);
  for (const x of all.values()) for (const n of x.next) { const y = all.get(n); (y.from ??= []).push(x); }
  return all;
}

// (what comes back: the function's number, 0 where nothing changed)
export function groupSyncs(m, B) {
  const { types } = B.defs(), fixed = new Map(m.insts.filter((i) => opOf(i) === OP.Constant).map((i) => [i[2], i[3]])), waits = (i) => opOf(i) === OP.Barrier && fixed.get(i[1]) === WORKGROUP;
  const lists = []; for (const i of m.insts) { const op = opOf(i); if (op === OP.Function) lists.push([]); if (lists.length && (op === OP.Function || lists.at(-1).open)) { lists.at(-1).open = op !== OP.FunctionEnd; lists.at(-1).push(i); } }
  // (a function that has one, and one that calls such a function)
  const wait = new Set(lists.filter((l) => l.some(waits)).map((l) => l[0][2])); if (!wait.size) return 0;
  for (let more = true; more;) { more = false; for (const l of lists) if (!wait.has(l[0][2]) && l.some((i) => opOf(i) === OP.Call && wait.has(i[3]))) { wait.add(l[0][2]); more = true; } }

  // which variables' values the browser knows to be the same for the whole group
  const marks = new Map(); for (const i of m.insts) if (opOf(i) === OP.Decorate) { const d = marks.get(i[1]) ?? {}; d[i[2]] = i[3] ?? true; marks.set(i[1], d); }
  const readOnly = new Set(m.insts.filter((i) => opOf(i) === OP.MemberDecorate && i[3] === NON_WRITABLE).map((i) => i[1])), even = new Set();
  for (const v of m.insts) if (opOf(v) === OP.Variable && types.has(v[1])) {
    const d = marks.get(v[2]) ?? {}, t = types.get(v[1])[3];
    if (v[3] === UNIFORM || v[3] === CONSTANT || (v[3] === INPUT && EVEN_INPUTS.includes(d[BUILTIN])) || (v[3] === STORAGE && (d[NON_WRITABLE] || readOnly.has(t) || d[34] === 1))) even.add(v[2]);
  }
  const ask = new Set();
  for (const l of lists) {
    if (!wait.has(l[0][2])) continue;
    const all = blocks(l), decide = new Set(), work = [...all.values()].filter((b) => b.body.some((i) => waits(i) || (opOf(i) === OP.Call && wait.has(i[3]))));
    for (const b of work) for (const x of b.on) if (!decide.has(x)) { decide.add(x); work.push(x); }
    if (!decide.size) continue;
    // what may differ from thread to thread: found by going on until nothing more is found
    const varies = new Set(), own = new Set(l.filter((i) => opOf(i) === OP.Variable).map((i) => i[2])), branch = (x) => (opOf(x.last) === OP.Conditional || opOf(x.last) === OP.Switch ? x.last[1] : 0), parts = (x) => !decide.has(x) && varies.has(branch(x));
    const differs = (i, b) => {
      const op = opOf(i); if ([...b.on].some(parts)) return true;   // (worked out where not every thread comes)
      if (op === OP.Parameter || op === OP.Call || op === OP.Read || op === OP.TexelPointer || (op >= 227 && op <= 242) || (op >= 333 && op <= 366) || (op >= 4416 && op <= 6030)) return true;
      if (op === OP.Load || op === OP.AccessChain || op === OP.InBounds || op === OP.ArrayLength) return (!even.has(i[3]) && !l.places.has(i[3])) || own.has(i[3]) || reads(i).some((k) => varies.has(i[k]));
      if (op === OP.Phi) { const from = b.from ?? []; if (from.some((x) => parts(x) || [...x.on].some(parts))) return true; }
      return reads(i).some((k) => varies.has(i[k]));
    };
    l.places = new Set(l.filter((i) => opOf(i) === OP.AccessChain || opOf(i) === OP.InBounds).map((i) => i[2]));
    for (let more = true; more;) { more = false; for (const b of all.values()) for (const i of b.body) if (i.length > 2 && types.has(i[1]) && !varies.has(i[2]) && differs(i, b)) { varies.add(i[2]); more = true; } }
    for (const x of decide) if (varies.has(branch(x))) ask.add(x.last);
  }
  if (!ask.size) return 0;

  const u32 = B.type(OP.TypeInt, 32, 0), one = B.constant(u32, 1), zero = B.constant(u32, 0), same = B.id(), bool = B.type(20), typed = B.type(OP.TypeFunction, u32, u32);
  eachInFunctions(m, (i, out) => {
    if (!ask.has(i)) { out.push(i); return; }
    // (before what says where the ways meet again, which stands right before the branch)
    const op = opOf(i), merge = [OP.LoopMerge, OP.SelectionMerge].includes(opOf(out.at(-1))) ? out.pop() : null, make = (code, type, ...w) => { const r = B.id(); out.push(ins(code, type, r, ...w)); return r; };
    i[1] = op === OP.Switch ? make(OP.Call, u32, same, i[1]) : make(OP.Unequal, bool, make(OP.Call, u32, same, make(OP.Select, u32, i[1], one, zero)), zero);
    if (merge) out.push(merge); out.push(i);
  }, () => { const v = B.id(); return [ins(OP.Function, u32, same, 0, typed), ins(OP.Parameter, u32, v), ins(OP.Label, B.id()), ins(OP.ReturnValue, v), ins(OP.FunctionEnd)]; });
  return same;
}
