// SPDX-License-Identifier: GPL-2.0-or-later
// tests/explicit-draws.mjs: the page's reader of explicit records (web/gpu/explicit.js: Direct3D 9's and OpenGL's draws)
// over a device of our own that only counts, with records laid in the ring as rt/gpu_ring.c lays them. No GPU, no
// browser, no app:
//   - a strip's pipeline is made for the width of indices its record says (GPU_PIPELINE_STRIP32), a list's for none
//   - a pipeline whose record comes just before its draw and is not made when the draw comes is counted as asked
//     for by a draw; one made by the time its draw comes, as asked for ahead
//   - the bind groups' table: two textures whose ids are 64 apart, drawn in turn, and 300 textures in the order
//     objects come, miss the table at no draw once it has grown; no bind group is made twice; after a texture is
//     destroyed every group is looked for again, once
//   - a buffer written with GPU_WRITE_APPEND while the frame's draws use it stays the buffer it is (Direct3D 9's
//     DrawPrimitiveUP: rt/windows-x86/d3d9_resources.c d3d9_up_buffer); with GPU_WRITE_DISCARD it is a new one
//   node tests/explicit-draws.mjs
import { leave } from '../web/leave.mjs';
const { GPU } = await import(new URL('../web/gpu/cmd.gen.js', import.meta.url));
const { Ring } = await import(new URL('../web/gpu/ring.js', import.meta.url));
const { startExplicit } = await import(new URL('../web/gpu/explicit.js', import.meta.url));
const { pipelineStats, pipelinePolicy, FrameBudget } = await import(new URL('../web/gpu/pipelines.js', import.meta.url));
globalThis.GPUShaderStage = { VERTEX: 1, FRAGMENT: 2, COMPUTE: 4 };
globalThis.GPUBufferUsage = { MAP_READ: 1, COPY_SRC: 4, COPY_DST: 8, INDEX: 16, VERTEX: 32, UNIFORM: 64 };
globalThis.GPUTextureUsage = { COPY_SRC: 1, COPY_DST: 2, TEXTURE_BINDING: 4, RENDER_ATTACHMENT: 16 };
globalThis.GPUMapMode = { READ: 1 };
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; console.log(`FAILED: ${what}`); } };
const sleep = (ms) => new Promise((ok) => setTimeout(ok, ms));

