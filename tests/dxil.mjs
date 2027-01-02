// SPDX-License-Identifier: GPL-2.0-or-later
// What web/gpu/dxil-prep.js does to a DXIL shader's SPIR-V before naga reads it, on small modules made here (tests/run.sh dxil):
//   - ids-*: one id put in another's place, and constants made anew: the ids of an instruction change and none of its
//     numbers, though they are the same number (NMax is 80 of GLSL.std.450, and 80 was an id: it became a search for a bit)
//   - halves-*: 32 bits as two halves or two 16-bit integers, and back, which WGSL has no bit cast for
//   - count-*: how many threads of a wave said yes, and how many before this one
//   - discard-*: a discard in the middle of a block, and the question whether this is a helper after it
//   - nan-*: the question for a NaN is asked of the bits; memory operands go
//   - sign-*: a shift to the right that keeps the sign, of numbers whose type has none: naga 31 moves zeros in
//   - long-*: the bits of a 64-bit integer as two of 32 and back, and by how many bits one is moved
//   - constants-*: a constant buffer read as rows and as single numbers is one of rows
//   - geometry-*: a geometry shader that passes its triangle on to a layer, or to each of n (web/gpu/dxil-geometry.js), one that makes others, and
//     what it does more, which is refused
//   - pipeline-*: the name of a raytracing pipeline's shader (web/gpu/rays-state.js) is of all a library says but the names of its values
//   - places-*: registers of spaces a browser has no binding for go to a free one; those it has stay
//   - rows-*: more groups in a row than a browser has, in rows (web/gpu/dxil-device.js, wide.js): each thread once, and none besides
// Each module that comes out is read by naga, where one is installed (NAGA, naga), and the WGSL is checked by it again.
import { forBrowser } from '../web/gpu/dxil-device.js';
import { writeFileSync, readFileSync, mkdtempSync, rmSync } from 'node:fs'; import { execFileSync } from 'node:child_process'; import { tmpdir } from 'node:os'; import path from 'node:path';
import { rewriteDxil, finishDxil, smallPlaces } from '../web/gpu/dxil-prep.js'; import { passedOnDxil } from '../web/gpu/dxil-geometry.js'; import { layered, readingVertices, typedParts, typedFault, smallWritten, smallStores } from '../web/gpu/dxbc2wgsl.js';
import { texelsOnTexture } from '../web/gpu/dxbc2wgsl.js';
import { pack, unpack, packedDigest, isPacked } from '../web/gpu/rays-state.js';
import { leave } from '../web/leave.mjs';

const op = (code, ...w) => [((w.length + 1) << 16) | code, ...w];
const str = (s) => { const b = new TextEncoder().encode(s), w = new Uint32Array(Math.floor(b.length / 4) + 1); new Uint8Array(w.buffer).set(b); return Array.from(w); };
const module = (bound, insts) => new Uint8Array(new Uint32Array([0x07230203, 0x10300, 0, bound, 0, ...insts.flat()]).buffer);
const parse = (bytes) => { const w = new Uint32Array(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length)), out = []; for (let o = 5; o < w.length; o += w[o] >>> 16) out.push(Array.from(w.subarray(o, o + (w[o] >>> 16)))); return out; };
const of = (i) => i[0] & 0xFFFF, all = (l, code) => l.filter((i) => of(i) === code);
const EMPTY = (() => { const b = new Uint8Array(32); b.set([0x44, 0x58, 0x42, 0x43]); new DataView(b.buffer).setUint32(24, 32, true); return b; })();   // (a container with nothing in it)

// Types, constants and private variables every case has (ids to 49), and its own body (ids from 50). The results are stored in
// the private ones, so that naga keeps them
const T = { void: 1, fn: 2, float: 3, half: 4, uint: 5, short: 6, bool: 7, h2: 8, s2: 9, v4: 10, f2: 11, pf: 12, pu: 13, pb: 14, pv4: 15, ph: 16, ps: 17, std: 18, main: 19, label: 20,
  F: 21, U: 22, V: 23, H: 24, S: 25, one: 26, two: 27, three: 28, yes: 29, half1: 30, nan: 31, scope: 28, zero: 32, ph2: 33, H2: 34, ps2: 35, S2: 36, short9: 37 };
