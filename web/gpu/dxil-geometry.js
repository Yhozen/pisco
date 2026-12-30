// SPDX-License-Identifier: GPL-2.0-or-later
// A geometry shader in DXIL that passes its triangle on and chooses the layer it goes to (docs/spec/shaders.md
// #a-geometry-shader-that-passes-a-triangle-on; dxbc2wgsl.js passedOn is the same for DXBC). Read from its SPIR-V: each
// output of the three vertices has to be the same output of the vertex shader's, of its own vertex. Unreal Engine fills the
// slices of a volume that way.
import { parse, opOf } from './spirv-prep.js';
import { outputsOf } from './dxil-prep.js';

const OP = { Mode: 16, Constant: 43, Variable: 59, Load: 61, Store: 62, AccessChain: 65, InBounds: 66, Decorate: 71, Composite: 80, Extract: 81, Bitcast: 124, Emit: 218, End: 219, Label: 248, Branch: 249, Return: 253, FunctionEnd: 56, Function: 54 };
const POSITION = 0, LAYER = 9;

// (container: its bytes.) Returned: { layer: { reg, c, to } or null: the vertex shader's output that has the layer, and
// where in its own outputs it is, each: { n, at } or null: the triangle goes to each of the first n layers, and the flat
// outputs that give its number, regs: the registers it gives }.
// Throws, and says what it does more
export function passedOnDxil(bytes, container) {
  const no = (what) => { throw new Error(`a geometry shader of triangles that does more than pass them on: ${what}`); };
  const m = parse(bytes), place = new Map(), constants = new Map(), outs = new Set(), at = new Map(), values = new Map(), now = new Map(), emits = []; let inside = false, ends = 0;
  for (const i of m.insts) if (opOf(i) === OP.Decorate && [11, 30, 31].includes(i[2])) place.set(i[1], { ...place.get(i[1]), [i[2]]: i[3] });
  const of = (v) => { const p = place.get(v); return p?.[11] !== undefined ? `b${p[11]}` : `r${p?.[30] ?? 0}`; };
  for (const i of m.insts) {
    const op = opOf(i);
    if (op === OP.Mode && i[2] === 0 && i[3] > 1) no(`it has ${i[3]} instances`);
    if (op === OP.Mode && [19, 20, 21, 23, 27, 28].includes(i[2])) no('it is not one of triangles to a strip of triangles');
    if (op === OP.Constant) constants.set(i[2], i[3]);
    if (op === OP.Variable && (i[3] === 1 || i[3] === 3)) { at.set(i[2], { v: i[2], out: i[3] === 3, path: [] }); if (i[3] === 3) outs.add(i[2]); }
    if (op === OP.Function) { inside = true; continue; }
    if (!inside) continue;
    const from = (id) => at.get(id) ?? no('it reads something else than its inputs');
    if (op === OP.AccessChain || op === OP.InBounds) { const p = from(i[3]); at.set(i[2], { ...p, path: [...p.path, ...i.slice(4).map((x) => constants.get(x) ?? no('it reads a register by a number it works out'))] }); }
    else if (op === OP.Load) { const p = from(i[3]); if (p.out) no('it reads what it wrote'); values.set(i[2], { of: of(p.v), vertex: p.path[0], c: (place.get(p.v)?.[31] ?? 0) + (p.path[1] ?? 0), whole: p.path.length < 2 }); }
    else if (op === OP.Store) { const p = from(i[1]), x = values.get(i[2]) ?? (constants.has(i[2]) ? { imm: constants.get(i[2]) } : no('it works a value out')); now.set(`${p.v}/${p.path[0] ?? ''}`, { ...x, to: of(p.v), at: (place.get(p.v)?.[31] ?? 0) + (p.path[0] ?? 0) }); }
    else if (op === OP.Extract && values.get(i[3])?.whole && i.length === 5) { const x = values.get(i[3]); values.set(i[2], { ...x, c: x.c + i[4], whole: false }); }
    else if (op === OP.Bitcast && values.has(i[3])) values.set(i[2], values.get(i[3]));
    else if (op === OP.Emit) emits.push(new Map(now));
    else if (op === OP.End) { if (emits.length % 3) no('it cuts its strip'); ends = emits.length; }
    else if (![OP.Label, OP.Branch, OP.Return, OP.FunctionEnd].includes(op)) no(`it has an instruction that is no copy (${op})`);
  }
  // (several triangles: the same one to each of the first n layers, whose number the layer and flat outputs give)
  const n = emits.length / 3; if (!n || n % 1 || (n > 1 && ends !== emits.length)) no(`it makes ${emits.length} vertices`);
  let layer = null, each = null; const regs = new Set(), named = () => outputsOf(container).find((e) => e.name.toUpperCase() === 'SV_RENDERTARGETARRAYINDEX');
  for (const k of emits[0].keys()) {
    const all = emits.map((e) => e.get(k)), [a, b, c] = all, isLayer = a.to === `b${LAYER}`;
    if (n > 1 && all.every((x, j) => x?.imm === Math.floor(j / 3))) { each ??= { n, layer: false, at: [] }; if (isLayer) each.layer = true; else if (a.to[0] === 'r') each.at.push({ reg: +a.to.slice(1), c: a.at }); else no('a built-in output is a layer\'s number'); continue; }
    if (all.some((x, j) => j > 2 && (x?.of !== all[j % 3]?.of || x?.c !== all[j % 3]?.c || x?.vertex !== all[j % 3]?.vertex || x?.imm !== undefined))) no('its triangles are not the same one');
    if (!b || !c || a.imm !== undefined || [a, b, c].some((x, n) => x.of !== a.of || x.c !== a.c || (!isLayer && x.vertex !== n))) no('an output of a vertex is not that vertex\'s own');
    if (isLayer) { if (a.of[0] !== 'r') no('its layer is no output of the vertex shader'); layer = { reg: +a.of.slice(1), c: a.c }; } else if (a.of !== a.to || a.c !== a.at) no('it gives an output in another place');
    else if (a.to[0] === 'r') regs.add(+a.to.slice(1)); else if (a.to !== `b${POSITION}`) no(`it writes SPIR-V's built-in ${a.to.slice(1)}`);
  }
  if (n > 1 && (!each?.layer || layer)) no('its triangles do not go to a layer each');
  if (each) { const to = named(); each.at.push({ reg: to.register, c: Math.log2(to.mask & -to.mask) | 0 }); if (each.at.some((x) => regs.has(x.reg))) no('a layer\'s number shares its register'); }
  if (layer) layer.to = named();
  return { layer, each, regs };
}
