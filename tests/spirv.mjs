// SPDX-License-Identifier: GPL-2.0-or-later
// tests/spirv.mjs: web/gpu/spirv-prep.js's rewrite on small SPIR-V modules written here word by word (no glslang,
// spirv-opt or naga needed), for what it changes in a module's instructions:
//   - pointsize: a write of gl_PointSize goes (WebGPU has none); a write of another member of gl_PerVertex stays,
//     gl_ClipDistance[1] and gl_CullDistance[1] included (an access chain whose last index is the point size's member
//     number is not always the point size's), in gl_PerVertex and in an array of them (gl_out[])
//   - table: a variable that only ever holds one constant array is a table (docs/spec/shaders.md), and in the WGSL a
//     constant of the module; a constant row past its end is the last row, as naga refuses the shader for it (glslang
//     does not write one, so no shader of fixtures/vulkan has it); a variable with another store, an element written, a
//     value that is no constant, or its pointer given away stays. The WGSL here is as naga 30 writes it.
// A case listed in tests/spirv-known.txt (`name reason`) is expected to fail and is said as known; one that passes
// while listed fails the step, so the list is kept to what still differs (docs/plan.md, rule 9).
import { readFileSync } from 'node:fs';
import { rewrite, finish } from '../web/gpu/spirv-prep.js';
import { leave } from '../web/leave.mjs';

const known = new Map(readFileSync(new URL('./spirv-known.txt', import.meta.url), 'utf8').split('\n')
  .filter((l) => l.trim() && !l.startsWith('#')).map((l) => { const [n, ...r] = l.trim().split(/\s+/); return [n, r.join(' ')]; }));

// ---- a module, word by word ----
const op = (code, ...w) => [((w.length + 1) << 16) | code, ...w];
const str = (s) => { const b = new TextEncoder().encode(s), w = new Uint32Array(Math.floor(b.length / 4) + 1); new Uint8Array(w.buffer).set(b); return Array.from(w); };
const module = (bound, insts) => { const w = [0x07230203, 0x10000, 0, bound, 0, ...insts.flat()]; return new Uint8Array(new Uint32Array(w).buffer); };
const parse = (bytes) => { const w = new Uint32Array(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length)), out = []; for (let o = 5; o < w.length; o += w[o] >>> 16) out.push(Array.from(w.subarray(o, o + (w[o] >>> 16)))); return out; };
const OUTPUT = 3, BUILTIN = 11, POSITION = 0, POINTSIZE = 1, CLIP = 3, CULL = 4, STORE = 62, ACCESS_CHAIN = 65;

