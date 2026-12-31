// SPDX-License-Identifier: GPL-2.0-or-later
// tests/spirv.mjs: web/gpu/spirv-prep.js's rewrite on small SPIR-V modules written here word by word (no glslang,
// spirv-opt or naga needed), for what it changes in a module's instructions:
//   - extsign: an unsigned minimum of an int gets a bitcast of it (naga takes the function's own sign only); a signed one stays
//   - logical: a logical and or or of two bvec2 is a select (naga refuses it), so is the and an OpIsInf of a vec2 becomes; of
//     two bools it stays
//   - pointsize: a write of gl_PointSize goes (WebGPU has none); a write of another member of gl_PerVertex stays,
//     gl_ClipDistance[1] and gl_CullDistance[1] included (an access chain whose last index is the point size's member
//     number is not always the point size's), in gl_PerVertex and in an array of them (gl_out[])
//   - table: a variable that only ever holds one constant array is a table (docs/spec/shaders.md), and in the WGSL a
//     constant of the module; a constant row past its end is the last row, as naga refuses the shader for it (glslang
//     does not write one, so no shader of fixtures/vulkan has it); a variable with another store, an element written, a
//     value that is no constant, or its pointer given away stays. The WGSL here is as naga 30 writes it.
//   - table-let: 1 / t[0] with a row of 0, sqrt(t[1]) of a negative one and t[2] * t[2] past a float's range, at constant
//     rows, through naga itself (skipped where it is not installed): each read is a `let` of its own, so none of the
//     three is worked out while the shader is made (WGSL refuses the shader then). table-inline: a read that is not one
//     leaves the table a variable.
//   - offset: a struct whose first member is past offset 0 (vkQuake's { vec3 fog_color @64; float fog_density @76 }, which
//     naga starts at 0): the byte each read of a member ends at, through an access chain, OpCompositeExtract and
//     OpCompositeInsert, in the struct itself, inside another and in an array; gaps of 4, 12, 16, 28 and 64 bytes; a
//     struct that starts at 0 left as it is. Worked out on the rewritten module with WGSL's layout, and where naga is
//     installed on the WGSL it writes.
// A case listed in tests/spirv-known.txt (`name reason`) is expected to fail and is said as known; one that passes
// while listed fails the step, so the list is kept to what still differs (docs/plan.md, rule 9).
import { readFileSync, writeFileSync, mkdtempSync, rmSync } from 'node:fs'; import { execFileSync } from 'node:child_process'; import { tmpdir } from 'node:os'; import path from 'node:path';
import { rewrite, finish, parse as parseModule, builder, signs, emit } from '../web/gpu/spirv-prep.js';
import { keepForContinuing } from '../web/gpu/native-wgsl.js';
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