// A page of our own: the repository's Ring and startExplicit, a device that counts, and a writer of records.
// pipelineMs: how long the device takes to make a pipeline.
function open({ pipelineMs = 0 } = {}) {
  const count = { buffers: 0, bindGroups: 0, draws: 0, submits: 0 }, made = [], done = [];
  const pass = { setPipeline() {}, setBindGroup() {}, setVertexBuffer() {}, setIndexBuffer() {}, setStencilReference() {}, setViewport() {}, setScissorRect() {}, draw() { count.draws++; }, drawIndexed() { count.draws++; }, end() {} };
  const device = {
    limits: { minUniformBufferOffsetAlignment: 256 },
    createShaderModule: () => ({ getCompilationInfo: async () => ({ messages: [] }) }),
    createSampler: () => ({}), createBindGroupLayout: () => ({}), createPipelineLayout: () => ({}),
    createBindGroup() { count.bindGroups++; return {}; },
    createRenderPipelineAsync(desc) { made.push(desc); return new Promise((ok) => setTimeout(() => ok({}), pipelineMs)); },
    createRenderPipeline: () => ({ getBindGroupLayout: () => ({}) }),
    createBuffer(d) { count.buffers++; return { size: d.size, usage: d.usage, destroy() {} }; },
    createTexture: (d) => ({ ...d, createView: () => ({}), destroy() {} }),
    createCommandEncoder: () => ({ beginRenderPass: () => pass, finish: () => ({}), copyTextureToBuffer() {} }),
    queue: { writeBuffer() {}, writeTexture() {}, submit() { count.submits++; }, onSubmittedWorkDone: () => new Promise((ok) => done.push(ok)) },
  };
  const pages = Math.ceil((4 * GPU.H_WORDS + GPU.RING_BYTES + GPU.RING_TAIL) / 65536) + 1;
  const memory = new WebAssembly.Memory({ initial: pages, maximum: pages, shared: true }), u32 = new Uint32Array(memory.buffer), i32 = new Int32Array(memory.buffer);
  const base = 4 * GPU.H_WORDS; let head = 0;
  const put = (op, words, wake = false) => {   // (a record: op, bytes, then its words; a filler where it would pass the ring's end)
    const bytes = 8 + 4 * words.length; let pos = head % GPU.RING_BYTES;
    if (pos + bytes > GPU.RING_BYTES) { u32[(base + pos) / 4] = GPU.R_WRAP; u32[(base + pos) / 4 + 1] = GPU.RING_BYTES - pos; head = (head + GPU.RING_BYTES - pos) >>> 0; pos = 0; }
    u32[(base + pos) / 4] = op; u32[(base + pos) / 4 + 1] = bytes; u32.set(words, (base + pos) / 4 + 2);
    head = (head + bytes) >>> 0; Atomics.store(i32, GPU.H_HEAD, head | 0); if (wake) Atomics.notify(i32, GPU.H_HEAD);
  };
  const ring = new Ring(memory, 0), res = new Map(), stats = { scaled: { targets: 0, depthAlts: 0, writes: 0, reads: 0 } }, pipes = pipelineStats('wait'), budget = new FrameBudget(pipelinePolicy('wait'), pipes);
  const tables = { FORMATS: { 87: 'bgra8unorm', 45: 'depth24plus-stencil8' }, VERTEX_FORMATS: { 6: 'float32x3' }, BLEND: [], BLEND_OP: [], COMPARE: [], STENCIL_OP: [],
    TOPOLOGY: { 2: 'line-list', 3: 'line-strip', 4: 'triangle-list', 5: 'triangle-strip' }, ADDRESS: [] };
  const explicit = startExplicit({ device, g: ring.g, res, view: (x) => (x.v ??= {}), writeBuf: (b, off, src) => device.queue.writeBuffer(b, off, src), log: () => {}, stats, tables, texelBytes: () => 4, ring, budget, pipes });
  const w = {
    buffer: (id, size) => res.set(id, { id, dim: 0, size, gpu: device.createBuffer({ size, usage: 40 }) }),
    texture: (id, format = 'bgra8unorm') => res.set(id, { id, dim: 2, format, width: 64, height: 64, mips: 1, gpu: device.createTexture({}) }),
    destroy: (id) => put(GPU.R_DESTROY, [id]),
    shader(id) { const t = new TextEncoder().encode('//x '), words = new Uint32Array(3); words[0] = id; words[1] = t.length; new Uint8Array(words.buffer).set(t, 8); put(GPU.R_SHADER, words); },
    sampler: (id) => put(GPU.R_SAMPLER, [id, 1, 1, 1, 1, 1, 1, 1, 0]),
    // (rt/windows-x86/d3d9_gpu.c pipeline(): one vertex buffer, a uniform block, a texture with its sampler)
    pipeline(id, vs, fs, topology = 4) {
      put(GPU.R_PIPELINE, [id, vs, fs, topology, 0, 1, 87, 15, 0, 0, 0, 0, 0, 0, 0, 45, 4, 1, 0, 0, 3, 1, 1, 0, 0, GPU.BIND_UNIFORM, 448, 1, GPU.BIND_TEXTURE_2D, 0, 2, GPU.BIND_SAMPLER, 0, 36, 0, 0, 0, 0, 6]);
    },
    pass: (color, depth) => put(GPU.R_PASS, [color, 0, depth, 0, 0, 0, 0, 0, 0, 0]),
    // (draw_with(): the pipeline, flags, count, instances, first, base, first instance, index buffer, its offset, 1 vertex buffer, 3 bindings, the uniform bytes; [vb, offset]; 0 for the block, the texture, the sampler; the block)
    draw(pipeline, vb, texture, sampler) { const words = [pipeline, 0, 6, 1, 0, 0, 0, 0, 0, 1, 3, 448, vb, 0, 0, texture, sampler]; for (let i = 0; i < 112; i++) words.push(i); put(GPU.R_DRAW, words); },
    write(id, bytes, mode) { const words = new Uint32Array(4 + bytes / 4); words[0] = id; words[1] = 0; words[2] = bytes; words[3] = mode; put(GPU.R_WRITE_BUFFER, words); },
    // (a promise for when the reader has come to it)
    present() { const shown = new Promise((ok) => at.push(ok)); put(GPU.R_PRESENT, [1, 0, 0, 1], true); return shown; },
  };
  // the reader, as backend.js's: a present ends the frame's encoder, and the GPU is done with it at once
  const at = [];
  const run = () => ring.run((op, a) => {
    if (op === GPU.R_PRESENT) { explicit.flush(); budget.present(); for (const ok of done.splice(0)) ok(); at.shift()(); return undefined; }
    if (op === GPU.R_DESTROY) { const r = res.get(u32[a / 4]); res.delete(u32[a / 4]); if (r) explicit.retire(r); return undefined; }   // (as backend.js does)
    return explicit.handle(op, a);
  });
  return { w, count, made, pipes, n: stats.explicit, res, run };
}
// the targets, the buffers, two shaders, a sampler and a list's pipeline: what every case below begins with
function scene(s) { const { w } = s; w.texture(1); w.texture(2, 'depth24plus-stencil8'); w.buffer(3, 65536); w.shader(10); w.shader(11); w.sampler(12); w.pipeline(20, 10, 11); }

