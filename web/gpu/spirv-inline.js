// SPDX-License-Identifier: GPL-2.0-or-later
// spirv-inline: the functions of a SPIR-V module that are given a certain variable by its address, put in place of their calls.
// For ray queries (spirv-rays.js): naga takes one on a function's own variable only, and wgpu, which many Rust programs draw
// through, writes each operation on a query as a function that is given it (naga's back/spv/ray/query.rs).
// A function of ours has one return, at its end, as wgpu's have. One that returns in the middle is refused: its rest
// would need a way around.
const OP = { Name: 5, MemberName: 6, Line: 8, ExtInst: 12, Function: 54, FunctionParameter: 55, FunctionEnd: 56, FunctionCall: 57, Variable: 59, Load: 61, Store: 62, CopyMemory: 63, ArrayLength: 68, Decorate: 71,
  VectorShuffle: 79, CompositeExtract: 81, CompositeInsert: 82, CopyObject: 83, Phi: 245, LoopMerge: 246, SelectionMerge: 247, Label: 248, BranchConditional: 250, Switch: 251, Return: 253, ReturnValue: 254 };
const opOf = (i) => i[0] & 0xFFFF, ins = (op, ...w) => [((w.length + 1) << 16) | op, ...w];

// The operands of an instruction in a function that are no ids, but numbers: from which word on, or which. All others are ids
const FROM = { [OP.Line]: 2, [OP.Load]: 4, [OP.Store]: 3, [OP.CopyMemory]: 3, [OP.ArrayLength]: 4, [OP.VectorShuffle]: 5, [OP.CompositeExtract]: 4, [OP.CompositeInsert]: 5, [OP.LoopMerge]: 3, [OP.SelectionMerge]: 2, [OP.BranchConditional]: 4 };
const ONE = { [OP.ExtInst]: 4, [OP.Variable]: 3, 87: 5, 88: 5, 89: 6, 90: 6, 91: 5, 92: 5, 93: 6, 94: 6, 95: 5, 96: 6, 97: 6, 98: 5, 99: 4 };   // (87 to 99: an image's operands, a mask and then ids)
const isNumber = (i, k) => { const op = opOf(i); return k >= (FROM[op] ?? Infinity) || k === ONE[op] || (op === OP.Switch && k > 2 && k % 2 === 1) || (op >= 342 && op <= 366 && k === 4); };
const renamed = (i, to) => i.map((w, k) => (k && !isNumber(i, k) ? to.get(w) ?? w : w));

// `given(type)`: whether a pointer of this type is to such a variable. Returns how many calls were put in place
export function inlineGiven(m, B, given) {
  const functions = []; let f = null; const before = [];
  for (const i of m.insts) {
    if (opOf(i) === OP.Function) functions.push(f = { id: i[2], params: [], insts: [], taken: false });
    if (!f) { before.push(i); continue; }
    f.insts.push(i); if (opOf(i) === OP.FunctionParameter) { f.params.push(i[2]); f.taken ||= given(i[1]); }
    if (opOf(i) === OP.FunctionEnd) f = null;
  }
  const taken = new Map(functions.filter((g) => g.taken).map((g) => [g.id, g])); if (!taken.size) return 0;
  const calls = (g) => g.insts.filter((i) => opOf(i) === OP.FunctionCall && taken.has(i[3])); let n = 0;
  // the innermost first: a function that is put in place has no such call itself. (SPIR-V has no recursion)
  const done = new Set(), finish = (g) => { if (done.has(g)) return; done.add(g); for (const i of calls(g)) finish(taken.get(i[3])); if (calls(g).length) n += putInPlace(g, taken, B); };
  for (const g of functions) if (!g.taken) finish(g);
  // (what is said of the ids that go with them: names, decorations)
  const gone = new Set([...taken.values()].flatMap((g) => g.insts.flatMap((i) => (opOf(i) === OP.Label ? [i[1]] : definesOne(i) ? [i[2]] : []))));
  m.insts = [...before.filter((i) => ![OP.Name, OP.Decorate].includes(opOf(i)) || !gone.has(i[1])), ...functions.filter((g) => !g.taken).flatMap((g) => g.insts)];
  return n;
}
function putInPlace(g, taken, B) {
  const out = [], variables = [], ends = new Map(); let label = 0, tail = 0, n = 0;   // (the block of the function's own, and the one its rest is in by now)
  for (const i of g.insts) {
    const op = opOf(i), f = op === OP.FunctionCall ? taken.get(i[3]) : null;
    if (op === OP.Label) label = tail = i[1];
    if (op === OP.LoopMerge && tail !== label) throw new Error('a ray query given to a function where a loop begins');
    if (!f) { out.push(i); if (label) ends.set(label, tail); continue; }
    const body = f.insts.filter((x) => ![OP.Function, OP.FunctionParameter, OP.FunctionEnd].includes(opOf(x))), returns = body.filter((x) => opOf(x) === OP.Return || opOf(x) === OP.ReturnValue);
    if (returns.length !== 1 || returns[0] !== body.at(-1)) throw new Error('a ray query given to a function that returns in the middle');
    const to = new Map(f.params.map((p, k) => [p, i[4 + k]]));
    body.forEach((x, k) => { if (opOf(x) === OP.Label) to.set(x[1], k ? B.id() : tail); else if (definesOne(x)) to.set(x[2], B.id()); });
    for (const x of body.slice(1, -1)) {
      const y = renamed(x, to);
      if (opOf(x) === OP.Variable) { variables.push(ins(OP.Variable, y[1], y[2], y[3])); if (y.length > 4) out.push(ins(OP.Store, y[2], y[4])); continue; }   // (its first value at each call)
      if (opOf(y) === OP.Label) tail = y[1]; out.push(y);
    }
    if (opOf(returns[0]) === OP.ReturnValue) out.push(ins(OP.CopyObject, i[1], i[2], to.get(returns[0][1]) ?? returns[0][1]));
    n++;
  }
  // (a value that depends on where the program came from names the block; its last part is another one now)
  for (const i of g.insts) if (opOf(i) === OP.Phi) for (let k = 4; k < i.length; k += 2) if (ends.has(i[k])) i[k] = ends.get(i[k]);
  const at = out.findIndex((i) => opOf(i) === OP.Label) + 1; g.insts = [...out.slice(0, at), ...variables, ...out.slice(at)]; return n;
}
// Whether an instruction gives its second word a value: all in a function but these
const NONE = new Set([OP.Line, OP.FunctionEnd, 317, OP.Store, OP.CopyMemory, 64, 99, 218, 219, 220, 221, 224, 225, 228, OP.LoopMerge, OP.SelectionMerge, 249, OP.BranchConditional, OP.Switch, 252, OP.Return, OP.ReturnValue, 255, 256, 257, 4416, 4473, 4474, 4475, 4476, 5380]);
const definesOne = (i) => !NONE.has(opOf(i)) && opOf(i) !== OP.Label;