// A compute shader that writes 1 / t[0], sqrt(t[1]) and t[2] * t[2] to a storage buffer, t = { 0, -1, 3e38, 4 } copied
// to a variable of the function before each read, as glslang does
function atMaking() {
  const row = (k) => 12 + k, out = (k) => [op(ACCESS_CHAIN, 26, 60 + k, 25, row(0), row(k)), op(STORE, 60 + k, 50 + k)];
  const read = (chain, k, id) => [op(STORE, VAR, TABLE), op(ACCESS_CHAIN, 9, chain, VAR, row(k)), op(61, 4, id, chain)];
  return rewrite(module(70, [
    op(17, 1), op(11, 27, ...str('GLSL.std.450')), op(14, 0, 1), op(15, 5, 1, ...str('main')), op(16, 1, 17, 1, 1, 1),
    op(71, 22, 6, 4), op(72, 23, 0, 35, 0), op(71, 23, 3), op(71, 25, 34, 0), op(71, 25, 33, 0),   // ArrayStride, Offset, BufferBlock, set 0, binding 0
    op(19, 2), op(33, 3, 2), op(22, 4, 32), op(21, 5, 32, 0), op(43, 5, 6, 4), op(28, 7, 4, 6), op(32, 8, 7, 7), op(32, 9, 7, 4),
    op(43, 5, row(0), 0), op(43, 5, row(1), 1), op(43, 5, row(2), 2), op(43, 4, 15, 0), op(43, 4, 16, 0xBF800000), op(43, 4, 17, 0x7F61B1E6), op(43, 4, 18, 0x40800000), op(43, 4, 28, 0x3F800000),
    op(44, 7, TABLE, 15, 16, 17, 18), op(29, 22, 4), op(30, 23, 22), op(32, 24, 2, 23), op(59, 24, 25, 2), op(32, 26, 2, 4),
    op(54, 2, 1, 0, 3), op(248, 19), op(59, 8, VAR, 7),
    ...read(40, 0, 41), op(136, 4, 50, 28, 41), ...read(42, 1, 43), op(12, 4, 51, 27, 31, 43), ...read(44, 2, 45), ...read(46, 2, 47), op(133, 4, 52, 45, 47),
    ...[0, 1, 2].flatMap(out), op(253), op(56),
  ]));
}
const naga = process.env.NAGA || 'naga'; let hasNaga = true; try { execFileSync(naga, ['--version'], { stdio: 'ignore' }); } catch { hasNaga = false; }
if (!hasNaga) console.log('skip  table-let, and the WGSL of the offset cases: naga is not installed (tools/setup-toolchain.sh naga)');
else cases.push(['table-let', () => {
  const dir = mkdtempSync(path.join(tmpdir(), 'spirv-')), [spv, w, v] = ['a.spv', 'a.wgsl', 'b.wgsl'].map((f) => path.join(dir, f));
  try {
    const r = atMaking(); writeFileSync(spv, r.bytes); execFileSync(naga, [spv, w], { stdio: 'pipe' });
    const { wgsl } = finish(readFileSync(w, 'utf8'), r.info); writeFileSync(v, wgsl); execFileSync(naga, [v], { stdio: 'pipe' });
    const body = wgsl.slice(wgsl.indexOf('fn ')), lets = [...body.matchAll(/^ *let (\w+) = pisco_table_20\[(\d)[iu]\];$/gm)];
    if (lets.map((m) => m[2]).join('') !== '0122' || body.match(/pisco_table_/g).length !== 4) return `the reads are not four lets, of rows 0, 1, 2 and 2: ${wgsl}`;
    const [a, b, c, d] = lets.map((m) => m[1]);
    return [`(1f / ${a})`, `sqrt(${b})`, `(${c} * ${d})`].filter((e) => !body.includes(e)).map((e) => `no ${e} in ${wgsl}`).join();
  } finally { rmSync(dir, { recursive: true, force: true }); }
}]);
for (const [name, line] of Object.entries({ 'table-inline': (v) => `let a = (1f / ${v}[0i]);`, 'table-inline-row': (v) => `let a = ${v}[u32(${v}[0i])];` })) cases.push([name, () => {
  const r = atMaking(), [v] = tableOf(r), text = `fn main() {\n    var ${v}: array<f32, 4>;\n    ${v} = array<f32, 4>(0f, -1f, 3f, 4f);\n    ${line(v)}\n}\n`;
  const { wgsl, json } = finish(`@compute @workgroup_size(1, 1, 1) \n${text}`, r.info);
  return wgsl.includes(text) && json.notes.includes('1 tables left as variables') ? '' : `the WGSL: ${wgsl}`;
}]);