// ---- a strip's pipeline has the width of its indices ----
{
  const s = open(), { w } = s; scene(s);
  w.pipeline(21, 10, 11, 5); w.pipeline(22, 10, 11, 5 | GPU.PIPELINE_STRIP32); w.pipeline(23, 10, 11, 3 | GPU.PIPELINE_STRIP32); const first = w.present();
  s.run(); await first; await sleep(5);
  const got = s.made.map((d) => `${d.primitive.topology}:${d.primitive.stripIndexFormat ?? '-'}`).join(' ');
  check(got === 'triangle-list:- triangle-strip:uint16 triangle-strip:uint32 line-strip:uint32', `a list has no width of indices, a strip 16 bits or, with GPU_PIPELINE_STRIP32, 32 (${got})`);
}

// ---- a pipeline its draw waits for is counted as asked for by a draw ----
{
  const s = open({ pipelineMs: 30 }), { w } = s; scene(s); w.texture(100);
  const first = w.present(); s.run(); await first; await sleep(60);   // (the scene's own pipeline is made, well ahead of any draw)
  // five frames, each written after the one before was shown: a new pipeline's record, then at once the draw that needs it
  for (let f = 0; f < 5; f++) { w.pass(1, 2); w.pipeline(30 + f, 10, 11); w.draw(30 + f, 3, 100, 12); await w.present(); }
  check(s.count.draws === 5 && s.pipes.made === 6 && s.pipes.asked === 5 && s.pipes.scouted === 1 && s.pipes.waits === 5,
    `five pipelines whose records came just before their draws: asked for by a draw, and the one made long before as ahead (${s.pipes.asked} at a draw, ${s.pipes.scouted} ahead, ${s.pipes.waits} waits, ${s.count.draws} draws)`);
  // one whose record comes 60 ms before its draw is made by then
  w.pipeline(40, 10, 11); await w.present(); await sleep(60);
  w.pass(1, 2); w.draw(40, 3, 100, 12); await w.present();
  check(s.pipes.asked === 5 && s.pipes.scouted === 2 && s.pipes.waits === 5 && s.count.draws === 6, `one made by the time its draw comes: asked for ahead, no wait (${s.pipes.asked} at a draw, ${s.pipes.scouted} ahead, ${s.pipes.waits} waits)`);
}

