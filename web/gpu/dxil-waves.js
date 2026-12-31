// SPDX-License-Identifier: GPL-2.0-or-later
// What naga does not read of the operations across a wave of threads, in others it reads (dxil-prep.js calls these):
//   - the first thread of a wave (WaveIsFirstLane): the one with none before it;
//   - a thread's number in its wave (WaveGetLaneIndex) in a group of more than one dimension, where naga has no such number: how
//     many are before it, counted when the shader begins and all of them are there;
//   - a sample without a level in a compute shader (shader model 6.6): the four threads one after another whose places it is
//     worked out from are a quad of the wave, and the sample gets the differences between them.
import { opOf, ins } from './spirv-prep.js';
import { eachInFunctions } from './dxil-prep.js';

const OP = { Extension: 10, EntryPoint: 15, ExecutionMode: 16, Capability: 17, TypeBool: 20, TypeInt: 21, TypeFloat: 22, TypeVector: 23, TypeImage: 25, TypeSampledImage: 27, TypePointer: 32, Function: 54, Variable: 59, Store: 62, Decorate: 71, Label: 248 };
const SUBGROUP = 3, PRIVATE = 6, BUILTIN = 11, LANE = 41, EXCLUSIVE = 2, IADD = 349, QUAD = 365;
const text = (i) => new TextDecoder().decode(new Uint8Array(new Uint32Array(i.slice(1)).buffer)).split('\0')[0];

export function waves(m, B) {
  const u32 = () => B.type(OP.TypeInt, 32, 0), three = () => B.constant(u32(), SUBGROUP), one = () => B.constant(u32(), 1), before = (out, r = B.id()) => { out.push(ins(IADD, u32(), r, three(), EXCLUSIVE, one())); return r; };
  if (m.insts.some((i) => opOf(i) === 333)) { const zero = B.constant(u32(), 0); three(); one(); eachInFunctions(m, (i, out) => { if (opOf(i) !== 333) out.push(i); else out.push(ins(170, i[1], i[2], before(out), zero)); }); }
  const mode = m.insts.find((i) => opOf(i) === OP.ExecutionMode && i[2] === 17), lane = m.insts.find((i) => opOf(i) === OP.Decorate && i[2] === BUILTIN && i[3] === LANE)?.[1], v = lane && m.insts.find((i) => opOf(i) === OP.Variable && i[2] === lane);
  if (v && mode && [mode[3], mode[4], mode[5]].filter((n) => n > 1).length > 1) {
    v[1] = B.type(OP.TypePointer, PRIVATE, u32()); v[3] = PRIVATE; v.length = 4; three(); one();
    m.insts = m.insts.filter((i) => !(opOf(i) === OP.Decorate && i[1] === lane)); const entry = m.insts.find((i) => opOf(i) === OP.EntryPoint);
    for (let k = entry.length - 1; k > 3; k--) if (entry[k] === lane) entry.splice(k, 1);
    let own = false, done = false; const wait = [];
    eachInFunctions(m, (i, out) => {
      const op = opOf(i); if (op === OP.Function) own = i[2] === entry[2];
      if (own && !done && wait.length && op !== OP.Variable) { done = true; const r = before(out); out.push(ins(OP.Store, lane, r)); }
      if (own && op === OP.Label) wait.push(1); out.push(i);
    });
  }
  linear(m, B);
}

function linear(m, B) {
  const has = (i) => (opOf(i) === OP.Capability && (i[1] === 5350 || i[1] === 5288)) || (opOf(i) === OP.Extension && /compute_shader_derivatives/.test(text(i))) || (opOf(i) === OP.ExecutionMode && (i[2] === 5290 || i[2] === 5289));
  if (!m.insts.some(has)) return;
  if (m.insts.some((i) => opOf(i) === OP.ExecutionMode && i[2] === 5289)) throw new Error('derivatives of a compute shader in quads of two by two threads');
  m.insts = m.insts.filter((i) => !has(i));
  if (!m.insts.some((i) => opOf(i) === OP.Capability && i[1] === 68)) m.insts.splice(1, 0, ins(OP.Capability, 68));   // (GroupNonUniformQuad)
  if (!m.insts.some((i) => opOf(i) === OP.Capability && i[1] === 61)) m.insts.splice(1, 0, ins(OP.Capability, 61));
  const defs = B.defs(), { types } = defs, f32 = B.type(OP.TypeFloat, 32), u32 = B.type(OP.TypeInt, 32, 0), scope = B.constant(u32, SUBGROUP), corner = [0, 1, 2].map((k) => B.constant(u32, k));
  const image = (id) => types.get(types.get(defs.get(id)[1])[2]), size = [1, 2, 3, 3];   // (how many numbers a place in an image of each dimension has, without its layer)
  const across = (out, value, type) => { const [a, b, c] = corner.map((k) => { const r = B.id(); out.push(ins(QUAD, type, r, scope, value, k)); return r; }), x = B.id(), y = B.id(); out.push(ins(131, type, x, b, a), ins(131, type, y, c, a)); return [x, y]; };
  eachInFunctions(m, (i, out) => {
    const op = opOf(i);
    if (op === 87) {   // (OpImageSampleImplicitLod)
      const n = size[image(i[3])[3]], type = n === 1 ? f32 : B.type(OP.TypeVector, f32, n), have = types.get(defs.get(i[4])[1]), wide = opOf(have) === OP.TypeVector ? have[3] : 1; let place = i[4];
      if (wide !== n) { place = B.id(); out.push(n === 1 ? ins(81, f32, place, i[4], 0) : ins(79, type, place, i[4], i[4], ...Array.from({ length: n }, (_, k) => k))); }
      const mask = i[5] ?? 0; let rest = i.slice(6), d = across(out, place, type);
      if (mask & 1) {   // (a bias: as many times farther apart)
        const std = m.insts.find((j) => opOf(j) === 11)?.[1], s = B.id(), bias = rest.shift(); if (!std) throw new Error('a bias without GLSL.std.450'); out.push(ins(12, f32, s, std, 29, bias));   // (Exp2)
        d = d.map((x) => { const r = B.id(); out.push(ins(n === 1 ? 133 : 142, type, r, x, s)); return r; });
      }
      if (mask & ~0x9) rest = rest.slice(0, mask & 8 ? 1 : 0);   // (a least level: not asked for of a sample with differences)
      out.push(ins(88, i[1], i[2], i[3], i[4], 4 | (mask & 8), ...d, ...rest)); return;
    }
    if (op === 207 || op === 208 || (op >= 210 && op <= 215)) { const [x, y] = across(out, i[3], i[1]); out.push(ins(83, i[1], i[2], (op - 207) % 3 === 0 ? x : y)); return; }   // (OpDPdx, OpDPdy, fine and coarse)
    if (op === 89 || op === 105) throw new Error('a comparison or a level asked for by the differences of a compute shader');
    out.push(i);
  });
}