// ---- structs with holes: before the first member, between two, at an array element's end (structHoles) ----
// A shader's push constants are written as a tree: F and V2 to V4 are a float and vectors, { name: [offset, type], ... } a
// struct, [type, count, stride] an array. A read of them is { path, at, load, insert }: the members' names and the
// arrays' indices ('i': one the shader computes, 1), the byte it must end at, how many of its steps the OpAccessChain
// before the OpLoad makes (all, unless said; OpCompositeExtract makes the others) and whether OpCompositeInsert puts a
// constant there between the two.
const F = 1, V2 = 2, V3 = 3, V4 = 4, PUSH = 9, EXTRACT = 81, INSERT = 82, isArray = Array.isArray;
const FOG = { fog_color: [64, V3], fog_density: [76, F] };   // vkQuake's: what is before them only its vertex shaders read
// the fragment shader that writes each read to an output of its own (out_a, out_b, ...), rewritten; and what made each
// read: the ids of its access chain, insert and extract (0: none). `variable`: the push constants' id
function pushed(pc, reads, variable = 5) {
  let next = 1; const id = () => { if (next === variable) next++; return next++; }, types = new Map(), consts = new Map(), T = [], decos = [], names = [], vars = [], body = [], outs = [];
  const [main, none, fn, u32, changing, label] = Array.from({ length: 6 }, id);
  const once = (map, key, make) => { if (!map.has(key)) { const words = make(), r = id(); map.set(key, r); T.push(words(r)); } return map.get(key); };
  const num = (v) => once(consts, v, () => (r) => op(43, u32, r, v));
  const type = (t) => once(types, t, () => {
    if (t === F) return (r) => op(22, r, 32);
    if (!isArray(t) && typeof t === 'number') { const f = type(F); return (r) => op(23, r, f, t); }
    if (isArray(t)) { const e = type(t[0]), n = num(t[1]); return (r) => { decos.push(op(71, r, 6, t[2])); return op(28, r, e, n); }; }
    const m = Object.entries(t).map(([name, [at, u]]) => [name, at, type(u)]);
    return (r) => { m.forEach(([name, at], k) => { names.push(op(6, r, k, ...str(name))); decos.push(op(72, r, k, 35, at)); }); return op(30, r, ...m.map((x) => x[2])); };
  });
  const ptr = (cls, t) => { const e = type(t); return once(types, `${cls} ${e}`, () => (r) => op(32, r, cls, e)); };
  T.push(op(19, none), op(33, fn, none), op(21, u32, 32, 0)); decos.push(op(71, type(pc), 2)); names.push(op(5, variable, ...str('pc')));
  vars.push(op(59, ptr(PUSH, pc), variable, PUSH)); body.push(op(128, u32, changing, num(1), num(0)));
  const made = reads.map(({ path, load = path.length, insert }, k) => {
    const steps = [], at = [pc], my = { chain: 0, insert: 0, extract: 0 };   // (at: the type after each step)
    for (const p of path) { const t = at.at(-1), member = typeof t === 'object' && !isArray(t); steps.push(member ? Object.keys(t).indexOf(p) : p); at.push(member ? t[p][1] : isArray(t) ? t[0] : F); }
    let v = variable;
    if (load) body.push(op(ACCESS_CHAIN, ptr(PUSH, at[load]), v = my.chain = id(), variable, ...steps.slice(0, load).map((s) => (s === 'i' ? changing : num(s)))));
    let value = id(); body.push(op(61, type(at[load]), value, v));
    const rest = steps.slice(load), leaf = type(at.at(-1));
    if (insert) { const c = id(); T.push(op(43, leaf, c, 0x3E800000)); body.push(op(INSERT, type(at[load]), my.insert = id(), c, value, ...rest)); value = my.insert; }
    if (rest.length) { body.push(op(EXTRACT, leaf, my.extract = id(), value, ...rest)); value = my.extract; }
    const o = id(); outs.push(o); vars.push(op(59, ptr(OUTPUT, at.at(-1)), o, OUTPUT)); decos.push(op(71, o, 30, k)); names.push(op(5, o, ...str(`out_${'abcdefgh'[k]}`)));
    body.push(op(STORE, o, value)); return my;
  });
  const insts = [op(17, 1), op(14, 0, 1), op(15, 4, main, ...str('main'), ...outs), op(16, main, 7), ...names, ...decos, ...T, ...vars, op(54, none, main, 0, fn), op(248, label), ...body, op(253), op(56)];
  return { r: rewrite(module(Math.max(next, variable + 1), insts)), made, variable, changing };
}
// WGSL's layout: each member at the first byte its alignment allows, whatever offset the SPIR-V says
const up = (n, a) => Math.ceil(n / a) * a, SCALAR = { size: 4, align: 4 };
const vector = (n) => ({ size: 4 * n, align: n === 2 ? 8 : 16, el: SCALAR, stride: 4 });
const array = (el, n) => { const stride = up(el.size, el.align); return { size: n * stride, align: el.align, el, stride }; };
const struct = (list) => { let end = 0; const members = list.map(([name, t]) => { const at = up(end, t.align); end = at + t.size; return { name, t, at }; }), align = Math.max(...list.map(([, t]) => t.align)); return { size: up(end, align), align, members }; };
const into = (t, k) => (t.members ? [t.members[k].at, t.members[k].t] : [k * t.stride, t.el]);

