// SPDX-License-Identifier: GPL-2.0-or-later
// What web/gpu/dxil-prep.js does to a DXIL shader's SPIR-V before naga reads it, on small modules made here (tests/run.sh dxil):
//   - ids-*: one id put in another's place, and constants made anew: the ids of an instruction change and none of its
//     numbers, though they are the same number (NMax is 80 of GLSL.std.450, and 80 was an id: it became a search for a bit)
//   - halves-*: 32 bits as two halves or two 16-bit integers, and back, which WGSL has no bit cast for
//   - count-*: how many threads of a wave said yes, and how many before this one
//   - discard-*: a discard in the middle of a block, and the question whether this is a helper after it
//   - nan-*: the question for a NaN is asked of the bits; memory operands go
//   - pipeline-*: the name of a raytracing pipeline's shader (web/gpu/rays-state.js) is of all a library says but the names of its values
// Each module that comes out is read by naga, where one is installed (NAGA, naga), and the WGSL is checked by it again.
import { writeFileSync, readFileSync, mkdtempSync, rmSync } from 'node:fs'; import { execFileSync } from 'node:child_process'; import { tmpdir } from 'node:os'; import path from 'node:path';
import { rewriteDxil } from '../web/gpu/dxil-prep.js';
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
function shader(body, { stage = 'compute', bound = 200, more = [] } = {}) {
  const head = [op(17, 1), op(17, 9), op(17, 22), op(17, 61), op(17, 64), op(11, T.std, ...str('GLSL.std.450')), op(14, 0, 1), op(15, stage === 'compute' ? 5 : 4, T.main, ...str('main')),
    stage === 'compute' ? op(16, T.main, 17, 1, 1, 1) : op(16, T.main, 7), op(19, T.void), op(33, T.fn, T.void), op(22, T.float, 32), op(22, T.half, 16), op(21, T.uint, 32, 0), op(21, T.short, 16, 0), op(20, T.bool), op(23, T.h2, T.half, 2), op(23, T.s2, T.short, 2), op(23, T.v4, T.uint, 4), op(23, T.f2, T.float, 2),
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

let fail = 0;
for (const [name, run] of cases) { let problem; try { problem = run(); } catch (e) { problem = `threw: ${e.message}`; } if (problem) { fail = 1; console.log(`FAIL  ${name}: ${problem}`); } }
rmSync(dir, { recursive: true, force: true });
console.log(`dxil: ${cases.length} cases${has ? `, read by ${naga}` : ': no naga here, so none was read by it'}`);
leave(fail);
