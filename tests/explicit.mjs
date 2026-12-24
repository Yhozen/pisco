// SPDX-License-Identifier: GPL-2.0-or-later
// tests/explicit.mjs: web/gpu/explicit.js, the explicit records' back end of the page (Direct3D 9's, 11's and
// OpenGL's), on a stand-in for a GPU that keeps WebGPU's order: a texture write runs at once, a draw when its encoder
// is submitted, and then it sees what the texture it was bound to holds:
//   - a texture written and drawn several times in a frame: each draw sees the write before it, in one submission and
//     one pass when each write gives the whole of a texture of one level (it gets new storage). A write of a part, of a
//     later level or of a texture that has one, into a render target: a submission before it, and the rest stays
//   - the bind groups kept are those of live textures: textures that come and go beside one that stays (a level's
//     beside the white texture) leave none, and a pair drawn again gets the one it had
//   - storage given up is destroyed after the submission that reads it, not before
//   node tests/explicit.mjs
import { startExplicit } from '../web/gpu/explicit.js';
import { GPU } from '../web/gpu/cmd.gen.js';
import { FrameBudget, pipelinePolicy, pipelineStats } from '../web/gpu/pipelines.js';
import { leave } from '../web/leave.mjs';
let failed = 0;
const say = (ok, what, more = '') => { console.log(`${ok ? 'ok  ' : 'FAIL'}  ${what}${ok ? '' : `: ${more}`}`); if (!ok) failed = 1; };
const same = (got, want, what) => say(JSON.stringify(got) === JSON.stringify(want), what, `${JSON.stringify(got)}, not ${JSON.stringify(want)}`);

Object.assign(globalThis, { GPUBufferUsage: { UNIFORM: 1, COPY_DST: 2 }, GPUTextureUsage: {}, GPUShaderStage: { VERTEX: 1, FRAGMENT: 2 } });
// the GPU: `saw` has, for each draw that ran, what its last texture held ("x|y": its texels at the left and right end)
let saw = [], submits = 0, passes = 0, live = 0;
const gpuTexture = (d) => { live++; return { texels: d.mipLevelCount ? Array.from({ length: d.mipLevelCount }, () => ['-', '-']) : [['-', '-']], width: d.size.width, gone: false, destroy() { live--; this.gone = true; } }; };
const device = {
  limits: { minUniformBufferOffsetAlignment: 256 }, createShaderModule: () => ({ getCompilationInfo: async () => ({ messages: [] }) }), createSampler: () => ({}), createBindGroupLayout: () => ({}), createPipelineLayout: () => ({}),
  createRenderPipelineAsync: async () => ({}), createBuffer: () => ({ destroy() {} }), createTexture: gpuTexture, createBindGroup: ({ entries }) => entries.findLast((e) => e.resource.texture).resource.texture,
  createCommandEncoder() {
    const draws = [];
    return { draws, finish: () => draws, beginRenderPass() { passes++; let bound = null;
      return new Proxy({ setBindGroup(_, t) { bound = t; }, draw() { draws.push(bound); }, drawIndexed() { draws.push(bound); } }, { get: (o, k) => o[k] ?? (() => {}) }); } };
  },
  queue: { writeBuffer() {}, onSubmittedWorkDone: async () => {}, submit(lists) { submits++; for (const t of lists.flat()) saw.push(t.gone ? 'destroyed' : t.texels[0].join('|')); },
    writeTexture({ texture: t, mipLevel = 0, origin = {} }, bytes, { offset = 0 } = {}, size) { const x = Array.isArray(origin) ? origin[0] : origin.x ?? 0, w = Array.isArray(size) ? size[0] : size.width, v = String(new Uint8Array(bytes.buffer ?? bytes, (bytes.byteOffset ?? 0) + offset, 1)[0]);
      if (x === 0) t.texels[mipLevel][0] = v; if (x + w >= t.width >> mipLevel) t.texels[mipLevel][1] = v; } },
};
const buf = new ArrayBuffer(1 << 16), g = { buf, u8: new Uint8Array(buf), u32: new Uint32Array(buf), i32: new Int32Array(buf), f32: new Float32Array(buf), refresh() {} }, res = new Map(), stats = {}, logged = [], pipes = pipelineStats();
const e = startExplicit({ device, g, res, ring: { at: 0, ahead() {} }, budget: new FrameBudget(pipelinePolicy('wait'), pipes), pipes, view: (r) => ({ texture: r.gpu }), writeBuf() {}, log: (t) => logged.push(t), stats, texelBytes: () => 4,
  tables: { FORMATS: { 87: 'bgra8unorm' }, VERTEX_FORMATS: {}, BLEND: [], BLEND_OP: [], COMPARE: [], STENCIL_OP: [], TOPOLOGY: {}, ADDRESS: [] } });