// the bytes the instructions of each read end at in the rewritten module, its types laid out as WGSL does; and the members
// whose Offset is another byte than that
function bytesOfModule({ r, made, variable, changing }) {
  const insts = parse(r.bytes), by = new Map(), wrong = [], offsets = insts.filter((i) => (i[0] & 0xFFFF) === 72 && i[3] === 35), laid = new Map();
  for (const i of insts) { const c = i[0] & 0xFFFF; if (c >= 19 && c <= 39) by.set(i[1], i); else if ([43, 59, 61, ACCESS_CHAIN, EXTRACT, INSERT].includes(c)) by.set(i[2], i); }
  const type = (t) => {
    if (laid.has(t)) return laid.get(t);
    const i = by.get(t), c = i[0] & 0xFFFF; let l = SCALAR;
    if (c === 23) l = vector(i[3]); else if (c === 28) l = array(type(i[2]), by.get(i[3])[3]);
    else if (c === 30) {
      l = struct(i.slice(2).map((m, k) => [k, type(m)]));
      for (const [, , k, , at] of offsets.filter((d) => d[1] === t)) if (l.members[k].at !== at) wrong.push(`a member is at ${at}, and WGSL lays it at ${l.members[k].at}`);
    }
    laid.set(t, l); return l;
  };
  const walk = (from, t, indices) => indices.reduce(([at, u], k) => { const [d, v] = into(u, k); return [at + d, v]; }, [from, t]);
  const root = type(by.get(by.get(variable)[1])[3]), value = (x) => (x === changing ? 1 : by.get(x)[3]);
  return { wrong, ends: made.map((m) => {
    const loaded = m.chain ? walk(0, root, by.get(m.chain).slice(4).map(value)) : [0, root];
    return [...(m.insert ? [walk(...loaded, by.get(m.insert).slice(5))[0]] : []), m.extract ? walk(...loaded, by.get(m.extract).slice(4))[0] : loaded[0]];
  }) };
}
// the byte each output reads in naga's WGSL (out_a's first), by WGSL's layout of the structs it declares
function bytesOfWgsl(wgsl) {
  const structs = new Map(), names = new Map(), ends = [];
  const type = (s) => { const v = /^vec([234])<[fu]32>$/.exec(s), a = /^array<(.*), (\d+)>$/.exec(s); return v ? vector(+v[1]) : a ? array(type(a[1]), +a[2]) : /^[fu]32$/.test(s) ? SCALAR : structs.get(s); };
  for (const [, name, body] of wgsl.matchAll(/^struct (\w+) \{\n([^}]*)\}/gm)) if (name !== 'FragmentOutput') structs.set(name, struct([...body.matchAll(/^ *(.*), *$/gm)].map(([, m]) => { const [, n, t] = /^(\w+): (.*)$/.exec(m); return [n, type(t)]; })));
  names.set('pc', [0, type(/^var<storage> pc: (\w+);$/m.exec(wgsl)[1])]);
  const place = (e) => {   // `pc.fogs[1u].fog_density`, `_e7.fog_color.x`, or `type_9(_e7.member, ...).fog_density`, a copy of what _e7 has with a member changed
    let [head] = /^\w+/.exec(e), at, t, rest = e.slice(head.length);
    if (rest[0] === '(') { let depth = 0, k = 0; do depth += rest[k] === '(' ? 1 : rest[k] === ')' ? -1 : 0; while (k++, depth); at = names.get(/_e\d+/.exec(rest)[0])[0]; t = structs.get(head); rest = rest.slice(k); }
    else [at, t] = names.get(head);
    for (const [, member, index] of rest.matchAll(/\.(\w+)|\[(\([^)]*\)|\w+)\]/g)) { const [d, v] = into(t, index ? (/^\d/.test(index) ? parseInt(index, 10) : 1) : t.members ? t.members.findIndex((m) => m.name === member) : 'xyzw'.indexOf(member)); at += d; t = v; }
    return [at, t];
  };
  for (const [, name, e] of wgsl.matchAll(/^ *(?:let )?(_e\d+|out_\w) = (.*);$/gm)) if (/\b(pc|_e\d+)\b/.test(e) && !/^out_/.test(e)) { const p = place(e); if (name.startsWith('out_')) ends['abcdefgh'.indexOf(name[4])] = p[0]; else names.set(name, p); }
  return ends;
}
const offsetsOf = (pc, reads, { past0 = true, id } = {}) => () => {
  const all = pushed(pc, reads, id), { wrong, ends } = bytesOfModule(all), said = all.r.info.fixes.some((f) => f.startsWith('structs that start past 0'));
  ends.forEach((e, k) => { if (e.some((at) => at !== reads[k].at)) wrong.push(`${reads[k].path.join('.')} ends at ${e.join(' and ')}, not ${reads[k].at}`); });
  if (said !== past0) wrong.push(said ? 'a struct that starts at 0 was given members' : 'no "structs that start past 0" among the fixes');
  if (hasNaga && !wrong.length) {
    const dir = mkdtempSync(path.join(tmpdir(), 'spirv-')), [spv, w, v] = ['a.spv', 'a.wgsl', 'b.wgsl'].map((f) => path.join(dir, f));
    try {
      writeFileSync(spv, all.r.bytes); execFileSync(naga, [spv, w], { stdio: 'pipe' });
      const { wgsl } = finish(readFileSync(w, 'utf8'), all.r.info); writeFileSync(v, wgsl); execFileSync(naga, [v], { stdio: 'pipe' });
      const got = bytesOfWgsl(wgsl); reads.forEach(({ path: p, at }, k) => { if (got[k] !== at) wrong.push(`in the WGSL ${p.join('.')} is at ${got[k]}, not ${at}`); });
    } finally { rmSync(dir, { recursive: true, force: true }); }
  }
  return wrong.join('; ');
};
const chain = (at, ...path) => ({ path, at }), extract = (load, at, ...path) => ({ path, at, load }), insert = (load, at, ...path) => ({ path, at, load, insert: true });
const INSIDE = { tint: [0, V4], fog: [16, FOG], last: [96, F] }, FOGS = { tint: [0, V4], fogs: [16, [FOG, 3, 80]] };
for (const [name, pc, ...reads] of [
  ['offset-vkquake', FOG, chain(64, 'fog_color'), chain(76, 'fog_density'), chain(68, 'fog_color', 1)],
  ['offset-inside', INSIDE, chain(80, 'fog', 'fog_color'), chain(92, 'fog', 'fog_density'), chain(0, 'tint'), chain(96, 'last')],
  ['offset-inside-another', { fog: [32, FOG], last: [112, F] }, chain(96, 'fog', 'fog_color'), chain(108, 'fog', 'fog_density'), chain(112, 'last')],   // (both start past 0)
  ['offset-array', FOGS, chain(16 + 2 * 80 + 76, 'fogs', 2, 'fog_density'), chain(16 + 80 + 64, 'fogs', 'i', 'fog_color'), chain(0, 'tint')],
  ['offset-extract', FOG, extract(0, 64, 'fog_color'), extract(0, 76, 'fog_density'), extract(0, 72, 'fog_color', 2)],
  ['offset-extract-inside', INSIDE, extract(0, 92, 'fog', 'fog_density'), extract(1, 80, 'fog', 'fog_color'), extract(0, 96, 'last')],
  ['offset-extract-array', FOGS, extract(0, 16 + 2 * 80 + 76, 'fogs', 2, 'fog_density'), extract(2, 16 + 80 + 64, 'fogs', 'i', 'fog_color')],
  ['offset-insert', FOG, insert(0, 76, 'fog_density'), insert(0, 68, 'fog_color', 1)],
  ['offset-insert-inside', INSIDE, insert(0, 92, 'fog', 'fog_density'), insert(1, 92, 'fog', 'fog_density'), insert(0, 96, 'last')],
  ['offset-insert-array', FOGS, insert(0, 16 + 80 + 76, 'fogs', 1, 'fog_density'), insert(2, 16 + 2 * 80 + 76, 'fogs', 2, 'fog_density')],
  ...[[4, F, 8, F], [12, F, 16, V4], [16, V4, 32, F], [28, F, 32, V2], [64, V4, 80, F]].map(([a, t, b, u]) => [`offset-gap-${a}`, { a: [a, t], b: [b, u] }, chain(a, 'a'), chain(b, 'b'), extract(0, a, 'a'), extract(0, b, 'b'), insert(0, t === F ? a : b, t === F ? 'a' : 'b')]),
]) cases.push([name, offsetsOf(pc, reads)]);
// (an id that is also a number of an instruction without one: 32 is OpTypeFloat's bits)
cases.push(['offset-id-32', offsetsOf(FOG, [chain(64, 'fog_color'), extract(0, 76, 'fog_density')], { id: 32 })]);
for (const [name, pc, ...reads] of [
  ['offset-0', { tint: [0, V4], fog_color: [16, V3], fog_density: [28, F] }, chain(0, 'tint'), chain(16, 'fog_color'), extract(0, 28, 'fog_density'), insert(0, 28, 'fog_density')],
  ['offset-hole', { a: [0, F], ...FOG }, chain(0, 'a'), chain(64, 'fog_color'), chain(76, 'fog_density')],
  ['offset-hole-vkquake', { mvp: [0, [V4, 4, 16]], instance_base: [84, F] }, chain(48, 'mvp', 3), chain(84, 'instance_base'), extract(0, 84, 'instance_base'), insert(0, 84, 'instance_base')],
  ['offset-hole-small', { a: [0, F], b: [12, F], c: [32, V2], d: [44, F] }, chain(0, 'a'), chain(12, 'b'), chain(36, 'c', 1), extract(0, 44, 'd')],
  ['offset-hole-inside', { fogs: [0, [{ a: [0, V4], b: [40, F] }, 3, 64]], last: [208, F] }, chain(2 * 64 + 40, 'fogs', 2, 'b'), extract(2, 64 + 40, 'fogs', 'i', 'b'), insert(0, 208, 'last')],
  ['offset-stride-odd', { rows: [0, [{ a: [0, F] }, 3, 36]], last: [108, F] }, chain(72, 'rows', 2, 'a'), chain(108, 'last')],
  ['offset-stride-scalar', { rows: [0, [F, 3, 16]], last: [48, F] }, chain(32, 'rows', 2), chain(48, 'last')],
  ['offset-stride', { rows: [0, [{ a: [0, F] }, 3, 16]], last: [48, F] }, chain(32, 'rows', 2, 'a'), chain(48, 'last')],
]) cases.push([name, offsetsOf(pc, reads, { past0: false })]);