// A vertex shader that writes gl_PerVertex { Position, PointSize, ClipDistance[2], CullDistance[2] } (ids below 40) and,
// when `arrayed`, the same through an array of 3 of them (gl_out[]: indices one deeper). Each store is named by the
// member it writes: the ids of the access chains, so the test can say which went.
function perVertex(arrayed) {
  const id = { void: 1, fn: 2, float: 3, v4: 4, uint: 5, c2: 6, arr: 7, pv: 8, ptrPv: 9, out: 10, int: 11, i0: 12, i1: 13, i2: 14, i3: 15,
    ptrF: 16, f1: 17, ptrV4: 18, vec: 19, c3: 20, pvArr: 21, ptrPvArr: 22, main: 23, label: 24 };
  const writes = [
    ['position', [0], id.ptrV4, id.vec], ['pointsize', [1], id.ptrF, id.f1],
    ['clip0', [2, 0], id.ptrF, id.f1], ['clip1', [2, 1], id.ptrF, id.f1],
    ['cull0', [3, 0], id.ptrF, id.f1], ['cull1', [3, 1], id.ptrF, id.f1],
  ];
  const idx = [id.i0, id.i1, id.i2, id.i3];
  let next = 40; const chains = {}, body = [];
  for (const [name, path, ptr, value] of writes) {
    const c = next++; chains[name] = c;
    body.push(op(ACCESS_CHAIN, ptr, c, id.out, ...(arrayed ? [id.i1] : []), ...path.map((k) => idx[k])), op(STORE, c, value));
  }
  const insts = [
    op(17, 1), op(17, 32), op(17, 33),   // Capability Shader, ClipDistance, CullDistance
    op(14, 0, 1),                         // MemoryModel Logical GLSL450
    op(15, 0, id.main, ...str('main'), id.out),
    op(72, id.pv, 0, BUILTIN, POSITION), op(72, id.pv, 1, BUILTIN, POINTSIZE), op(72, id.pv, 2, BUILTIN, CLIP), op(72, id.pv, 3, BUILTIN, CULL),
    op(71, id.pv, 2),                     // Block
    op(19, id.void), op(33, id.fn, id.void), op(22, id.float, 32), op(23, id.v4, id.float, 4), op(21, id.uint, 32, 0),
    op(43, id.uint, id.c2, 2), op(28, id.arr, id.float, id.c2), op(30, id.pv, id.v4, id.float, id.arr, id.arr),
    op(43, id.uint, id.c3, 3), op(28, id.pvArr, id.pv, id.c3),
    op(32, id.ptrPv, OUTPUT, id.pv), op(32, id.ptrPvArr, OUTPUT, id.pvArr),
    op(59, arrayed ? id.ptrPvArr : id.ptrPv, id.out, OUTPUT),
    op(21, id.int, 32, 1), op(43, id.int, id.i0, 0), op(43, id.int, id.i1, 1), op(43, id.int, id.i2, 2), op(43, id.int, id.i3, 3),
    op(32, id.ptrF, OUTPUT, id.float), op(32, id.ptrV4, OUTPUT, id.v4),
    op(43, id.float, id.f1, 0x3F800000), op(44, id.v4, id.vec, id.f1, id.f1, id.f1, id.f1),
    op(54, id.void, id.main, 0, id.fn), op(248, id.label), ...body, op(253), op(56),
  ];
  return { bytes: module(next, insts), chains };
}

const cases = [];
for (const arrayed of [false, true]) {
  const name = arrayed ? 'pointsize-gl_out' : 'pointsize-gl_PerVertex';
  cases.push([name, () => {
    const { bytes, chains } = perVertex(arrayed), r = rewrite(bytes);
    const stored = new Set(parse(r.bytes).filter((i) => (i[0] & 0xFFFF) === STORE).map((i) => i[1]));
    const wrong = [];
    for (const [member, c] of Object.entries(chains)) {
      const want = member !== 'pointsize';
      if (stored.has(c) !== want) wrong.push(`${member} ${want ? 'removed' : 'kept'}`);
    }
    if (!r.info.fixes.includes('pointsize')) wrong.push('no "pointsize" among the fixes');
    return wrong.join(', ');
  }]);
}

