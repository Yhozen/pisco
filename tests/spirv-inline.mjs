// SPDX-License-Identifier: GPL-2.0-or-later
// tests/spirv-inline.mjs: web/gpu/spirv-inline.js, functions that are given a variable (a ray query) put in place of their calls.
// A module written here word by word is run by a small interpreter as it is, and again with the functions in place: what it stores
// must be the same. Its ids are chosen to be numbers that also stand in it as numbers (a member's index, a mask). Then what is
// refused; and, where naga is, a shader as wgpu writes it, whose WGSL must be valid.
import assert from 'node:assert/strict'; import { execFileSync } from 'node:child_process'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { inlineGiven } from '../web/gpu/spirv-inline.js';
import { rewrite, finish } from '../web/gpu/spirv-prep.js';

const str = (s) => { const b = new TextEncoder().encode(s), w = new Uint32Array(Math.floor(b.length / 4) + 1); new Uint8Array(w.buffer).set(b); return Array.from(w); };
const op = (code, ...w) => [((w.length + 1) << 16) | code, ...w], opOf = (i) => i[0] & 0xFFFF, FN = 7;
// types: 90 void, 91 bool, 92 uint, 93 uvec2, 94 struct { uint } (the query), 95 to it, 96 to a uint; functions' types: 80 to 83
const TYPES = [op(19, 90), op(20, 91), op(21, 92, 32, 0), op(23, 93, 92, 2), op(30, 94, 92), op(32, 95, FN, 94), op(32, 96, FN, 92), op(33, 80, 90), op(33, 81, 92, 95, 96, 92), op(43, 92, 70, 0), op(43, 92, 71, 1), op(43, 92, 72, 3), op(43, 92, 73, 5), op(43, 92, 74, 20)];
// uint add(query q, uint *seen, uint n) { uint t = 5; pair = (n, n + 1); x = pair[1]; seen++; if (x < 20) { t += x; y = x + t } r = (else x, then y) + t; q.member += r; return r; }
const ADD = [op(54, 92, 60, 0, 81), op(55, 95, 0x51), op(55, 96, 0x52), op(55, 92, 0x53), op(248, 2), op(59, 96, 3, FN, 73),
  op(128, 92, 4, 0x53, 71), op(80, 93, 1, 0x53, 4), op(81, 92, 5, 1, 1), op(61, 92, 6, 0x52), op(128, 92, 7, 6, 71), op(62, 0x52, 7), op(176, 91, 8, 5, 74), op(247, 10, 0), op(250, 8, 9, 10),
  op(248, 9), op(61, 92, 11, 3, 2, 4), op(128, 92, 12, 11, 5), op(62, 3, 12), op(128, 92, 13, 5, 12), op(249, 10),
  op(248, 10), op(245, 92, 14, 5, 2, 13, 9), op(61, 92, 15, 3), op(128, 92, 16, 14, 15), op(65, 96, 17, 0x51, 70), op(61, 92, 18, 17), op(128, 92, 19, 18, 16), op(62, 17, 19), op(254, 16), op(56)];
// uint twice(q, seen, n) { return add(q, seen, add(q, seen, n)); }
const TWICE = [op(54, 92, 61, 0, 81), op(55, 95, 0x54), op(55, 96, 0x55), op(55, 92, 0x56), op(248, 20), op(57, 92, 21, 60, 0x54, 0x55, 0x56), op(57, 92, 22, 60, 0x54, 0x55, 21), op(254, 22), op(56)];
// main: for (i = 0, sum = 0; i < 3; i++, sum += b) { a = twice(q, seen, i); b = add(q, seen, a); } (b in the part that goes back to the head)
const MAIN = [op(54, 90, 62, 0, 80), op(248, 30), op(59, 95, 31, FN), op(59, 96, 32, FN, 70), op(59, 96, 33, FN), op(65, 96, 34, 31, 70), op(62, 34, 70), op(249, 35),
  op(248, 35), op(245, 92, 36, 70, 30, 43, 40), op(245, 92, 37, 70, 30, 44, 40), op(246, 45, 40, 0), op(249, 38),
  op(248, 38), op(176, 91, 39, 36, 72), op(250, 39, 41, 45), op(248, 41), op(57, 92, 42, 61, 31, 32, 36), op(249, 40),
  op(248, 40), op(57, 92, 46, 60, 31, 32, 42), op(128, 92, 43, 36, 71), op(128, 92, 44, 37, 46), op(249, 35), op(248, 45), op(62, 33, 37), op(253), op(56)];