// signed-*: a signed operation on unsigned types, as dxil-spirv writes them all: naga goes by the type (int(-9.5) was 0), so what
// goes in and what comes out is of the signed type and cast; a float stays as it is. signed-types: with the signed types nothing changes
const SIGNED = { 'float-to-int': [110, 7, [10]], 'int-to-float': [111, 3, [11]], 'negate': [126, 7, [11]], 'extract': [202, 7, [11, 12, 12]], 'abs': [12, 7, [1, 5, 11]], 'sign': [12, 7, [1, 7, 11]], 'min': [12, 7, [1, 39, 11, 12]], 'max': [12, 7, [1, 42, 11, 12]], 'clamp': [12, 7, [1, 45, 11, 12, 12]], 'msb': [12, 7, [1, 74, 11]], 'shift': [195, 7, [11, 12]] };
const signedOnly = (bytes) => { const m = parseModule(bytes); return signs(m, builder(m)) ? { bytes: emit(m) } : null; };
const signedOf = (name, sign) => () => {
  const [code, type, args] = SIGNED[name], ops = [op(17, 1), op(11, 1, ...str('GLSL.std.450')), op(14, 0, 1), op(15, 5, 30, ...str('main')), op(16, 30, 17, 1, 1, 1), op(19, 4), op(33, 5, 4), op(22, 3, 32), op(21, 7, 32, sign), op(43, 3, 10, 0xC1180000), op(43, 7, 11, 0xFFFFFFFF), op(43, 7, 12, 3),
    op(54, 4, 30, 0, 5), op(248, 31), op(code, type, 40, ...args), op(253), op(56)];
  const r = signedOnly(module(41, ops)); if (sign) return r ? 'changed, with the signed types' : null; if (!r) return 'not changed';
  const l = parse(r.bytes), of = (i) => i[0] & 0xFFFF, ints = new Set(l.filter((i) => of(i) === 21 && i[3] === 1).map((i) => i[1])), cast = new Map(l.filter((i) => of(i) === 124).map((i) => [i[2], i]));
  const done = l.find((i) => of(i) === code && (code !== 12 || i[4] === args[1])), out = [...cast.values()].find((i) => i[3] === done[2]), given = code === 12 ? done.slice(5) : code === 202 || code === 195 ? [done[3]] : done.slice(3), was = code === 12 ? args.slice(2) : args;
  if (type === 7 && !(ints.has(done[1]) && out?.[2] === 40 && out[1] === 7)) return 'its result is not the signed one, cast';
  for (let k = 0; k < given.length; k++) if (was[k] !== 10 && !(ints.has(cast.get(given[k])?.[1]) && cast.get(given[k])[3] === was[k])) return `operand ${k} is not cast`;
  return type === 3 && (out || done[2] !== 40) ? 'a float result is cast' : null;
};
for (const name of Object.keys(SIGNED)) cases.push([`signed-${name}`, signedOf(name, 0)]);
// signed-chain: the result of one goes into the next: that is cast too (it was taken for signed, as the first one's had just become)
cases.push(['signed-chain', () => {
  const r = signedOnly(module(43, [op(17, 1), op(11, 1, ...str('GLSL.std.450')), op(14, 0, 1), op(15, 5, 30, ...str('main')), op(16, 30, 17, 1, 1, 1), op(19, 4), op(33, 5, 4), op(21, 7, 32, 0), op(43, 7, 11, 0xFFFFFFFF), op(43, 7, 12, 3),
    op(54, 4, 30, 0, 5), op(248, 31), op(12, 7, 40, 1, 42, 11, 12), op(12, 7, 41, 1, 39, 40, 12), op(253), op(56)]));
  const l = parse(r.bytes), of = (i) => i[0] & 0xFFFF, type = new Map(l.filter((i) => [12, 124, 43].includes(of(i))).map((i) => [i[2], i[1]])), signed = l.find((i) => of(i) === 21 && i[3] === 1)[1];
  return l.filter((i) => of(i) === 12).some((i) => i.slice(5).some((x) => type.get(x) !== signed)) ? 'an operand is not of the signed type' : null;
}]);
// shift-unsigned: the other way round, OpShiftRightLogical of an int is one of its bits (naga goes by the type there too)
cases.push(['shift-unsigned', () => {
  const b = module(41, [op(17, 1), op(14, 0, 1), op(15, 5, 30, ...str('main')), op(16, 30, 17, 1, 1, 1), op(19, 4), op(33, 5, 4), op(21, 7, 32, 1), op(43, 7, 11, 0xFFFFFFFF), op(43, 7, 12, 3), op(54, 4, 30, 0, 5), op(248, 31), op(194, 7, 40, 11, 12), op(253), op(56)]);
  const r = signedOnly(b); if (!r) return 'not changed'; const l = parse(r.bytes), of = (i) => i[0] & 0xFFFF, uint = l.find((i) => of(i) === 21 && i[3] === 0)?.[1], s = l.find((i) => of(i) === 194), casts = l.filter((i) => of(i) === 124);
  return s[1] !== uint ? 'the shift is not of the unsigned type' : !casts.some((i) => i[2] === s[3] && i[1] === uint && i[3] === 11) ? 'what it moves is not cast' : !casts.some((i) => i[2] === 40 && i[1] === 7 && i[3] === s[2]) ? 'what comes out is not cast back' : null;
}]);
cases.push(['signed-types', () => Object.keys(SIGNED).map((n) => signedOf(n, 1)()).find((x) => x) ?? null]);