function shader(body, { stage = 'compute', bound = 200, more = [], marks = [] } = {}) {
  const head = [op(17, 1), op(17, 9), op(17, 22), op(17, 61), op(17, 64), op(11, T.std, ...str('GLSL.std.450')), op(14, 0, 1), op(15, stage === 'compute' ? 5 : 4, T.main, ...str('main')),
    stage === 'compute' ? op(16, T.main, 17, 1, 1, 1) : op(16, T.main, 7), ...marks, op(19, T.void), op(33, T.fn, T.void), op(22, T.float, 32), op(22, T.half, 16), op(21, T.uint, 32, 0), op(21, T.short, 16, 0), op(20, T.bool), op(23, T.h2, T.half, 2), op(23, T.s2, T.short, 2), op(23, T.v4, T.uint, 4), op(23, T.f2, T.float, 2),
    op(32, T.pf, 6, T.float), op(32, T.pu, 6, T.uint), op(32, T.pb, 6, T.bool), op(32, T.pv4, 6, T.v4), op(32, T.ph, 6, T.half), op(32, T.ps, 6, T.short), op(32, T.ph2, 6, T.h2), op(32, T.ps2, 6, T.s2),
    op(59, T.pf, T.F, 6), op(59, T.pu, T.U, 6), op(59, T.pv4, T.V, 6), op(59, T.ph, T.H, 6), op(59, T.ps, T.S, 6), op(59, T.ph2, T.H2, 6), op(59, T.ps2, T.S2, 6),
    op(43, T.float, T.one, 0x3F800000), op(43, T.uint, T.two, 2), op(43, T.uint, T.three, 3), op(41, T.bool, T.yes), op(43, T.half, T.half1, 0x3C00), op(43, T.short, T.nan, 0x7E00), op(43, T.uint, T.zero, 0), op(43, T.short, T.short9, 9), ...more];
  const bytes = module(bound, [...head, op(54, T.void, T.main, 0, T.fn), op(248, T.label), ...body, op(253), op(56)]);
  const r = rewriteDxil(bytes, { stage, entry: 'main', resources: [], workgroup: [1, 1, 1], inputs: [] }, EMPTY); return { list: parse(r.bytes), bytes: r.bytes };
}
const naga = process.env.NAGA || 'naga'; let has = true; try { execFileSync(naga, ['--version'], { stdio: 'ignore' }); } catch { has = false; }
const dir = mkdtempSync(path.join(tmpdir(), 'pisco-dxil-'));
function read(bytes) {   // (what naga says against it, or null; and the WGSL)
  if (!has) return { wgsl: null, no: null };
  const spv = path.join(dir, 'a.spv'), wgsl = path.join(dir, 'a.wgsl'); writeFileSync(spv, bytes);
  const run = (...a) => { try { execFileSync(naga, a, { stdio: ['ignore', 'ignore', 'pipe'] }); return null; } catch (e) { return String(e.stderr || e).split('\n').filter((l) => l.trim() && !l.includes('WARN')).slice(0, 3).join(' | '); } };
  const no = run('--keep-coordinate-space', spv, wgsl) ?? run(wgsl); return { wgsl: no ? null : readFileSync(wgsl, 'utf8'), no };
}
const cases = [], add = (name, make, look) => cases.push([name, () => { const r = make(), n = read(r.bytes); return look(r.list, n.wgsl) ?? n.no; }]);
const store = (to, id) => op(62, to, id), load = (type, id, from) => op(61, type, id, from);

// A NaN kept through a half, as dxil-spirv writes it: the select goes, and its id is the converted value's
const keptNan = (id) => [load(T.half, 50, T.H), op(156, T.bool, 51, 50), op(124, T.half, 52, T.nan), op(169, T.half, id, 51, 52, 50)];
for (const [name, number] of [['nmax', 80], ['nmin', 79], ['mix', 46], ['fma', 50]]) if (number >= 54) add(`ids-${name}`, () => shader([...keptNan(number), op(115, T.float, 100, number), load(T.float, 101, T.F), op(12, T.float, 102, T.std, number, 100, 101), store(T.F, 102)]),
  (l) => { const e = all(l, 12)[0]; return !e ? 'the operation is gone' : e[4] !== number ? `operation ${number} became ${e[4]}` : all(l, 169).length ? 'the select is still there' : null; });
// (6 is the storage class of a private variable, and here a constant of 16 bits has an id that is a number of others)
add('ids-shuffle', () => shader([load(T.v4, 50, T.V), op(79, T.v4, 51, 50, 50, 3, 2, 1, 0), op(82, T.v4, 52, T.two, 51, 3), op(81, T.uint, 53, 52, 1), store(T.U, 53), store(T.V, 52), op(12, T.short, 54, T.std, 38, T.short9, T.short9), store(T.S, 54)]),
  (l) => { const s = all(l, 79)[0], c = all(l, 82)[0], x = all(l, 81)[0]; return String(s?.slice(5)) !== '3,2,1,0' ? `the shuffle is ${s?.slice(5)}` : c?.[5] !== 3 ? 'the place it is put in changed' : x?.[4] !== 1 ? 'the part taken changed' : null; });