const NAMES = [op(5, 60, 0x646461), op(5, 0x51, 0x71), op(71, 16, 0), op(5, 62, 0x6e69616d)];
const make = (...functions) => { const m = { header: [0, 0, 0, 0x60, 0], insts: structuredClone([...NAMES, ...TYPES, ...functions.flat()]) }; return { m, B: { id: () => m.header[3]++ } }; };
const given = (t) => t === 95;

function run(m) {
  const fns = new Map(); let f = null; for (const i of m.insts) { if (opOf(i) === 54) fns.set(i[2], f = []); f?.push(i); if (opOf(i) === 56) f = null; }
  const consts = new Map(m.insts.filter((i) => opOf(i) === 43).map((i) => [i[2], i[3]])); let steps = 0, seen = null;
  const call = (id, args) => {
    const l = fns.get(id), v = new Map(consts), get = (x) => { assert(v.has(x), `id ${x} is used before it has a value`); return v.get(x); }; let n = 0, at = l.findIndex((i) => opOf(i) === 248), block = 0, from = 0;
    for (const i of l) if (opOf(i) === 55) v.set(i[2], args[n++]);
    const jump = (to) => { from = block; at = l.findIndex((i) => opOf(i) === 248 && i[1] === to); assert(at >= 0, `no block ${to}`); };
    for (;;) {
      assert(++steps < 5000, 'it does not end'); const i = l[at++], o = opOf(i);
      if (o === 248) block = i[1]; else if (o === 59) { assert.equal(i.length > 5, false); v.set(i[2], { v: i[1] === 95 ? [undefined] : i[4] === undefined ? undefined : get(i[4]) }); }
      else if (o === 61) { const p = get(i[3]); v.set(i[2], p.of ? p.of.v[p.k] : p.v); } else if (o === 62) { const p = get(i[1]); if (p.of) p.of.v[p.k] = get(i[2]); else p.v = get(i[2]); }
      else if (o === 65) v.set(i[2], { of: get(i[3]), k: get(i[4]) }); else if (o === 80) v.set(i[2], i.slice(3).map(get)); else if (o === 81) v.set(i[2], get(i[3])[i[4]]); else if (o === 83) v.set(i[2], get(i[3]));
      else if (o === 128) v.set(i[2], get(i[3]) + get(i[4]) >>> 0); else if (o === 176) v.set(i[2], get(i[3]) < get(i[4]));
      else if (o === 245) { let k = 3; while (k < i.length && i[k + 1] !== from) k += 2; assert(k < i.length, `a value of block ${i[2]} that names no way in from ${from}`); v.set(i[2], get(i[k])); }
      else if (o === 246 || o === 247) { /* (where it meets again) */ } else if (o === 249) jump(i[1]); else if (o === 250) jump(get(i[1]) ? i[2] : i[3]);
      else if (o === 57) v.set(i[2], call(i[3], i.slice(4).map(get))); else if (o === 254) return get(i[1]); else if (o === 253) { seen = [v.get(31).v[0], v.get(32).v, v.get(33).v]; return undefined; } else assert.fail(`op ${o}`);
    }
  };
  call(62, []); return seen;
}
const was = make(ADD, TWICE, MAIN), want = run(was.m); assert.equal(want[1], 9, 'three calls of add a round'); assert(want.every((x) => x > 0));
for (const order of [[ADD, TWICE, MAIN], [MAIN, TWICE, ADD], [TWICE, MAIN, ADD]]) {
  const { m, B } = make(...order), n = inlineGiven(m, B, given); assert.equal(n, 4, 'two in twice; twice and add in main');
  assert.deepEqual(run(m), want); assert.equal(m.insts.filter((i) => opOf(i) === 54).length, 1); assert(!m.insts.some((i) => opOf(i) === 57));
  assert.deepEqual(m.insts.filter((i) => opOf(i) === 5 || opOf(i) === 71), [NAMES[3]], 'what is said of ids that are gone');
  const ids = m.insts.filter((i) => ![5, 71, 62, 56, 246, 247, 249, 250, 253].includes(opOf(i))).map((i) => (opOf(i) === 248 || (opOf(i) >= 19 && opOf(i) <= 33) ? i[1] : i[2])); assert.equal(new Set(ids).size, ids.length, 'each id once'); assert(Math.max(...ids) < m.header[3]);
  const main = m.insts.slice(m.insts.findIndex((i) => opOf(i) === 54)), last = main.findLastIndex((i) => opOf(i) === 59); assert(main.slice(2, last + 1).every((i) => opOf(i) === 59), 'variables first');
}
{ // nothing to do: nothing changed
  const { m, B } = make(ADD, TWICE, MAIN), before = structuredClone(m); assert.equal(inlineGiven(m, B, () => false), 0); assert.deepEqual(m, before);
}
{ // what is refused, and not guessed
  const early = [...ADD.slice(0, 13), op(247, 10, 0), op(250, 8, 9, 10), op(248, 9), op(254, 5), op(248, 10), op(254, 6), op(56)], a = make(early, TWICE, MAIN); assert.throws(() => inlineGiven(a.m, a.B, given), /returns in the middle/);
  const head = MAIN.map((i) => (opOf(i) === 246 ? [op(57, 92, 47, 60, 31, 32, 36), i] : [i])).flat(), b = make(ADD, TWICE, head); assert.throws(() => inlineGiven(b.m, b.B, given), /where a loop begins/);
}
let through = 'no naga: a shader of wgpu\'s was not tried';
const naga = process.env.NAGA || 'naga'; let has = true; try { execFileSync(naga, ['--version'], { stdio: 'ignore' }); } catch { has = false; }
if (has) {
  const d = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-inline-')), at = (n) => path.join(d, n);
  try {
    // (a loop that asks a texel of each triangle met, as the shadows of leaves do; two structures, two functions)
    fs.writeFileSync(at('a.wgsl'), `enable wgpu_ray_query;
@group(0) @binding(0) var<storage, read_write> out: array<vec4f>; @group(0) @binding(1) var near: acceleration_structure; @group(0) @binding(2) var far: acceleration_structure;
fn holes(o: vec3f) -> bool { var q: ray_query; rayQueryInitialize(&q, near, RayDesc(RAY_FLAG_TERMINATE_ON_FIRST_HIT, 0xffu, 0.0, 9.0, o, vec3f(0.0, 1.0, 0.0)));
  while rayQueryProceed(&q) { let c = rayQueryGetCandidateIntersection(&q); if out[c.instance_custom_data + c.primitive_index].x > c.barycentrics.y { rayQueryConfirmIntersection(&q); } }
  return rayQueryGetCommittedIntersection(&q).kind != RAY_QUERY_INTERSECTION_NONE; }
fn solid(o: vec3f) -> f32 { var q: ray_query; rayQueryInitialize(&q, far, RayDesc(RAY_FLAG_NONE, 1u, 0.1, 5.0, o, vec3f(1.0, 0.0, 0.0))); while rayQueryProceed(&q) {} return rayQueryGetCommittedIntersection(&q).t; }
@compute @workgroup_size(1) fn main(@builtin(global_invocation_id) id: vec3u) { let o = vec3f(id); out[id.x] = vec4f(select(0.0, 1.0, holes(o)), solid(o), solid(o.zyx), 0.0); }`);
    execFileSync(naga, [at('a.wgsl'), at('a.spv')], { stdio: 'pipe' }); const r = rewrite(new Uint8Array(fs.readFileSync(at('a.spv')))); fs.writeFileSync(at('b.spv'), r.bytes);
    execFileSync(naga, [at('b.spv'), at('b.wgsl')], { stdio: 'pipe' }); const wgsl = finish(fs.readFileSync(at('b.wgsl'), 'utf8'), r.info).wgsl; fs.writeFileSync(at('c.wgsl'), wgsl);
    execFileSync(naga, [at('c.wgsl')], { stdio: 'pipe' }); const count = (s) => wgsl.split(s).length - 1;
    assert.deepEqual([count(': ray_query;'), count('rayQueryInitialize('), count('rayQueryProceed('), count('rayQueryConfirmIntersection(')], [2, 2, 2, 1]); assert(!/ptr<function, ray_query>/.test(wgsl));
    // (a module that says it traces and does not: as wgpu makes a vertex shader of a file whose fragment shader does)
    const insts = [op(17, 1), op(17, 4472), op(10, ...str('SPV_KHR_ray_query')), op(14, 0, 1), op(15, 5, 4, ...str('main')), op(16, 4, 17, 1, 1, 1), op(19, 2), op(33, 3, 2), op(54, 2, 4, 0, 3), op(248, 5), op(253), op(56)];
    const none = rewrite(new Uint8Array(new Uint32Array([0x07230203, 0x10400, 0, 6, 0, ...insts.flat()]).buffer)); assert.equal(none.info.rays, null); fs.writeFileSync(at('n.spv'), none.bytes); execFileSync(naga, [at('n.spv')], { stdio: 'pipe' });
    through = 'a shader as wgpu writes it, through naga, valid';
  } catch (e) { console.log(String(e.stderr ?? '').slice(0, 600)); throw e; } finally { fs.rmSync(d, { recursive: true, force: true }); }
}
console.log(`functions given a ray query, in place of their calls: the same result in three orders, nested, in a loop, a variable's first value each time; two refused; ${through}`);