const record = (op, ...words) => { g.u32.set(words, 4); return e.handle(op, 16); };
// (what backend.js keeps of a texture made from its record)
const texture = (id, { mips = 1, flags = 0, format = 'rgba8unorm' } = {}) => { const made = { size: { width: 8, height: 8 }, mipLevelCount: mips }, r = { id, dim: 2, format, width: 8, height: 8, depth: 1, samples: 1, mips, flags, made, gpu: gpuTexture(made), views: new Map() }; res.set(id, r); return r; };
const destroy = (r) => { res.delete(r.id); if (!e.retire(r)) r.gpu.destroy(); };
const write = (id, value, { mip = 0, x = 0, w = 8 >> mip, h = 8 >> mip } = {}) => record(GPU.R_WRITE_TEXTURE, id, mip, x, 0, 0, w, h, 1, 4 * w, ...new Array(w * h).fill(value));
await record(GPU.R_SHADER, 10, 4, 0x20202020); await record(GPU.R_SHADER, 11, 4, 0x20202020); record(GPU.R_SAMPLER, 20, 1, 1, 1, 1, 1, 1, 1, 0);
await record(GPU.R_PIPELINE, 30, 10, 11, 4, 0, 0, 87, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, GPU.BIND_UNIFORM, 16, 1, GPU.BIND_TEXTURE_2D, 0, 2, GPU.BIND_TEXTURE_2D, 0, 3, GPU.BIND_SAMPLER, 0);
await stats.explicit.ready();   // (the pipeline is made: a draw does not wait)
const target = texture(1, { flags: 1, format: 'bgra8unorm' }), white = texture(2);
const pass = () => record(GPU.R_PASS, target.id, 0, 0, 0, 0, 0, 0, 0, 0, 0), draw = (id) => record(GPU.R_DRAW, 30, 0, 3, 1, 0, 0, 0, 0, 0, 0, 4, 16, 0, white.id, id, 20, 0, 0, 0, 0);
const frame = (what) => { saw = []; submits = passes = 0; pass(); what(); e.flush(); return { saw, submits, passes }; };

const v = texture(3); write(3, 9);
same(frame(() => { draw(3); for (const x of [1, 2, 3]) { write(3, x); draw(3); } }), { saw: ['9|9', '1|1', '2|2', '3|3'], submits: 1, passes: 1 }, 'a whole texture given four times in a frame: each draw sees its own, one submission, one pass');
same(frame(() => { draw(3); write(3, 5, { w: 4 }); draw(3); }), { saw: ['3|3', '5|3'], submits: 2, passes: 2 }, 'a part of it: a submission before the write, the other part stays');
texture(4, { mips: 2 }); write(4, 1); write(4, 7, { mip: 1 });
same(frame(() => { draw(4); write(4, 2); draw(4); }), { saw: ['1|1', '2|2'], submits: 2, passes: 2 }, 'level 0 of a texture with another: the same');
same(res.get(4).gpu.texels[1], ['7', '7'], 'and its other level stays');
texture(5, { mips: 2 }); write(5, 1);
same(frame(() => { draw(5); write(5, 7, { mip: 1 }); draw(5); }), { saw: ['1|1', '1|1'], submits: 2, passes: 2 }, 'a later level: a submission, level 0 stays');
texture(6, { flags: 1 }); write(6, 1);
same(frame(() => { draw(6); write(6, 2); draw(6); }), { saw: ['1|1', '2|2'], submits: 2, passes: 2 }, 'a texture that may be drawn into: a submission');

await new Promise((r) => setTimeout(r)); const before = live, kept = () => white.groups?.size ?? 0, one = kept(), groups = stats.explicit.bindGroups;
for (let level = 0; level < 3; level++) {
  const made = Array.from({ length: 200 }, (_, i) => texture(1000 + level * 200 + i));
  frame(() => { for (const r of made) draw(r.id); for (const r of made) draw(r.id); });
  if (!level) same([kept() - one, stats.explicit.bindGroups - groups], [200, 200], '200 textures drawn twice: a bind group each');
  frame(() => { for (const r of made) { draw(r.id); destroy(r); } });   // (destroyed while the frame that draws them is recorded)
  if (saw.some((s) => s === 'destroyed')) say(false, 'a texture destroyed after its draw was gone before the submission');
}
await new Promise((r) => setTimeout(r));
same([kept() - one, live - before], [0, 0], 'three levels of 200 textures come and go: no bind group kept, no storage left');
same(frame(() => { draw(3); destroy(v); }).saw, ['5|3'], 'a texture destroyed after its draw is there for it');
same([logged, stats.explicit.skipped], [[], {}], 'nothing said, no draw left out');
leave(failed);