for (const [name, from, to, F, G] of [['of-uint', T.uint, T.s2, T.U, T.S2], ['of-uint-halves', T.uint, T.h2, T.U, T.H2], ['of-float', T.float, T.h2, T.F, T.H2], ['to-uint', T.s2, T.uint, T.S2, T.U], ['to-uint-halves', T.h2, T.uint, T.H2, T.U], ['to-float', T.h2, T.float, T.H2, T.F]])
  add(`halves-${name}`, () => shader([load(from, 50, F), op(124, to, 51, 50), store(G, 51)]), (l) => { const pair = new Set([T.h2, T.s2]), types = new Map(l.filter((i) => i.length > 2 && ![71, 72].includes(of(i))).map((i) => [i[2], i[1]])); return all(l, 124).some((i) => pair.has(i[1]) !== pair.has(types.get(i[3]))) ? 'the bit cast is still there' : null; });

const ballot = [load(T.uint, 50, T.U), op(170, T.bool, 51, 50, T.two), op(339, T.v4, 52, T.three, 51)];
add('count-all', () => shader([...ballot, op(342, T.uint, 53, T.three, 0, 52), store(T.U, 53)]), (l, w) => (all(l, 342).length ? 'the count is still there' : w && !/countOneBits/.test(w) ? 'no bits are counted' : null));
add('count-before', () => shader([...ballot, op(342, T.uint, 53, T.three, 2, 52), store(T.U, 53)]), (l, w) => (all(l, 342).length ? 'the count is still there' : all(l, 349)[0]?.[4] !== 2 ? 'no sum of those before' : w && !/subgroupExclusiveAdd/.test(w) ? 'WGSL has no sum of those before' : null));

const kill = [load(T.uint, 50, T.U), op(170, T.bool, 51, 50, T.two), op(247, 53, 0), op(250, 51, 52, 53), op(248, 52), op(5380), store(T.U, T.three), op(249, 53), op(248, 53)];
add('discard-middle', () => shader(kill, { stage: 'pixel' }), (l, w) => (all(l, 5380).length ? 'the demote is still there' : w && !/discard;/.test(w) ? 'nothing is discarded' : w && !/= 3u;/.test(w) ? 'what comes after it is gone' : null));
add('discard-asked', () => shader([...kill, op(5381, T.bool, 54), op(169, T.uint, 55, 54, T.two, T.three), store(T.U, 55)], { stage: 'pixel' }), (l, w) => (all(l, 5381).length ? 'the question is still there' : w && !/= true;/.test(w) ? 'a discard does not say so' : null));

add('nan-asked', () => shader([load(T.float, 50, T.F), op(156, T.bool, 51, 50), op(169, T.uint, 52, 51, T.two, T.three), store(T.U, 52)]), (l) => (all(l, 156).length ? 'IsNan is still there' : all(l, 172).length !== 1 ? 'its bits are not compared' : null));
add('nan-constant', () => shader([load(T.float, 50, T.F), op(12, T.float, 51, T.std, 80, 50, 60), store(T.F, 51)], { more: [op(43, T.float, 60, 0x7F800000)] }), (l) => (all(l, 43).some((i) => i[1] === T.float && i[3] === 0x7F800000) ? 'an infinity is a float constant' : null));
add('memory-operands', () => shader([op(61, T.uint, 50, T.U, 0x20), op(62, T.U, 50, 0x20)]), (l) => (all(l, 61).some((i) => i.length > 4) || all(l, 62).some((i) => i.length > 3) ? 'a memory operand is still there' : null));