// continuing-*: what a loop's `continuing` names of its body is kept in a variable for the native host's DirectX 12 (native-wgsl.js):
// of the loop it is in only, and nothing else changes
const LOOPS = { 'counter': ['loop { let _e1 = i; let _e2 = _e1 + 1u; continue; continuing { i = _e2; break if (_e2 == 4u); } }', 'loop { let _e1 = i; let _e2 = _e1 + 1u; var pisco_kept_0 = _e2; continue; continuing { i = pisco_kept_0; break if (pisco_kept_0 == 4u); } }'],
  'nested': ['let _e0 = n; loop { let _e1 = i; loop { let _e2 = j + _e0; continuing { j = _e2 + _e1; } } if (_e1 > 3u) { let _e3 = 1u; break; } continuing { i = _e1 + v._e3; } }', 'let _e0 = n; loop { let _e1 = i; var pisco_kept_1 = _e1; loop { let _e2 = j + _e0; var pisco_kept_0 = _e2; continuing { j = pisco_kept_0 + _e1; } } if (_e1 > 3u) { let _e3 = 1u; break; } continuing { i = pisco_kept_1 + v._e3; } }'],
  'none': ['loop { if (i > 3u) { break; } continuing { i = i + 1u; } }', null] };
for (const [name, [code, want]] of Object.entries(LOOPS)) cases.push([`continuing-${name}`, () => { const got = keepForContinuing(code); return got === (want ?? code) ? null : got; }]);