// ---- the bind groups' table ----
{
  // (a draw's group is found in the table of its pipeline's layout: a miss looks the texture up again and finds the group by a text)
  const frames = async (ids, order, n) => {
    const s = open(), { w } = s; scene(s); for (const id of ids) w.texture(id);
    const first = w.present(); s.run(); await first; await sleep(5);
    const misses = [];
    for (let f = 0; f < n; f++) { const m0 = s.n.bindMisses; w.pass(1, 2); for (const id of order) w.draw(20, 3, id, 12); await w.present(); misses.push(s.n.bindMisses - m0); }
    return { s, misses };
  };
  const turn = (a, b, n) => Array.from({ length: n }, (_, i) => (i & 1 ? b : a));
  let r = await frames([100, 101], turn(100, 101, 200), 3);
  check(r.misses.join(' ') === '2 0 0' && r.s.count.bindGroups === 2 && r.s.count.draws === 600, `two textures drawn in turn: a miss for each the first time (${r.misses.join(' ')}; ${r.s.count.bindGroups} groups made)`);
  // (the hash of a draw's ids is 31 * texture + sampler here: ids 64 apart share a place until the table has 128)
  r = await frames([100, 164], turn(100, 164, 200), 3);
  check(r.misses.join(' ') === '2 0 0' && r.s.count.bindGroups === 2, `two textures whose ids are 64 apart: the table grows at the second's first draw, and no draw misses after (${r.misses.join(' ')}; ${r.s.count.bindGroups} groups made)`);
  r = await frames([100, 2148], turn(100, 2148, 200), 3);
  check(r.misses.join(' ') === '7 0 0' && r.s.count.bindGroups === 2, `two whose ids are 2,048 apart: the table grows to 4,096, a miss at each size, and no draw misses after (${r.misses.join(' ')})`);
  r = await frames([100, 4196], turn(100, 4196, 200), 3);
  check(r.misses.join(' ') === '200 200 200' && r.s.count.bindGroups === 2 && r.s.count.draws === 600, `two whose ids are 4,096 apart: the table stops growing there, so they miss in turn; the draws are drawn and no group is made twice (${r.misses.join(' ')})`);
  // two draws whose ids have one hash (a texture one more, a sampler 31 less): no size parts them, and the table is left as it is
  { const s = open(), { w } = s; scene(s); w.texture(100); w.texture(101); w.sampler(43);
    const first = w.present(); s.run(); await first; await sleep(5);
    const misses = [], t0 = performance.now();
    for (let f = 0; f < 3; f++) { const m0 = s.n.bindMisses; w.pass(1, 2); for (let i = 0; i < 200; i++) (i & 1 ? w.draw(20, 3, 101, 12) : w.draw(20, 3, 100, 43)); await w.present(); misses.push(s.n.bindMisses - m0); }
    check(misses.join(' ') === '200 200 200' && s.count.bindGroups === 2 && s.count.draws === 600 && performance.now() - t0 < 5000, `two draws whose ids have one hash: they miss in turn, drawn all the same with two groups, in ${Math.round(performance.now() - t0)} ms (${misses.join(' ')})`); }
  // 300 textures, objects in the order they come, each a few draws of its own few textures
  const ids = Array.from({ length: 300 }, (_, i) => 100 + 3 * i), order = []; let x = 7;
  while (order.length < 1000) { x = (Math.imul(x, 1103515245) + 12345) >>> 0; const first = (x >>> 8) % ids.length, parts = 1 + ((x >>> 4) & 3); for (let p = 0; p < parts && order.length < 1000; p++) order.push(ids[(first + p) % ids.length]); }
  r = await frames(ids, order, 4);
  const seen = new Set(order).size;
  check(r.misses.join(' ') === `${seen} 0 0 0` && r.s.count.bindGroups === seen && r.s.count.draws === 4000, `300 textures, 1,000 draws a frame: a miss for each texture's first draw, and none after (${r.misses.join(' ')}; ${r.s.count.bindGroups} groups for ${seen} textures drawn with)`);
  // a texture is destroyed: every group is looked for again, once, and none is made again
  { const { s } = r, { w } = s, m0 = s.n.bindMisses, g0 = s.count.bindGroups; w.texture(9000); w.destroy(9000);
    for (let f = 0; f < 2; f++) { w.pass(1, 2); for (const id of order) w.draw(20, 3, id, 12); await w.present(); }
    check(s.n.bindMisses - m0 === seen && s.count.bindGroups === g0, `after a texture is destroyed: each group looked for once more (${s.n.bindMisses - m0} misses for ${seen} groups), none made again`); }
  // a sampler's id given again (no front end does): the draws with it get a group with the new sampler, once
  { const { s } = r, { w } = s, m0 = s.n.bindMisses, g0 = s.count.bindGroups; w.sampler(12);
    for (let f = 0; f < 2; f++) { w.pass(1, 2); for (const id of order) w.draw(20, 3, id, 12); await w.present(); }
    check(s.n.bindMisses - m0 === seen && s.count.bindGroups - g0 === seen, `after a sampler's id is given again: each group made again, once (${s.n.bindMisses - m0} misses, ${s.count.bindGroups - g0} groups made, for ${seen})`); }
}

// ---- a buffer written while the frame's draws use it ----
{
  const s = open(), { w } = s; scene(s); w.texture(100);
  const first = w.present(); s.run(); await first; await sleep(5);
  w.pass(1, 2); w.draw(20, 3, 100, 12); await w.present();   // (a first frame: the block of uniforms gets its buffer)
  const b0 = s.count.buffers, s0 = s.count.submits, gpu = s.res.get(3).gpu;
  w.pass(1, 2); for (let k = 0; k < 20; k++) { w.write(3, 80, k ? GPU.WRITE_APPEND : GPU.WRITE_DISCARD); w.draw(20, 3, 100, 12); } await w.present();
  check(s.count.buffers === b0 && s.res.get(3).gpu === gpu && s.n.renames === 0 && s.count.submits === s0 + 1 && s.count.draws === 21, `20 draws, each after an append to their buffer: the same buffer, one submit (${s.count.buffers - b0} buffers made, ${s.n.renames} renames, ${s.count.submits - s0} submits)`);
  w.pass(1, 2); for (let k = 0; k < 20; k++) { w.write(3, 80, GPU.WRITE_DISCARD); w.draw(20, 3, 100, 12); } await w.present();
  check(s.count.buffers === b0 + 19 && s.n.renames === 19 && s.count.submits === s0 + 2 && s.count.draws === 41, `20 draws, each after a discard of their buffer: a new buffer for each but the first (${s.count.buffers - b0} made, ${s.n.renames} renames)`);
}

console.log(`${fails ? 'FAIL' : 'PASS'} explicit draws: ${checks - fails} of ${checks} checks`);
leave(fails ? 1 : 0);
