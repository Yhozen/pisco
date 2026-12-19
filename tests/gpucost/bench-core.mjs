// SPDX-License-Identifier: GPL-2.0-or-later
// bench-core.mjs: what WebGPU's calls cost the thread that makes them, and until their work is done
// (docs/research/gpu-paths.md). The same code runs in a page (Chrome: the page's process, Dawn's wire, the GPU
// process) and in Node on Dawn's node bindings (Dawn in the caller's process). Every draw is three vertices at
// w = 0, so nothing is rasterised: the times are the calls', not the pixels'.
export async function runBench(device, { N = 4000, frames = 14, L = 40 } = {}) {
  const now = () => performance.now();
  const target = device.createTexture({ size: [64, 64], format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT });
  const view = target.createView();
  const shader = device.createShaderModule({ code: `
struct U { m: mat4x4f, c: vec4f };
@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var t: texture_2d<f32>;
@group(0) @binding(2) var s: sampler;
@vertex fn vs(@location(0) p: vec4f) -> @builtin(position) vec4f { return u.m * p; }
@fragment fn fs() -> @location(0) vec4f { return textureSampleLevel(t, s, vec2f(0.5), 0.0) * u.c; }` });
  const layout = device.createBindGroupLayout({ entries: [
    { binding: 0, visibility: GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT, buffer: { type: 'uniform', minBindingSize: 80 } },
    { binding: 1, visibility: GPUShaderStage.FRAGMENT, texture: {} },
    { binding: 2, visibility: GPUShaderStage.FRAGMENT, sampler: {} }] });
  const mk = (cull) => device.createRenderPipeline({ layout: device.createPipelineLayout({ bindGroupLayouts: [layout] }),
    vertex: { module: shader, entryPoint: 'vs', buffers: [{ arrayStride: 16, attributes: [{ shaderLocation: 0, offset: 0, format: 'float32x4' }] }] },
    fragment: { module: shader, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] }, primitive: { topology: 'triangle-list', cullMode: cull } });
  const pipe = mk('none'), pipe2 = mk('back');
  const vb = device.createBuffer({ size: 64 * 48 + 48, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });      // zeros: w = 0
  const ubuf = device.createBuffer({ size: 256 * 256, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
  const big = device.createBuffer({ size: 32 << 20, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
  const sampler = device.createSampler({});
  const views = []; for (let i = 0; i < 16; i++) views.push(device.createTexture({ size: [4, 4], format: 'rgba8unorm', usage: GPUTextureUsage.TEXTURE_BINDING }).createView());
  const group = (i) => device.createBindGroup({ layout, entries: [{ binding: 0, resource: { buffer: ubuf, offset: (i & 255) * 256, size: 80 } }, { binding: 1, resource: views[i & 15] }, { binding: 2, resource: sampler }] });
  const groups = []; for (let i = 0; i < 16; i++) groups.push(group(i));
  const small = new Float32Array(20), merged = new Float32Array(20 * N), mb4 = new Uint8Array(4 << 20), mb32 = new Uint8Array(32 << 20);
  // a frame's worth of pixels: L blended triangles that each cover a 1920 x 1080 target with colour and depth, in one
  // pass, and each in a pass of its own. The second loads and stores both textures L times: what a pass cut in two
  // costs a GPU that draws by tiles (Apple's)
  const W = 1920, H = 1080;
  const colour = device.createTexture({ size: [W, H], format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT }).createView();
  const depth = device.createTexture({ size: [W, H], format: 'depth24plus', usage: GPUTextureUsage.RENDER_ATTACHMENT }).createView();
  const fill = device.createShaderModule({ code: `
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * 2.0 - 1.0, 0.5, 1.0); }
@fragment fn fs() -> @location(0) vec4f { return vec4f(0.01); }` });
  const add = { srcFactor: 'one', dstFactor: 'one', operation: 'add' };
  const fillPipe = device.createRenderPipeline({ layout: 'auto', vertex: { module: fill, entryPoint: 'vs' },
    fragment: { module: fill, entryPoint: 'fs', targets: [{ format: 'rgba8unorm', blend: { color: add, alpha: add } }] },
    depthStencil: { format: 'depth24plus', depthWriteEnabled: false, depthCompare: 'always' }, primitive: { topology: 'triangle-list' } });
  const screen = (enc, first) => enc.beginRenderPass({ colorAttachments: [{ view: colour, loadOp: first ? 'clear' : 'load', clearValue: [0, 0, 0, 1], storeOp: 'store' }],
    depthStencilAttachment: { view: depth, depthLoadOp: first ? 'clear' : 'load', depthClearValue: 1, depthStoreOp: 'store' } });
  let shared = null;
  try { shared = new Uint8Array(new SharedArrayBuffer(32 << 20)); device.queue.writeBuffer(big, 0, shared.subarray(0, 4)); } catch { shared = null; }
  const pass = (enc) => enc.beginRenderPass({ colorAttachments: [{ view, loadOp: 'clear', clearValue: [0, 0, 0, 1], storeOp: 'store' }] });
  const start = (p) => { p.setPipeline(pipe); p.setBindGroup(0, groups[0]); p.setVertexBuffer(0, vb); };
  const stateDraws = (p, n) => { for (let i = 0; i < n; i++) { p.setBindGroup(0, groups[i & 15]); p.setVertexBuffer(0, vb, (i & 63) * 48); p.draw(3); } };
  const be = device.createRenderBundleEncoder({ colorFormats: ['rgba8unorm'] }); start(be); stateDraws(be, N); const bundle = be.finish();
  // name, how many units a frame, what a frame does with its encoder
  const cases = [
    ['draw, nothing else set', N, (enc) => { const p = pass(enc); start(p); for (let i = 0; i < N; i++) p.draw(3); p.end(); }],
    ['draw with a bind group and a vertex buffer set', N, (enc) => { const p = pass(enc); start(p); stateDraws(p, N); p.end(); }],
    ['the same, the pipeline set too', N, (enc) => { const p = pass(enc); start(p); for (let i = 0; i < N; i++) { p.setPipeline(i & 1 ? pipe2 : pipe); p.setBindGroup(0, groups[i & 15]); p.setVertexBuffer(0, vb, (i & 63) * 48); p.draw(3); } p.end(); }],
    ['the same, a new bind group made for each draw', N, (enc) => { const p = pass(enc); start(p); for (let i = 0; i < N; i++) { p.setBindGroup(0, group(i)); p.setVertexBuffer(0, vb, (i & 63) * 48); p.draw(3); } p.end(); }],
    ['the draws from a render bundle made once', N, (enc) => { const p = pass(enc); p.executeBundles([bundle]); p.end(); }],
    ['a render pass of its own for every 20 draws', N / 20, (enc) => { for (let k = 0; k < N / 20; k++) { const p = pass(enc); start(p); stateDraws(p, 20); p.end(); } }],
    ['writeBuffer of 80 bytes', N, (enc) => { for (let i = 0; i < N; i++) device.queue.writeBuffer(ubuf, (i & 255) * 256, small); pass(enc).end(); }],
    ['one writeBuffer of the same bytes together', 1, (enc) => { device.queue.writeBuffer(big, 0, merged); pass(enc).end(); }],
    ['writeBuffer of 4 MiB', 1, (enc) => { device.queue.writeBuffer(big, 0, mb4); pass(enc).end(); }],
    ['writeBuffer of 32 MiB', 1, (enc) => { device.queue.writeBuffer(big, 0, mb32); pass(enc).end(); }],
    // (the back end writes from the app's memory, which is shared: does the browser copy it once more first?)
    ...(shared ? [['writeBuffer of 32 MiB from shared memory', 1, (enc) => { device.queue.writeBuffer(big, 0, shared); pass(enc).end(); }]] : []),
    ['a blended triangle over 1920x1080, all in one pass', L, (enc) => { const p = screen(enc, true); p.setPipeline(fillPipe); for (let i = 0; i < L; i++) p.draw(3); p.end(); }],
    ['the same, each in a pass of its own', L, (enc) => { for (let i = 0; i < L; i++) { const p = screen(enc, i === 0); p.setPipeline(fillPipe); p.draw(3); p.end(); } }],
  ];
  const med = (a) => { const s = [...a].sort((x, y) => x - y); return s[s.length >> 1]; };
  const out = [];
  for (const [name, units, body] of cases) {
    const call = [], done = [];
    for (let f = 0; f < frames; f++) {
      const t0 = now(), enc = device.createCommandEncoder(); body(enc); device.queue.submit([enc.finish()]);
      const t1 = now(); await device.queue.onSubmittedWorkDone(); const t2 = now();
      if (f >= 3) { call.push(t1 - t0); done.push(t2 - t0); }
    }
    out.push({ name, units, call_ms: med(call), done_ms: med(done) });
  }
  // a pipeline from a shader the device has not seen: what a new material costs the first time it is drawn
  // (a constant of its own in each, and a salt a run, so that no cache has it)
  const salt = Math.floor(Math.random() * 1e9), made = [];
  for (let k = 0; k < 12; k++) {
    const code = `
struct U { m: mat4x4f, c: vec4f };
@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var t: texture_2d<f32>;
@group(0) @binding(2) var s: sampler;
@vertex fn vs(@location(0) p: vec4f) -> @builtin(position) vec4f { return u.m * p * ${k + 1}.5; }
@fragment fn fs(@builtin(position) q: vec4f) -> @location(0) vec4f { var a = textureSampleLevel(t, s, q.xy * 0.001, 0.0) * u.c;
  for (var i = 0; i < 4; i++) { a = a * a + vec4f(f32(${salt % 1000 + k}) * 0.001); } return a + vec4f(${salt}.0 * 1e-12); }`;
    const t0 = now(), m = device.createShaderModule({ code });
    await device.createRenderPipelineAsync({ layout: device.createPipelineLayout({ bindGroupLayouts: [layout] }),
      vertex: { module: m, entryPoint: 'vs', buffers: [{ arrayStride: 16, attributes: [{ shaderLocation: 0, offset: 0, format: 'float32x4' }] }] },
      fragment: { module: m, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] }, primitive: { topology: 'triangle-list' } });
    made.push(now() - t0);
  }
  out.push({ name: 'a render pipeline from a new shader', units: 1, call_ms: med(made), done_ms: med(made) });
  return { N, cases: out };
}