// OpExtInst UMin %int (its operands' sign set aside, as SPIR-V has it) of an int and a uint; and SMin %int of two ints, left alone
cases.push(['extsign', () => {
  const b = module(20, [op(17, 1), op(11, 1, ...str('GLSL.std.450')), op(14, 0, 1), op(15, 5, 2, ...str('main')), op(16, 2, 17, 1, 1, 1),
    op(19, 3), op(33, 4, 3), op(21, 5, 32, 0), op(21, 6, 32, 1), op(43, 5, 7, 9), op(43, 6, 8, 4),
    op(54, 3, 2, 0, 4), op(248, 9), op(12, 6, 10, 1, 39, 8, 8), op(12, 5, 11, 1, 38, 7, 8), op(253), op(56)]);
  const r = rewrite(b, { stage: 'cs' }), out = parse(r.bytes), casts = out.filter((i) => (i[0] & 0xffff) === 124), min = out.filter((i) => (i[0] & 0xffff) === 12);
  if (casts.length !== 1 || casts[0][1] !== 5 || casts[0][3] !== 8) return `${casts.length} bitcasts, not one of the int to uint`;
  if (min[1][5] !== 7 || min[1][6] !== casts[0][2]) return 'the unsigned minimum does not take the cast operand';
  return min[0][5] === 8 && min[0][6] === 8 ? '' : 'the minimum of two ints changed';
}]);