// A compute shader with a table of 4 floats { 1, 2, 3, 4 } (id 20) and a variable of it (30, of the function, or of the
// module when `private`), read at each row of `rows` (ids), and what `more` puts into the function
const ROW1 = 12, ROW9 = 13, CHANGING = 14, TABLE = 20, OTHER = 21, SPEC = 23, VAR = 30, READS = 40;
function table({ rows, more = [], priv = false, init = false, stores = [TABLE] }) {
  const cls = priv ? 6 : 7, variable = op(59, 8, VAR, cls, ...(init ? [TABLE] : []));
  const insts = [
    op(17, 1), op(14, 0, 1), op(15, 5, 1, ...str('main')), op(16, 1, 17, 1, 1, 1), op(5, VAR, ...str('indexable')),
    op(19, 2), op(33, 3, 2), op(22, 4, 32), op(21, 5, 32, 0), op(43, 5, 6, 4), op(28, 7, 4, 6), op(32, 8, cls, 7), op(32, 9, cls, 4),
    op(43, 5, ROW1, 1), op(43, 5, ROW9, 9), op(43, 4, 15, 0x3F800000), op(43, 4, 16, 0x40000000), op(43, 4, 17, 0x40400000), op(43, 4, 18, 0x40800000),
    op(44, 7, TABLE, 15, 16, 17, 18), op(44, 7, OTHER, 18, 17, 16, 15), op(50, 4, 22, 0x3F800000), op(44, 7, SPEC, 22, 16, 17, 18), op(33, 10, 2, 8), ...(priv ? [variable] : []),
    op(54, 2, 11, 0, 10), op(55, 8, 24), op(248, 25), op(253), op(56),   // a function that takes the variable's pointer
    op(54, 2, 1, 0, 3), op(248, 19), ...(priv ? [] : [variable]), op(128, 5, CHANGING, ROW1, ROW1),
    ...stores.map((v) => op(STORE, VAR, v)), ...rows.flatMap((r, k) => [op(ACCESS_CHAIN, 9, READS + 2 * k, VAR, r), op(61, 4, READS + 2 * k + 1, READS + 2 * k)]), ...more, op(253), op(56),
  ];
  return rewrite(module(READS + 20, insts));
}
const tableOf = (r) => [...r.info.tables.values()].flatMap((t) => t.vars);
const rowsRead = (r) => { const c = new Map(parse(r.bytes).filter((i) => (i[0] & 0xFFFF) === 43).map((i) => [i[2], i[3]])); return parse(r.bytes).filter((i) => (i[0] & 0xFFFF) === ACCESS_CHAIN && i[3] === VAR).map((i) => c.get(i[4]) ?? 'changing').join(' '); };
for (const [name, how] of Object.entries({ 'table-function': {}, 'table-private': { priv: true }, 'table-initializer': { priv: true, init: true, stores: [] }, 'table-stored-twice': { stores: [TABLE, TABLE] } })) cases.push([name, () => {
  const r = table({ ...how, rows: [ROW1, CHANGING, ROW9] }), [v] = tableOf(r);
  if (!v) return 'is no table';
  if (rowsRead(r) !== '1 changing 3') return `rows ${rowsRead(r)}, not 1, a changing one and 3`;
  const value = 'array<f32, 4>(1f, 2f, 3f, 4f)', decl = how.init ? `var<private> ${v}: array<f32, 4> = ${value};\n` : how.priv ? `var<private> ${v}: array<f32, 4>;\n` : '';
  const body = `${how.priv ? '' : `    var ${v}: array<f32, 4>;\n`}${how.init ? '' : `    ${v} = ${value};\n`}    let a = ${v}[1u];\n    let b = ${v}[i];\n`;
  const { wgsl } = finish(`${decl}\n@compute @workgroup_size(1, 1, 1) \nfn main() {\n${body}}\n`, r.info);
  if (wgsl.includes(v) || !/^const (pisco_table_\d+) = array<f32, 4>\(1f, 2f, 3f, 4f\);$/m.test(wgsl) || !/let a = pisco_table_\d+\[1u\];\n    let b = pisco_table_\d+\[i\];/.test(wgsl)) return `the WGSL: ${wgsl}`;
  return '';
}]);
for (const [name, how] of Object.entries({
  'table-not-another-store': { stores: [TABLE, OTHER] }, 'table-not-an-element-written': { more: [op(ACCESS_CHAIN, 9, 58, VAR, CHANGING), op(STORE, 58, 15)] },
  'table-not-of-a-spec-constant': { stores: [SPEC] }, 'table-not-computed': { stores: [], more: [op(80, 7, 58, 15, 16, 17, 18), op(STORE, VAR, 58)] }, 'table-not-a-pointer-given': { more: [op(57, 2, 58, 11, VAR)] },
})) cases.push([name, () => { const r = table({ ...how, rows: [CHANGING, ROW9] }); return tableOf(r).length ? 'is a table' : rowsRead(r).startsWith('changing 9') ? '' : `rows ${rowsRead(r)}`; }]);

let fail = 0, passed = 0, listed = 0;
for (const [name, run] of cases) {
  let problem; try { problem = run(); } catch (e) { problem = `threw: ${e.message}`; }
  if (problem && known.has(name)) { listed++; console.log(`known ${name}: ${problem} (${known.get(name)})`); }
  else if (problem) { fail = 1; console.log(`FAIL  ${name}: ${problem}`); }
  else if (known.has(name)) { fail = 1; console.log(`FAIL  ${name}: passes, but tests/spirv-known.txt lists it`); }
  else passed++;
}
for (const n of known.keys()) if (!cases.some(([c]) => c === n)) { fail = 1; console.log(`FAIL  tests/spirv-known.txt lists ${n}, which is no case`); }
console.log(`spirv: ${cases.length} cases, ${passed} as expected, ${listed} known to differ (tests/spirv-known.txt)`);
leave(fail);