add('sign-shift', () => shader([load(T.uint, 50, T.U), op(195, T.uint, 51, 50, T.three), op(199, T.uint, 52, 51, T.two), store(T.U, 52)]), (l, w) => { const s = all(l, 195)[0], t = all(l, 21).find((i) => i[1] === s?.[1]); return t?.[3] !== 1 ? 'the shift is of an unsigned type' : w && !/bitcast<i32>\([^\n]*>>/.test(w) ? 'WGSL moves an unsigned number' : null; });

// (60: a 64-bit integer, 61 and 62: two of 32 bits, 63: 40 as one of 64)
const longs = (body) => shader(body, { more: [op(21, 60, 64, 0), op(23, 61, T.uint, 2), op(43, 60, 63, 40, 0)] });
add('long-parts', () => longs([load(T.uint, 50, T.U), op(80, 61, 51, 50, T.two), op(124, 60, 52, 51), op(128, 60, 53, 52, 63), op(124, 61, 54, 53), op(81, T.uint, 55, 54, 1), store(T.U, 55)]), (l) => (all(l, 124).some((i) => i[1] === 60 || i[1] === 61) ? 'a bit cast is still there' : null));
add('long-shift', () => longs([load(T.uint, 50, T.U), op(113, 60, 51, 50), op(196, 60, 52, 51, 63), op(194, 60, 53, 52, 51), op(113, T.uint, 54, 53), store(T.U, 54)]), (l) => {
  const type = new Map(l.filter((i) => i.length > 2 && ![71, 72].includes(of(i))).map((i) => [i[2], i[1]])); return [...all(l, 196), ...all(l, 194)].some((i) => type.get(i[4]) !== T.uint) ? 'by how many bits is a 64-bit number' : null; });

// (two variables at one register: 73 of rows, 83 of numbers)
const constantsOf = (stride) => () => shader([op(65, 76, 50, 83, T.zero, T.three), load(T.float, 51, 50), op(65, 75, 52, 73, T.zero, T.two), load(T.v4, 53, 52), op(142, T.v4, 54, 53, 51), store(T.V, 54)], { marks: [
  op(71, 70, 6, 16), op(72, 71, 0, 35, 0), op(71, 71, 2), op(71, 73, 34, 0), op(71, 73, 33, 0), op(71, 80, 6, stride), op(72, 81, 0, 35, 0), op(71, 81, 2), op(71, 83, 34, 0), op(71, 83, 33, 0)], more: [
  op(43, T.uint, 77, 4), op(43, T.uint, 78, 16), op(28, 70, T.v4, 77), op(30, 71, 70), op(32, 72, 2, 71), op(59, 72, 73, 2), op(32, 75, 2, T.v4), op(28, 80, T.float, 78), op(30, 81, 80), op(32, 82, 2, 81), op(59, 82, 83, 2), op(32, 76, 2, T.float)] });
add('constants-numbers', constantsOf(4), (l) => { const v = all(l, 59).filter((i) => i[3] === 2), c = all(l, 65).filter((i) => i[1] === 76)[0]; return v.length !== 1 ? `${v.length} constant buffers at the register` : c?.length !== 7 || c[3] !== v[0][2] ? 'a number is not one of a row' : null; });

// ---- a geometry shader's SPIR-V and its container's outputs: position, a varying at register 1 and the layer at 2 ----
const osg = () => {
  const names = ['SV_Position', 'TEXCOORD', 'SV_RenderTargetArrayIndex'], heads = 8 + 24 * names.length, texts = names.map((n) => [...new TextEncoder().encode(n), 0]), size = (heads + texts.flat().length + 3) & ~3, b = new Uint8Array(44 + size), v = new DataView(b.buffer);
  b.set(new TextEncoder().encode('DXBC'), 0); v.setUint32(24, b.length, true); v.setUint32(28, 1, true); v.setUint32(32, 36, true); b.set(new TextEncoder().encode('OSGN'), 36); v.setUint32(40, size, true); v.setUint32(44, 3, true); v.setUint32(48, 8, true);
  let at = heads; names.forEach((n, k) => { const o = 52 + 24 * k; v.setUint32(o, at, true); v.setUint32(o + 8, [1, 0, 4][k], true); v.setUint32(o + 12, [3, 3, 1][k], true); v.setUint32(o + 16, k, true); b[o + 20] = [15, 3, 1][k]; b.set(texts[k], 44 + at); at += texts[k].length; }); return b;
};
// (inputs 40 position, 41 the varying, 42 a number at register 2; outputs 43, 44, and 45 the layer. layers: how many the triangle goes to, 0: the one of input 42)
function geometry(layers, { spoil = null } = {}) {
  const body = []; let id = 60; const get = (type, ptr, from, v) => { const p = id++, x = id++; body.push(op(65, ptr, p, from, 20 + v), op(61, type, x, p)); return x; };
  for (let l = 0; l < (layers || 1); l++) { for (let v = 0; v < 3; v++) { const from = spoil === 'turned' && l === 1 ? 2 - v : v; let p = get(8, 30, 40, from); if (spoil === 'moved') { const q = id++; body.push(op(129, 8, q, p, p)); p = q; } body.push(op(62, 43, p), op(62, 44, get(9, 31, 41, from)), op(62, 45, layers ? 20 + l : get(7, 32, 42, from)), op(218)); } body.push(op(219)); }
  return module(400, [op(17, 2), op(14, 0, 1), op(15, 3, 1, ...str('main'), 40, 41, 42, 43, 44, 45), op(16, 1, 0, 1), op(16, 1, 22), op(16, 1, 26, 3 * (layers || 1)), op(16, 1, 29), op(71, 40, 11, 0), op(71, 43, 11, 0), op(71, 41, 30, 1), op(71, 44, 30, 1), op(71, 42, 30, 2), op(71, 45, 11, 9),
    op(19, 2), op(33, 3, 2), op(22, 6, 32), op(21, 7, 32, 0), op(23, 8, 6, 4), op(23, 9, 6, 2), ...[0, 1, 2, 3].map((k) => op(43, 7, 20 + k, k)), op(28, 10, 8, 23), op(28, 11, 9, 23), op(28, 12, 7, 23), op(32, 13, 1, 10), op(32, 14, 1, 11), op(32, 15, 1, 12), op(32, 30, 1, 8), op(32, 31, 1, 9), op(32, 32, 1, 7), op(32, 33, 3, 8), op(32, 34, 3, 9), op(32, 35, 3, 7),
    op(59, 13, 40, 1), op(59, 14, 41, 1), op(59, 15, 42, 1), op(59, 33, 43, 3), op(59, 34, 44, 3), op(59, 35, 45, 3), op(54, 2, 1, 0, 3), op(248, 5), ...body, op(253), op(56)]);
}
cases.push(['geometry-layer', () => { const p = passedOnDxil(geometry(0), osg()); return p.each || p.layer?.reg !== 2 || p.layer.c !== 0 || p.layer.to?.register !== 2 || String([...p.regs]) !== '1' ? JSON.stringify({ ...p, regs: [...p.regs] }) : null; }]);
cases.push(['geometry-each', () => { const p = passedOnDxil(geometry(3), osg()); return p.layer || p.each?.n !== 3 || JSON.stringify(p.each.at) !== '[{"reg":2,"c":0}]' || String([...p.regs]) !== '1' ? JSON.stringify({ ...p, regs: [...p.regs] }) : null; }]);
for (const [name, layers, spoil] of [['turned', 2, 'turned'], ['moved', 1, 'moved']]) cases.push([`geometry-${name}`, () => { try { passedOnDxil(geometry(layers, { spoil }), osg()); return 'it is taken for one that passes its triangle on'; } catch (e) { return /does more than pass them on/.test(e.message) ? null : e.message; } }]);
// (a vertex shader for it: a position, and a varying at register 1)
const before = () => module(40, [op(17, 1), op(14, 0, 1), op(15, 0, 1, ...str('main'), 20, 21), op(71, 20, 11, 0), op(71, 21, 30, 1), op(19, 2), op(33, 3, 2), op(22, 6, 32), op(23, 8, 6, 4), op(23, 9, 6, 2), op(32, 10, 3, 8), op(32, 11, 3, 9), op(59, 10, 20, 3), op(59, 11, 21, 3), op(43, 6, 12, 0x3F800000), op(44, 8, 13, 12, 12, 12, 12), op(44, 9, 14, 12, 12),
    op(54, 2, 1, 0, 3), op(248, 5), op(62, 20, 13), op(62, 21, 14), op(253), op(56)]);
// (its WGSL, joined to a vertex shader: a pass draws the layer it has, and there is no form for several layers a pass)
cases.push(['geometry-drawn', () => {
  const vs = before(); if (!has) return null;
  const r = rewriteDxil(vs, { stage: 'vertex', entry: 'main', resources: [], workgroup: [0, 0, 0], inputs: [] }, EMPTY, passedOnDxil(geometry(3), osg())), n = read(r.bytes); if (n.no) return n.no;
  const { wgsl, info } = finishDxil(n.wgsl, r.made), one = layered(wgsl, 5); writeFileSync(path.join(dir, 'l.wgsl'), one); try { execFileSync(naga, [path.join(dir, 'l.wgsl')], { stdio: ['ignore', 'ignore', 'pipe'] }); } catch (e) { return String(e.stderr).slice(0, 300); }
  return !info.layer ? 'it is not said to choose a layer' : !/layer = i\.layer\.x;\n  if \(layer >= 3u\)/.test(one) ? 'the layer is not the pass\'s' : !/o\.l2 = vec4<u32>\(layer,/.test(one) ? 'the pixel shader is not told' : layered(wgsl, 5, { layers: 3, slot: 6 }) ? 'a form for several layers a pass' : null;
}]);
// (one that works its positions out: two strips of three vertices, each to a layer. The vertex shader reads its vertices, three for each call, and
// the shader that comes of the two is one naga reads, also with a draw's vertices in it, for the layer a pass has)
cases.push(['geometry-made', () => {
  if (!has) return null;
  const json = (stage) => ({ stage, entry: 'main', resources: [], workgroup: [0, 0, 0], inputs: [] }), g = rewriteDxil(geometry(2, { spoil: 'moved' }), json('geometry'), osg()), m = g.made.makes; if (m.length !== 3 || m.triangles !== 2 || m.calls !== 6 || m.vertices !== 3) return JSON.stringify(m);
  const gn = read(g.bytes); if (gn.no) return gn.no; const r = rewriteDxil(before(), json('vertex'), EMPTY), n = read(r.bytes); if (n.no) return n.no;
  const { wgsl, info } = finishDxil(n.wgsl, r.made, finishDxil(gn.wgsl, g.made)), one = layered(readingVertices(wgsl, info.inputs, '4h').code, 5); writeFileSync(path.join(dir, 'g.wgsl'), one);
  try { execFileSync(naga, [path.join(dir, 'g.wgsl')], { stdio: ['ignore', 'ignore', 'pipe'] }); } catch (e) { return String(e.stderr).slice(0, 300); }
  const calls = (wgsl.match(/^  run\(\);$/gm) ?? []).length, emits = (wgsl.match(/^ +g_emit\(\);$/gm) ?? []).length;
  return calls !== 3 ? `the vertex shader is called ${calls} times` : emits !== 6 ? `${emits} vertices are emitted` : info.primitives?.calls !== 6 ? 'it is not said what is drawn' : !info.layer || !/o\.l2\.x|o\.l2 = vec4<u32>\(g__lead/.test(wgsl) ? 'the layer is not the triangle\'s' : !/g_from_\d\[2\] = to_\d/.test(wgsl) ? 'the third vertex is not given' : null;
}]);
// (a typed buffer a pixel shader writes, bound with a view of 16-bit numbers: it is made again with atomics, for one of 32-bit numbers it is not.
// Unreal Engine's Lumen puts its distance fields into the cells of a grid so)
cases.push(['small-stores', () => {
  if (!has) return null;
  const res = { kind: 'uav', group: 3, binding: 1 }, t = typedParts('pixel', [{ name: 'u1', group: 3, binding: 1, cls: 'u', atomic: false, used: new Set(['store']), res }], 0), info = { resources: [res] };
  const code = [...t.head, ...t.functions, '@fragment fn main(@builtin(position) p: vec4<f32>) { u1_store(u32(p.x), vec4<u32>(u32(p.y), 0u, 0u, 1u)); }'].join('\n'), ok = (text) => { writeFileSync(path.join(dir, 's.wgsl'), text); try { execFileSync(naga, [path.join(dir, 's.wgsl')], { stdio: ['ignore', 'ignore', 'pipe'] }); return null; } catch (e) { return String(e.stderr).slice(0, 300); } };
  const names = smallWritten(info, { u1_view: 57 }); if (names.join() !== 'u1' || smallWritten(info, { u1_view: 42 }).length) return `made again for ${names}`;
  if (typedFault(res, 57, true) || !typedFault(res, 57)) return 'what is refused';
  const made = smallStores(code, info, names); return ok(code) ?? ok(made) ?? (/u1: array<atomic<u32>>/.test(made) && /atomicCompareExchangeWeak/.test(made) ? null : 'its stores are no atomics');
}]);

// (a DXIL library made here: a module's bit code with a function that has one record and the names of its values)
function library(record, names, hash) {
  const bits = [], put = (v, n) => { for (let i = 0; i < n; i++) bits.push(v >>> i & 1); }, align = () => { while (bits.length % 32) bits.push(0); };
  const block = (outer, id, width, inside) => { put(1, outer); put(id, 8); put(width, 4); align(); const at = bits.length; put(0, 32); inside(width); put(0, width); align(); const n = (bits.length - at) / 32 - 1; for (let i = 0; i < 32; i++) bits[at + i] = n >>> i & 1; };
  const say = (width, code, ops) => { put(3, width); put(code, 6); put(ops.length, 6); for (const x of ops) put(x, 6); };
  put(0x42, 8); put(0x43, 8); put(0xC0, 8); put(0xDE, 8);
  block(2, 8, 3, (w) => block(w, 12, 4, (v) => { say(v, 1, record); block(v, 14, 4, (u) => { for (const n of names) say(u, 1, n); }); }));
  const code = new Uint8Array(bits.length / 8); bits.forEach((x, i) => { code[i >> 3] |= x << (i & 7); });
  const b = new Uint8Array(40 + 24 + 8 + 24 + code.length), v = new DataView(b.buffer), tag = (o, t) => b.set(new TextEncoder().encode(t), o);
  tag(0, 'DXBC'); v.setUint32(24, b.length, true); v.setUint32(28, 2, true); v.setUint32(32, 40, true); v.setUint32(36, 64, true);
  tag(40, 'HASH'); v.setUint32(44, 16, true); b.fill(hash, 48, 64); tag(64, 'DXIL'); v.setUint32(68, 24 + code.length, true); tag(80, 'DXIL'); v.setUint32(88, 16, true); v.setUint32(92, code.length, true); b.set(code, 96); return b;
}
const LINES = 'library\t0\nshader\t0\tgen\t0\tgen\ndepth\t1\n', packed = (l, more = '') => pack(LINES.replace('\t0\n', `\t${l.length}\n`) + more, 'raygen\t0\nmiss\nhits', [l]);
const first = library([5, 9], [[1, 2, 3]], 7);
cases.push(['pipeline-back', () => { const b = packed(first), u = unpack(b); return !isPacked(b) ? 'its first bytes are others' : u.libraries.length !== 1 || !first.every((x, i) => u.libraries[0][i] === x) ? 'the library is another' : null; }]);
cases.push(['pipeline-names', () => (packedDigest(packed(first)) !== packedDigest(packed(library([5, 9], [[4, 4], [2, 6, 8, 1, 1, 1, 3]], 8))) ? 'other names of values give another shader' : null)]);
cases.push(['pipeline-code', () => (packedDigest(packed(first)) === packedDigest(packed(library([5, 8], [[1, 2, 3]], 7))) ? 'another instruction gives the same shader' : null)]);
cases.push(['pipeline-roots', () => (packedDigest(packed(first)) !== packedDigest(packed(first, 'local\t77\tgen\n')) ? 'the number of a root signature is in the name' : null)]);

// (the lines a shader gets for its groups where they are folded, run here for every thread of a dispatch of `asked` groups, folded as web/gpu/wide.js says it to the
// GPU: fixtures/d3d12/groups.c runs both there)
const IDS = { group: ['@builtin(workgroup_id) a: vec3<u32>', 'a'], thread: ['@builtin(global_invocation_id) b: vec3<u32>', 'b'], count: ['@builtin(num_workgroups) c: vec3<u32>', 'c'] };
for (const [name, size, asked, ids] of [['thread', [32, 1, 1], [65537, 1, 1], ['thread']], ['square', [4, 4, 1], [131071, 1, 1], ['thread']], ['deep', [2, 2, 2], [70001, 1, 1], ['thread', 'group']], ['group', [1, 2, 1], [199556, 1, 1], ['group']], ['few', [4, 2, 1], [40000, 1, 1], ['group', 'thread']],
  ['neither', [2, 1, 1], [65536, 1, 1], []], ['high', [1, 2, 1], [2, 70000, 1], ['thread', 'group']], ['all', [2, 1, 2], [3, 2, 65537], ['group', 'thread', 'count']], ['plain', [2, 2, 1], [30, 20, 10], ['group', 'thread', 'count']]]) cases.push([`folded-${name}`, () => {
  const code = `@compute @workgroup_size(${size.join(', ')})\nfn main(${ids.map((k) => IDS[k][0]).join(', ')}) {\n    run(${ids.map((k) => IDS[k][1]).join(', ')});\n}\n`, r = forBrowser(code, { stage: 'compute', resources: [] }); if (!r.info.folds || !r.info.resources.some((b) => b.kind === 'asked')) return 'it is not folded';
  if (/num_workgroups/.test(r.code) && !ids.includes('count')) return 'it asks for its groups';
  const body = /\) \{\n([^]*)    run\((.*)\);/.exec(r.code), js = body[1].replace(/(\d+)u\b/g, '$1').replace(/([\w.]+) \/ ([\w.]+)/g, 'Math.floor($1 / $2)').replace(/vec3<u32>\((.*?), ([^,]*?), ([^,]*?)\);/g, '{ x: $1, y: $2, z: $3 };').replace(/= (a|b|c);/g, '= { ...$1 };').replace('_asked.xyz', '{ x: _asked.x, y: _asked.y, z: _asked.z }').replace('return;', 'return null;');
  const main = new Function('a', 'b', 'c', '_w', '_asked', `${js} return [${body[2]}];`), all = asked[0] * asked[1] * asked[2], folds = asked.some((n) => n > 65535), rows = Math.ceil(all / 65535), w = folds ? Math.ceil(all / rows) : 0, n = folds ? [w, rows, 1] : asked, told = { x: asked[0], y: asked[1], z: asked[2], w }, seen = new Uint8Array(all * size[0] * size[1] * size[2]); let ran = 0;
  for (let c = 0; c < n[2] * size[2]; c++) for (let b = 0; b < n[1] * size[1]; b++) for (let a = 0; a < n[0] * size[0]; a++) {
    const g0 = { x: Math.floor(a / size[0]), y: Math.floor(b / size[1]), z: Math.floor(c / size[2]) }, out = main(g0, { x: a, y: b, z: c }, { x: n[0], y: n[1], z: n[2] }, g0, told); if (!out) continue; ran++; const g = out[ids.indexOf('group')], t = out[ids.indexOf('thread')], m = out[ids.indexOf('count')];
    if (g && (g.x >= asked[0] || g.y >= asked[1] || g.z >= asked[2])) return `a group outside: ${g.x} ${g.y} ${g.z}`; if (g && t && (Math.floor(t.x / size[0]) !== g.x || Math.floor(t.y / size[1]) !== g.y || Math.floor(t.z / size[2]) !== g.z)) return 'a thread of another group';
    if (m && (m.x !== asked[0] || m.y !== asked[1] || m.z !== asked[2])) return `it is told of ${m.x} ${m.y} ${m.z} groups`;
    if (t) { if (t.x >= asked[0] * size[0] || t.y >= asked[1] * size[1] || t.z >= asked[2] * size[2]) return `a thread outside: ${t.x} ${t.y} ${t.z}`; if (seen[(t.z * asked[1] * size[1] + t.y) * asked[0] * size[0] + t.x]++) return 'a thread ran twice'; }
  }
  return ran === seen.length ? null : `${ran} threads ran, of ${seen.length}`;
}]);
// (a translation in an image from before 2027, and one of now: both have their 64-bit atomic on the texture of a device that has it)
for (const [name, lines] of [['before', ['fn u0_load(p: vec3<u32>) -> vec4<u64> { return vec4<u64>(atomicLoad(&u0[u0_at(p)]), 0lu, 0lu, 1lu); }', 'fn u0_max(p: vec3<u32>, v: u64) -> u64 { return atomicMax(&u0[u0_at(p)], v); }', 'fn run() {\n    let a = u0_max(vec3<u32>(), 1lu);\n}']],
  ['now', ['fn u0_load(p: vec3<u32>) -> vec2<u32> { let w = atomicLoad(&u0[u0_at(p)]); return vec2<u32>(u32(w), u32(w >> 32u)); }', 'fn u0_max(p: vec3<u32>, v: vec2<u32>) { atomicMax(&u0[u0_at(p)], (u64(v.y) << 32u) | u64(v.x)); }', 'fn run() {\n    u0_max(vec3<u32>(), vec2<u32>(1u, 0u));\n}']]]) cases.push([`texture64-${name}`, () => {
  const code = ['@group(3) @binding(0) var<storage, read_write> u0: array<atomic<u64>>;', 'fn u0_at(p: vec3<u32>) -> u32 { return p.x; }', ...lines, ''].join('\n'), info = { resources: [{ kind: 'uav', group: 3, binding: 0, register: 0, resourceKind: 2, texels: true, wide: true }] };
  const r = texelsOnTexture(code, info, { small: true, large: true }); return /texture_storage_2d<r64uint, atomic>/.test(r.code) && /textureAtomicMax/.test(r.code) && !/atomicLoad|array</.test(r.code) && r.info.resources[0].words64 ? null : `it stays in a buffer: ${r.code}`;
}]);
cases.push(['folded-vulkan', () => { const r = forBrowser('@compute @workgroup_size(1, 1, 1)\nfn main(@builtin(global_invocation_id) a: vec3<u32>) {\n    run(a);\n}\n', { stage: 'compute', spirv: true, resources: [] }); return !/_asked/.test(r.code) && r.info.folds === undefined ? null : 'a Vulkan shader is folded'; }]);
for (const [name, given, want] of [['stay', [500, 600, 405], [500, 600, 405]], ['pixel', [500, 600, 405, 3], [400, 401, 405, 3]], ['pixel-far', [499, 100002], [499, 402]], ['far', [100002, 3], [402, 3]], ['taken', [100002, 402, 200002], [403, 402, 404]], ['both', [500, 100000], [500, 400]]]) cases.push([`places-${name}`, () => {
  const info = { stage: name.startsWith('pixel') ? 'pixel' : 'vertex', resources: given.map((b) => ({ group: 2, binding: b })) }, insts = given.flatMap((b, i) => [[(4 << 16) | 71, i + 1, 34, 2], [(4 << 16) | 71, i + 1, 33, b]]).concat([[(4 << 16) | 71, 9, 34, 1], [(4 << 16) | 71, 9, 33, 402]]);
  smallPlaces({ insts }, info); const got = insts.filter((i) => i[2] === 33 && i[1] < 9).map((i) => i[3]), said = info.resources.map((r) => r.binding);
  return `${got}` === `${want}` && `${said}` === `${want}` ? null : `${got} and ${said}, not ${want}`;
}]);
cases.push(['folded-full', () => { const r = forBrowser(`${Array.from({ length: 12 }, (x, i) => `@group(0) @binding(${i}) var<uniform> cb${i}: array<vec4<u32>, 1>;\n`).join('')}@compute @workgroup_size(1, 1, 1)\nfn main(@builtin(workgroup_id) a: vec3<u32>) {\n    run(a);\n}\n`, { stage: 'compute', resources: [] }); return r.info.folds === false && !/_asked/.test(r.code) ? null : 'a shader with all its uniform buffers has one more'; }]);

let fail = 0;
for (const [name, run] of cases) { let problem; try { problem = run(); } catch (e) { problem = `threw: ${e.message}`; } if (problem) { fail = 1; console.log(`FAIL  ${name}: ${problem}`); } }
rmSync(dir, { recursive: true, force: true });
console.log(`dxil: ${cases.length} cases${has ? `, read by ${naga}` : ': no naga here, so none was read by it'}`);
leave(fail);