// OpLogicalAnd and OpLogicalOr of two bvec2 and of two bools, and OpIsInf of a vec2
cases.push(['logical', () => {
  const b = module(40, [op(17, 1), op(14, 0, 1), op(15, 5, 2, ...str('main')), op(16, 2, 17, 1, 1, 1),
    op(19, 3), op(33, 4, 3), op(20, 5), op(23, 6, 5, 2), op(22, 7, 32), op(23, 8, 7, 2), op(41, 5, 9), op(42, 5, 10), op(44, 6, 11, 9, 10), op(44, 6, 12, 9, 9), op(43, 7, 13, 0), op(44, 8, 14, 13, 13),
    op(54, 3, 2, 0, 4), op(248, 15), op(167, 6, 20, 11, 12), op(166, 6, 21, 11, 12), op(167, 5, 22, 9, 10), op(166, 5, 23, 9, 10), op(157, 6, 24, 14), op(253), op(56)]);
  const out = parse(rewrite(b, { stage: 'cs' }).bytes), by = (id) => out.find((i) => [166, 167, 169].includes(i[0] & 0xffff) && i[2] === id)?.map((w, k) => (k ? w : w & 0xffff)).join(' ');
  const want = { 20: '169 6 20 11 12 11', 21: '169 6 21 11 11 12', 22: '167 5 22 9 10', 23: '166 5 23 9 10' };
  for (const [id, w] of Object.entries(want)) if (by(+id) !== w) return `%${id} is ${by(+id)}, not ${w}`;
  return by(24)?.startsWith('169 6 24 ') ? '' : `the and of an OpIsInf of a vec2 is ${by(24)}`;
}]);

// the check of where a derivative is taken: off for a pixel shader that takes one, after its `enable`; not for another
cases.push(['derivative', () => {
  const info = (stage) => ({ entries: [{ name: 'main', stage, uses: [] }], inputs: [], resources: new Map(), specs: [], fixes: [] }), off = 'diagnostic(off, derivative_uniformity);\n';
  const of = (body, stage = 'pixel') => { const r = finish(`enable f16;\n\n@${stage === 'pixel' ? 'fragment' : 'compute @workgroup_size(1)'} \nfn main() {\n${body}\n}\n`, info(stage)); return r.wgsl; };
  for (const c of ['let a = textureSample(t, s, u);', 'let a = dpdxCoarse(u);', 'let a = fwidth(u);']) if (!of(c).startsWith(`enable f16;\n\n${off}@fragment`)) return `${c}: ${of(c).slice(0, 60)}`;
  for (const c of ['let a = textureSampleLevel(t, s, u, 0f);', 'let a = textureSampleCompareLevel(t, s, u, 0f);']) if (of(c).includes(off)) return `${c}: off without need`;
  return of('let a = 1;', 'compute').includes(off) ? 'off in a compute shader' : '';
}]);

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
