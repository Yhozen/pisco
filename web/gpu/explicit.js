// SPDX-License-Identifier: GPL-2.0-or-later
// The explicit records (rt/d3d12_cmd.h: GPU_R_SHADER ... GPU_R_DRAW) on WebGPU, as a part of backend.js: the
// front end already speaks WebGPU's terms, so this only keeps the objects and the order. Shaders are WGSL text,
// a pipeline comes with its vertex layout and its bind layout (group 0: a uniform block at a dynamic offset,
// then perhaps a texture and a sampler), a draw names its pipeline, buffers and bindings and brings its uniform
// block. Resources (buffers, textures) are backend.js's own (GPU_R_RESOURCE).
//
// Order. WebGPU runs queue writes at once and passes only when submitted, so one encoder collects passes until
// a present (or a mark) submits it, and a write that draws already recorded must not see goes one of three ways,
// by its mode: ORDERED submits what was recorded first; DISCARD gives the buffer new storage (the recorded draws
// keep the old); APPEND just writes (it touches bytes no recorded draw reads). A texture's write is ORDERED, or
// DISCARD where it gives all the texture has (`replaces`). Uniform blocks go into one arena buffer, written whole
// before the encoder is submitted.
//
// Pipelines. A shader's and a pipeline's record do not stop the ring: a pipeline is put in line, and asked of the
// device in the background, AHEAD at a time, or by the draw that needs it. That draw waits for it (the policy of
// pipelines.js, as Direct3D 11's and 12's draws do), and while it does, the records the app has already written after
// it are looked through for the pipelines they bring or draw with, and all of those are asked for together.
import { GPU } from './cmd.gen.js';
import { readShader, readSampler, readPipeline, readPass, readViewport, readDraw } from './records.js';

export function startExplicit({ device, mapped = (b) => b.mapAsync(GPUMapMode.READ).then(() => true), workDone = () => device.queue.onSubmittedWorkDone(), g, res, view, writeBuf, log, stats, sent = () => {}, tables, texelBytes, renamed = () => {}, aniso = 0, before = false, ring, budget, pipes, wroteTexture = () => {}, answered = (p) => p }) {
  const { FORMATS, VERTEX_FORMATS, BLEND, BLEND_OP, COMPARE, STENCIL_OP, TOPOLOGY, ADDRESS } = tables;
  const shaders = new Map(), samplers = new Map(), pipelines = new Map(), layouts = new Map();
  const align = device.limits.minUniformBufferOffsetAlignment;
  const arena = { size: 4 << 20, used: 0, cpu: null, u32: null, gpu: null };
  const n = stats.explicit = { shaders: 0, pipelines: 0, passes: 0, draws: 0, submits: 0, renames: 0, orderedFlushes: 0, bufferWrites: 0, textureWrites: 0, readbacks: 0, bindGroups: 0, bindMisses: 0, skipped: {} };
  const said = new Set(), once = (text) => { if (!said.has(text)) { said.add(text); log(text); } };
  const skip = (why) => { n.skipped[why] = (n.skipped[why] || 0) + 1; };
  let enc = null, pass = null, target = null, viewport = null, current = null, retired = [];
  // what the open pass has set (a draw sets only what differs): the pipeline (`current`), each slot's vertex buffer
  // and offset, the index buffer; and two counts a bind group found again is checked by: resources that went (`gone`)
  // and encoders submitted (`flushes`: `used` is empty after each)
  const vbSet = [], vbOff = [], vbs = [], dyn = new Uint32Array(1);
  let stencilRef = 0;   // the open pass's stencil reference (0 when a pass begins)
  let ibSet = null, ibOff = -1, ib32 = false, gone = 0, flushes = 0;
  const used = new Set();   // what the open encoder's passes read or draw into: not to be written or destroyed under it

  // ---- objects ----
  function shader(at) {
    const s = readShader(g, at), module = device.createShaderModule({ code: s.code });
    shaders.set(s.id, { module, scaled: s.code.includes('override pisco_scale:') }); n.shaders++; pipes.modules++;
    const told = module.getCompilationInfo().then((info) => {
      for (const m of info.messages) if (m.type === 'error') log(`gpu: shader ${s.id}, line ${m.lineNum}: ${m.message}\n${s.code.split('\n')[m.lineNum - 1] ?? ''}`);
    }, () => {});   // (a device lost meanwhile says so itself)
    return before ? told : undefined;
  }
  function sampler(at) {
    const s = readSampler(g, at), lin = (b) => (b ? 'linear' : 'nearest');
    const d = { addressModeU: ADDRESS[s.u] || 'clamp-to-edge', addressModeV: ADDRESS[s.v] || 'clamp-to-edge', addressModeW: ADDRESS[s.w] || 'clamp-to-edge',
      magFilter: lin(s.mag), minFilter: lin(s.min), mipmapFilter: lin(s.mip), lodMaxClamp: s.maxLod };
    // (the host's anisotropy, backend.js `aniso`: where the app filters linearly both ways; WebGPU wants the mip filter
    // linear with it, and the levels the sampler may read stay the app's, lodMaxClamp)
    // (aniso 1: none, not even the app's)
    const forced = aniso > 1 && s.mag && s.min, most = aniso === 1 ? 1 : Math.max(forced ? aniso : 1, s.anisotropy > 1 && s.mag && s.min && s.mip ? s.anisotropy : 1);
    if (forced) d.mipmapFilter = 'linear';
    if (most > 1) d.maxAnisotropy = Math.min(16, most);
    // (an id given again, which no front end does today: no bind group found by it is the same, in a table or kept)
    if (samplers.has(s.id)) { gone++; for (const l of layouts.values()) { for (const e of l.groups.values()) for (const x of e.textures) x.groups.delete(e); l.groups.clear(); } }
    samplers.set(s.id, { id: s.id, gpu: device.createSampler(d) });
  }
  // a bind layout, shared by the pipelines that list the same bindings; its bind groups hang off it
  const viewDim = (kind) => (kind === GPU.BIND_TEXTURE_3D ? '3d' : kind === GPU.BIND_TEXTURE_CUBE ? 'cube' : '2d');
  function layoutOf(bindings) {
    const sig = bindings.map((b) => `${b.binding}:${b.kind}:${b.size}`).join(',');
    let l = layouts.get(sig);
    if (!l) {
      const entries = bindings.map((b) => (b.kind === GPU.BIND_UNIFORM ? { binding: b.binding, visibility: GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT, buffer: { type: 'uniform', hasDynamicOffset: true, minBindingSize: b.size } }
        : b.kind === GPU.BIND_SAMPLER ? { binding: b.binding, visibility: GPUShaderStage.FRAGMENT, sampler: { type: 'filtering' } }
        : { binding: b.binding, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'float', viewDimension: viewDim(b.kind) } }));
      const group = device.createBindGroupLayout({ entries });
      l = { sig, bindings, group, pipeline: device.createPipelineLayout({ bindGroupLayouts: [group] }), groups: new Map(), kinds: bindings.map((b) => b.kind), table: new Array(64), mask: 63, gone: -1 };
      layouts.set(sig, l);
    }
    return l;
  }
  function pipeline(at) {
    const p = readPipeline(g, at), vs = shaders.get(p.vs), fs = shaders.get(p.fs);
    pipelines.set(p.id, p); n.pipelines++;
    // (a fragment stage that asks where its pixel is: the texels a pixel of the app's that the pass open now has. Its
    // front end, opengl32.c, records a pipeline before the first draw with it, in that draw's pass; `look` leaves it)
    if (fs?.scaled) p.scale = target?.color.scale || 1;
    p.gpu = undefined; p.desc = null; p.promise = null;   // (gpu: undefined until it is made, null when it cannot be)
    if (!vs || !fs) { log(`gpu: pipeline ${p.id} names a shader that does not exist`); p.gpu = null; return undefined; }
    p.layout = layoutOf(p.bindings); p.uniformSize = p.bindings.find((b) => b.kind === GPU.BIND_UNIFORM)?.size ?? 0;
    p.color = FORMATS[p.colorFormat] ?? null; p.depth = p.depthFormat ? FORMATS[p.depthFormat] : null;
    const topology = TOPOLOGY[p.topology] || 'triangle-list';
    const desc = {
      layout: p.layout.pipeline,
      vertex: { module: vs.module, entryPoint: 'main', buffers: p.buffers.map((b, k) => ({ arrayStride: b.stride, stepMode: b.step ? 'instance' : 'vertex',
        attributes: p.attributes.filter((a) => a.buffer === k).map((a) => ({ shaderLocation: a.location, offset: a.offset, format: VERTEX_FORMATS[a.format] })) })) },
      fragment: { module: fs.module, entryPoint: 'main', constants: p.scale ? { pisco_scale: p.scale } : undefined, targets: [] },
      primitive: { topology, cullMode: ['none', 'front', 'back'][p.cull] || 'none', frontFace: p.frontFace ? 'cw' : 'ccw' },
    };
    // (the width of a strip's indices is the pipeline's: an indexed draw with the other is refused, and its pass with it)
    if (topology.endsWith('strip')) desc.primitive.stripIndexFormat = p.strip32 ? 'uint32' : 'uint16';
    if (p.color) {
      const t = { format: p.color, writeMask: p.writeMask & 15 };
      if (p.blend) t.blend = { color: { srcFactor: BLEND[p.blend.src] || 'one', dstFactor: BLEND[p.blend.dst] || 'zero', operation: BLEND_OP[p.blend.op] || 'add' },
        alpha: { srcFactor: BLEND[p.blend.srcA] || 'one', dstFactor: BLEND[p.blend.dstA] || 'zero', operation: BLEND_OP[p.blend.opA] || 'add' } };
      if (t.blend) for (const c of [t.blend.color, t.blend.alpha]) if (c.operation === 'min' || c.operation === 'max') { c.srcFactor = 'one'; c.dstFactor = 'one'; }
      desc.fragment.targets.push(t);
    }
    if (p.depth) {
      desc.depthStencil = { format: p.depth, depthWriteEnabled: !!p.depthWrite, depthCompare: COMPARE[p.depthCompare] || 'always' };
      if (p.stencil && p.depth.includes('stencil')) {
        const face = (f) => ({ compare: COMPARE[f.func] || 'always', failOp: STENCIL_OP[f.fail] || 'keep', depthFailOp: STENCIL_OP[f.depthFail] || 'keep', passOp: STENCIL_OP[f.pass] || 'keep' });
        Object.assign(desc.depthStencil, { stencilFront: face(p.stencil.front), stencilBack: face(p.stencil.back), stencilReadMask: p.stencil.readMask, stencilWriteMask: p.stencil.writeMask });
      }
      if (topology.startsWith('triangle')) Object.assign(desc.depthStencil, { depthBias: p.depthBias, depthBiasSlopeScale: p.slope });
    }
    p.desc = desc;
    if (before) return make(p, 'asked');
    line.push(p); next();
    return undefined;
  }
  // Pipelines asked of the device: `line` holds those whose record came and that nothing has asked for yet. `why`: the
  // counter it goes to (asked: a draw waits for it; scouted: ahead of its draw). One asked for ahead that is not made
  // when its draw comes is counted as asked after all: Direct3D 9 writes a new pipeline's record just before the
  // draw that needs it, and that draw waits as long as if nothing had been asked.
  const AHEAD = 6, line = []; let making = 0;
  function make(p, why) {
    if (p.promise) { if (why === 'asked' && p.why === 'scouted') { pipes.scouted--; pipes.asked++; p.why = 'asked'; } return p.promise; }
    making++; pipes.made++; pipes[why]++; p.why = why;
    const desc = p.desc; p.desc = null;
    return p.promise = device.createRenderPipelineAsync(desc).then((gpu) => { p.gpu = gpu; }, (e) => { p.gpu = null; pipes.failed++; log(`gpu: pipeline ${p.id}: ${e.message}`); }).then(() => { making--; next(); });
  }
  // (every pipeline whose record came is made: a replay times its frames without them, web/browser/replay.js)
  n.ready = async () => { while (making || line.some((p) => p.desc)) await new Promise((r) => setTimeout(r, 4)); };
  function next() { while (making < AHEAD && line.length) { const p = line.shift(); if (p.desc) make(p, 'scouted'); } }
  // The records after the one being run, as far as the app has written them: their shaders and pipelines are made now
  // (`early`: the places of those records, passed over when the ring comes to them), and the pipelines they draw with
  // are asked for. Ids of shaders and pipelines are never used again, so nothing before them can mean another. Not a
  // pipeline that takes the scale of the pass it is recorded in (`scaled`): that pass is not begun yet
  const early = new Set();
  const look = (op, at, place) => {
    if (op === GPU.R_SHADER) { shader(at); early.add(place); }
    else if (op === GPU.R_PIPELINE) { if (!shaders.get(g.u32[at / 4 + 2])?.scaled) { pipeline(at); early.add(place); } }
    else if (op === GPU.R_DRAW) { const p = pipelines.get(g.u32[at / 4]); if (p?.desc) make(p, 'scouted'); }
  };
  // a draw whose pipeline is not made: it waits, at most as long as the policy lets a frame, then is drawn or left out
  async function late(p, at) {
    make(p, 'asked');
    if (budget.waits()) {
      let timer = 0; const again = () => { ring.ahead(look); timer = setTimeout(again, 4); };   // (the app goes on writing meanwhile)
      again();
      try { await budget.wait(p.promise); } finally { clearTimeout(timer); }
      g.refresh();
    }
    if (p.gpu === undefined) { pipes.skipped++; skip('its pipeline not made yet'); } else draw(at);
  }
  // the resources of a draw's bindings, in the pipeline's order (null for the uniform block); the bind groups are
  // kept on the layout by the ids of what they bind (ids are never used again), and each is listed by every texture in
  // it (x.groups): it goes with the first of them that goes, whichever that is (forget)
  function bindGroup(p, items) {
    const l = p.layout, key = items.map((x) => x?.id ?? '').join(','), kept = l.groups.get(key);
    if (kept) return kept.bg;
    if (!arena.gpu) { arena.cpu = new Uint8Array(arena.size); arena.u32 = new Uint32Array(arena.cpu.buffer); arena.gpu = device.createBuffer({ size: arena.size, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }); }
    const entries = l.bindings.map((b, i) => ({ binding: b.binding, resource: b.kind === GPU.BIND_UNIFORM ? { buffer: arena.gpu, offset: 0, size: b.size }
      : b.kind === GPU.BIND_SAMPLER ? items[i].gpu : view(items[i], { format: items[i].format, dim: viewDim(b.kind), mip: 0, mips: items[i].mips }) }));
    const e = { groups: l.groups, key, bg: device.createBindGroup({ layout: l.group, entries }), textures: new Set(items.filter((x) => x && x.dim !== undefined)) }; n.bindGroups++;
    l.groups.set(key, e); for (const x of e.textures) (x.groups ??= new Set()).add(e);
    return e.bg;
  }
  const forget = (r) => { gone++; for (const e of r.groups ?? []) { e.groups.delete(e.key); for (const x of e.textures) x.groups.delete(e); } };

  // ---- passes ----
  const endPass = () => { if (pass) { pass.end(); pass = null; } };
  function applyViewport() {
    if (!pass || !viewport || !target) return;
    // (k: the target's scale, backend.js createResource: the records' rectangles are in the app's pixels)
    const k = target.color.scale || 1, W = Math.max(1, (target.color.width * k) >> target.mip), H = Math.max(1, (target.color.height * k) >> target.mip), v = viewport, clamp = (x, lo, hi) => Math.min(hi, Math.max(lo, x));
    const x = clamp(v.x * k, 0, W), y = clamp(v.y * k, 0, H), lo = clamp(v.minDepth, 0, 1);
    pass.setViewport(x, y, clamp(v.width * k, 0, W - x), clamp(v.height * k, 0, H - y), lo, clamp(v.maxDepth, lo, 1));
    const sx = clamp(v.scissor[0] * k, 0, W), sy = clamp(v.scissor[1] * k, 0, H);
    pass.setScissorRect(sx, sy, clamp(v.scissor[2] * k, 0, W - sx), clamp(v.scissor[3] * k, 0, H - sy));
  }
  // begins the pass on `target`: with the clears a GPU_R_PASS asked for, or (again, after a submit) loading everything
  function open(clear = {}) {
    enc ??= device.createCommandEncoder();
    const c = target.color, d = target.depth;
    const desc = { colorAttachments: [{ view: view(c, { format: c.format, dim: '2d', mip: target.mip }), loadOp: clear.clearColor ? 'clear' : 'load', clearValue: clear.clearColor ?? undefined, storeOp: 'store' }] };
    if (d) {
      desc.depthStencilAttachment = { view: view(d, { format: d.format, dim: '2d' }), depthLoadOp: clear.clearDepth != null ? 'clear' : 'load', depthClearValue: Math.min(1, Math.max(0, clear.clearDepth ?? 1)), depthStoreOp: 'store' };
      if (d.format.includes('stencil')) Object.assign(desc.depthStencilAttachment, { stencilLoadOp: clear.clearStencil != null ? 'clear' : 'load', stencilClearValue: clear.clearStencil ?? 0, stencilStoreOp: 'store' });
    }
    pass = enc.beginRenderPass(desc); current = null; vbSet.length = 0; ibSet = null; stencilRef = 0;
    used.add(c); if (d) used.add(d);
    applyViewport();
  }
  // A depth buffer drawn at another scale than the pass's target (a target that is not scaled, a level of a texture
  // with more, with the device's scaled depth buffer): WebGPU wants the two of one size, so the pass draws with a depth
  // texture of the buffer's own at the target's scale (d.alts). That is the same as long as what is drawn there starts
  // from a depth clear or does not test depth, as rt/windows-x86/d3d9_gpu.c's own part of a larger depth buffer is
  const depthAt = (d, k) => {
    if ((d.scale || 1) === k) return d;
    const m = d.alts ??= new Map(); let a = m.get(k);
    if (!a) {
      a = { id: d.id, dim: 2, format: d.format, width: d.width, height: d.height, depth: 1, mips: 1, samples: 1, scale: k, views: new Map(),
        gpu: device.createTexture({ size: { width: d.width * k, height: d.height * k }, format: d.format, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING }) };
      m.set(k, a); stats.scaled.depthAlts++;
      once(`gpu: depth buffer ${d.id} (drawn ${d.scale || 1}x) with a target drawn ${k}x: that target gets a depth texture of its own`);
    }
    return a;
  };
  function beginPass(at) {
    const p = readPass(g, at), c = res.get(p.color), d = p.depth ? res.get(p.depth) : null;
    endPass(); n.passes++;
    if (!c || c.dim === 0 || (p.depth && !d)) { target = null; skip('a pass on a target that does not exist'); return; }
    target = { color: c, mip: p.mip, depth: d && depthAt(d, c.scale || 1), depthOf: d };
    open(p);
  }
  // what was recorded goes to the GPU; the pass, if one was open, is begun again by the next draw
  function flush() {
    endPass();
    if (!enc) return;
    if (arena.used) { device.queue.writeBuffer(arena.gpu, 0, arena.cpu, 0, Math.ceil(arena.used / 4) * 4); sent('constants', Math.ceil(arena.used / 4) * 4); }
    device.queue.submit([enc.finish()]); n.submits++;
    enc = null; arena.used = 0; used.clear(); current = null; flushes++;
    if (retired.length) { const list = retired; retired = []; workDone().then(() => { for (const b of list) b.destroy(); }); }
  }

  // ---- writes ----
  function writeBuffer(at) {
    const w = g.u32, i = at / 4, r = res.get(w[i]), offset = w[i + 1], bytes = w[i + 2], mode = w[i + 3];
    if (!r || r.dim !== 0) return skip('a write to a buffer that does not exist');
    if (used.has(r)) {
      if (mode === GPU.WRITE_DISCARD) { retired.push(r.gpu); r.gpu = device.createBuffer({ size: r.gpu.size, usage: r.gpu.usage }); used.delete(r); n.renames++; renamed(); }
      else if (mode === GPU.WRITE_ORDERED) { flush(); n.orderedFlushes++; }
    }
    writeBuf(r.gpu, offset, new Uint8Array(g.buf, at + 16, bytes)); n.bufferWrites++; sent('records', bytes);
  }
  // A texture whose every texel a write gives, and which has none but those of level 0 (no other was written, nothing
  // draws into it): it gets new storage, as a buffer at GPU_WRITE_DISCARD, and the recorded draws keep the old. A video
  // drawn several times in a frame, a new picture each time, then neither submits nor ends the pass
  const replaces = (r, w, i) => r.dim === 2 && r.depth === 1 && r.samples <= 1 && !(r.flags & 7) && !r.backing && !r.levels && !w[i + 1] && !w[i + 2] && !w[i + 3] && w[i + 5] >= r.width && w[i + 6] >= r.height;
  let shared = true;
  function writeTexture(at) {
    const w = g.u32, i = at / 4, r = res.get(w[i]);
    if (!r || r.dim === 0) return skip('a write to a texture that does not exist');
    const width = w[i + 5], height = w[i + 6], depth = w[i + 7], pitch = w[i + 8];
    if (depth > 1) wroteTexture(r); else wroteTexture(r, w[i + 1], w[i + 4]);   // (counted: backend.js makes a copy of it in another format again after one)
    if ((r.scale || 1) > 1) return writeScaled(r, w[i + 2], w[i + 3], width, height, pitch, new Uint8Array(g.buf, at + 36, pitch * height));
    if (used.has(r)) {
      if (replaces(r, w, i)) { forget(r); retired.push(r.gpu); r.gpu = device.createTexture(r.made); r.views.clear(); used.delete(r); n.renames++; renamed(); }
      else { flush(); n.orderedFlushes++; }
    }
    if (w[i + 1]) r.levels = true;   // (more than level 0 was written)
    // (a block-compressed format's rows are rows of blocks: the record holds a quarter of pitch * height, and four
    // times that can reach past the ring and the memory's end)
    const rows = r.format.startsWith('bc') ? Math.ceil(height / 4) : height;
    const dst = { texture: r.gpu, mipLevel: w[i + 1], origin: { x: w[i + 2], y: w[i + 3], z: w[i + 4] } }, layout = { bytesPerRow: pitch, rowsPerImage: rows }, size = { width, height, depthOrArrayLayers: depth };
    const src = new Uint8Array(g.buf, at + 36, pitch * rows * depth); n.textureWrites++; sent('textures', src.length);
    if (shared) { try { device.queue.writeTexture(dst, src, layout, size); return; } catch { shared = false; } }
    device.queue.writeTexture(dst, src.slice(), layout, size);
  }

  // ---- a target drawn larger than the app made it (r.scale): its writes and read-backs are in the app's pixels ----
  // up: a texel the app wrote fills its scale x scale texels; down: a pixel read back is the average of its texels
  const scaleModule = device.createShaderModule({ code: `
struct S { origin: vec2f, scale: f32, pad: f32 };
@group(0) @binding(0) var t: texture_2d<f32>;
@group(0) @binding(1) var<uniform> s: S;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn up(@builtin(position) p: vec4f) -> @location(0) vec4f { return textureLoad(t, vec2i((p.xy - s.origin) / s.scale), 0); }
@fragment fn down(@builtin(position) p: vec4f) -> @location(0) vec4f {
  let k = i32(s.scale); let q = vec2i(p.xy) * k; var sum = vec4f(0);
  for (var y = 0; y < k; y++) { for (var x = 0; x < k; x++) { sum += textureLoad(t, q + vec2i(x, y), 0); } }
  return sum / f32(k * k);
}` });
  const scalePipes = new Map();
  const scalePipe = (entry, format) => { const key = `${entry}|${format}`; let p = scalePipes.get(key); if (!p) scalePipes.set(key, p = device.createRenderPipeline({ layout: 'auto', vertex: { module: scaleModule, entryPoint: 'vs' }, fragment: { module: scaleModule, entryPoint: entry, targets: [{ format }] }, primitive: { topology: 'triangle-list' } })); return p; };
  const scaleGroup = (pl, source, x, y, k) => {
    const ub = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }); device.queue.writeBuffer(ub, 0, new Float32Array([x, y, k, 0])); retired.push(ub);
    return device.createBindGroup({ layout: pl.getBindGroupLayout(0), entries: [{ binding: 0, resource: source }, { binding: 1, resource: { buffer: ub } }] });
  };
  // A write of the app's pixels (UpdateSurface, a locked back buffer, glDrawPixels' texture is not a target): into a
  // texture of their own size, then drawn into the target, in order with the passes recorded (no submit needed)
  function writeScaled(r, x, y, width, height, pitch, src) {
    if (r.format.startsWith('depth')) return skip('a write to a depth buffer drawn larger');
    const k = r.scale, st = device.createTexture({ size: { width, height }, format: r.format, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
    const dst = { texture: st }, layout = { bytesPerRow: pitch, rowsPerImage: height }, size = { width, height }; n.textureWrites++; sent('textures', src.length);
    if (shared) { try { device.queue.writeTexture(dst, src, layout, size); } catch { shared = false; } }
    if (!shared) device.queue.writeTexture(dst, src.slice(), layout, size);
    endPass(); enc ??= device.createCommandEncoder();
    const pl = scalePipe('up', r.format), p = enc.beginRenderPass({ colorAttachments: [{ view: view(r, { format: r.format, dim: '2d' }), loadOp: 'load', storeOp: 'store' }] });
    p.setPipeline(pl); p.setBindGroup(0, scaleGroup(pl, st.createView(), x * k, y * k, k)); p.setScissorRect(x * k, y * k, width * k, height * k); p.draw(3); p.end();
    used.add(r); retired.push(st); stats.scaled.writes++;
  }

  // a level of a texture back into guest memory: what was recorded runs first; the ring moves on once the bytes are there
  async function readTexture(at) {
    const w = g.u32, i = at / 4, r = res.get(w[i]), mip = w[i + 1], layer = w[i + 2], width = w[i + 3], height = w[i + 4], dstPitch = w[i + 5], dst = g.addr(w[i + 6], w[i + 7]);
    if (!r || r.dim !== 2) return skip('a read of a texture that does not exist');
    if ((r.scale || 1) > 1 && r.format.startsWith('depth')) return skip('a read of a depth buffer drawn larger');
    flush();
    const bpp = texelBytes(r.format), row = width * bpp, pitch = Math.ceil(row / 256) * 256;
    const rb = device.createBuffer({ size: pitch * height, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ }), e = device.createCommandEncoder();
    let from = { texture: r.gpu, mipLevel: mip, origin: { x: 0, y: 0, z: layer } }, small = null;
    if ((r.scale || 1) > 1) {   // (a target drawn larger: its pixels as the app has them, each the average of its texels)
      small = device.createTexture({ size: { width: r.width, height: r.height }, format: r.format, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
      const pl = scalePipe('down', r.format), p = e.beginRenderPass({ colorAttachments: [{ view: small.createView(), loadOp: 'clear', clearValue: [0, 0, 0, 0], storeOp: 'store' }] });
      p.setPipeline(pl); p.setBindGroup(0, scaleGroup(pl, view(r, { format: r.format, dim: '2d' }), 0, 0, r.scale)); p.draw(3); p.end();
      from = { texture: small }; stats.scaled.reads++;
    }
    e.copyTextureToBuffer(from, { buffer: rb, bytesPerRow: pitch }, { width, height });
    device.queue.submit([e.finish()]); n.submits++;
    const there = await answered(mapped(rb)); small?.destroy();
    if (!there) { rb.destroy(); return; }   // (a lost device: guest memory stays as it is)
    n.readbacks++;
    const src = new Uint8Array(rb.getMappedRange()); g.refresh();
    const n8 = Math.min(row, dstPitch);
    for (let y = 0; y < height; y++) new Uint8Array(g.buf, dst + y * dstPitch, n8).set(src.subarray(y * pitch, y * pitch + n8));
    rb.unmap(); rb.destroy();
  }

  // ---- draws ----
  // A draw is read from the ring's words where they are, and nothing is made for it that the draws before left: its
  // bind group is found by the ids of its bindings in a table on the pipeline's layout (bindEntry checks them and
  // makes the group when it is not there, or when a resource went since), its uniform block is copied word by word,
  // and what the pass already has (the pipeline, a vertex buffer at its offset, the index buffer) is not set again.
  function bindEntry(p, w, bAt) {
    const kinds = p.layout.kinds, ids = [], items = [], textures = [];
    for (let j = 0; j < kinds.length; j++) {
      const kind = kinds[j], id = w[bAt + j], x = kind === GPU.BIND_UNIFORM ? null : kind === GPU.BIND_SAMPLER ? samplers.get(id) : res.get(id);
      if (kind !== GPU.BIND_UNIFORM && (!x || (kind !== GPU.BIND_SAMPLER && x.dim === 0))) { skip('a binding is missing'); return null; }
      ids.push(id); items.push(x); if (x && kind !== GPU.BIND_SAMPLER) textures.push(x);
    }
    return { ids, bg: bindGroup(p, items), textures, usedAt: -1, h: 0 };
  }
  // The table of a layout was too small for what the scene binds: a draw put out an entry that was still good (two
  // textures whose ids are the table's size apart, drawn in turn, did so at every draw; so did most draws of a scene
  // with hundreds of textures). Twice the size, the entries at their new places; 4,096 at most. Not for two draws
  // whose ids have one hash: no size parts them (they miss in turn, and each finds its group by the layout's Map).
  // The entries are good as long as no resource went: when one did (`gone` is not the table's), the next draw of the
  // layout begins an empty table of the same size, so a group of a texture that went is not held by the table
  function growTable(l) {
    const old = l.table; l.mask = 2 * old.length - 1; l.table = new Array(2 * old.length);
    for (const e of old) if (e !== undefined) l.table[e.h & l.mask] = e;
  }
  function draw(at) {
    const w = g.u32, i = at / 4, p = pipelines.get(w[i]);
    if (!p?.gpu) return p && p.gpu === undefined ? late(p, at) : skip('no pipeline');
    if (!target) return skip('no pass');
    if (p.color !== target.color.format || p.depth !== (target.depth?.format ?? null)) return skip('the pipeline is for other target formats');
    const flags = w[i + 1], nvb = w[i + 9], nb = w[i + 10], uniformBytes = w[i + 11], l = p.layout, nk = l.kinds.length;
    const vbAt = i + GPU.DRAW_WORDS, bAt = vbAt + 2 * nvb, uniforms = bAt + nb;   // (words: the buffers, the bindings, the uniform block)
    if (nb < nk) return skip('a binding is missing');
    let h = 0; for (let j = 0; j < nk; j++) h = (Math.imul(h, 31) + w[bAt + j]) | 0;
    if (l.gone !== gone) { l.table = new Array(l.table.length); l.gone = gone; }
    let e = l.table[h & l.mask], hit = e !== undefined;
    for (let j = 0; hit && j < nk; j++) hit = e.ids[j] === w[bAt + j];
    if (!hit) {
      const out = e; e = bindEntry(p, w, bAt); if (!e) return undefined;
      e.h = h; n.bindMisses++;
      if (out !== undefined && out.h !== h && l.table.length < 4096) growTable(l);
      l.table[h & l.mask] = e;
    }
    for (let j = 0; j < e.textures.length; j++) if (e.textures[j] === target.color || e.textures[j] === target.depthOf) return skip('a draw samples its own target');
    if (nvb !== p.buffers.length) return skip('a buffer is missing');
    for (let s = 0; s < nvb; s++) { const b = vbs[s] = res.get(w[vbAt + 2 * s]); if (!b || b.dim !== 0) return skip('a buffer is missing'); }
    const ib = flags & GPU.DRAW_INDEXED ? res.get(w[i + 7]) : null;
    if ((flags & GPU.DRAW_INDEXED) && (!ib || ib.dim !== 0)) return skip('a buffer is missing');
    const size = Math.max(uniformBytes, p.uniformSize);
    let off = Math.ceil(arena.used / align) * align;
    if (off + size > arena.size) { flush(); off = 0; }
    if (!pass) open();
    const a32 = arena.u32, o = off >> 2, nw = uniformBytes >> 2;
    for (let j = 0; j < nw; j++) a32[o + j] = w[uniforms + j];
    if (uniformBytes & 3) arena.cpu.set(g.u8.subarray(4 * (uniforms + nw), 4 * uniforms + uniformBytes), off + 4 * nw);
    arena.used = off + size;
    if (current !== p) { pass.setPipeline(p.gpu); current = p; }
    if (p.stencil !== null) { const ref = (flags >>> GPU.DRAW_STENCIL_REF_SHIFT) & 255; if (ref !== stencilRef) pass.setStencilReference(stencilRef = ref); }
    dyn[0] = off; pass.setBindGroup(0, e.bg, dyn, 0, 1);
    if (e.usedAt !== flushes) { for (let j = 0; j < e.textures.length; j++) used.add(e.textures[j]); e.usedAt = flushes; }
    for (let s = 0; s < nvb; s++) {
      const b = vbs[s], bo = w[vbAt + 2 * s + 1];
      if (vbSet[s] !== b.gpu || vbOff[s] !== bo) { pass.setVertexBuffer(s, b.gpu, bo); vbSet[s] = b.gpu; vbOff[s] = bo; used.add(b); }
    }
    n.draws++;
    if (ib) {
      const io = w[i + 8], wide = (flags & GPU.DRAW_INDEX32) !== 0;
      if (ibSet !== ib.gpu || ibOff !== io || ib32 !== wide) { pass.setIndexBuffer(ib.gpu, wide ? 'uint32' : 'uint16', io); ibSet = ib.gpu; ibOff = io; ib32 = wide; used.add(ib); }
      pass.drawIndexed(w[i + 2], w[i + 3], w[i + 4], w[i + 5] | 0, w[i + 6]);
    } else pass.draw(w[i + 2], w[i + 3], w[i + 4], w[i + 6]);
    return undefined;
  }
  // The draw as it was before (`before`: SW_GPU_DRAWS=before, docs/rendering.md#the-switch): the record read into an
  // object, the bind group found by a string key, the bytes copied, and everything set again for each draw
  function drawBefore(at) {
    const d = readDraw(g, at), p = pipelines.get(d.pipeline);
    if (!p?.gpu) return skip('no pipeline');
    if (!target) return skip('no pass');
    if (p.color !== target.color.format || p.depth !== (target.depth?.format ?? null)) return skip('the pipeline is for other target formats');
    const items = p.bindings.map((b, i) => (b.kind === GPU.BIND_UNIFORM ? null : b.kind === GPU.BIND_SAMPLER ? samplers.get(d.bindings[i]) : res.get(d.bindings[i])));
    for (let i = 0; i < items.length; i++) {
      const kind = p.bindings[i].kind;
      if (kind === GPU.BIND_UNIFORM) continue;
      if (!items[i] || (kind !== GPU.BIND_SAMPLER && items[i].dim === 0)) return skip('a binding is missing');
      if (kind !== GPU.BIND_SAMPLER && (items[i] === target.color || items[i] === target.depthOf)) return skip('a draw samples its own target');
    }
    const buffers = d.vertexBuffers.map(([id]) => res.get(id)), ib = d.indexed ? res.get(d.indexBuffer) : null;
    if (buffers.length !== p.buffers.length || buffers.some((b) => !b || b.dim !== 0) || (d.indexed && (!ib || ib.dim !== 0))) return skip('a buffer is missing');
    const size = Math.max(d.uniformBytes, p.uniformSize);
    let off = Math.ceil(arena.used / align) * align;
    if (arena.gpu && off + size > arena.size) { flush(); off = 0; }
    const bg = bindGroup(p, items);
    if (!pass) open();
    g.refresh(); arena.cpu.set(g.u8.subarray(d.uniforms, d.uniforms + d.uniformBytes), off); arena.used = off + size;
    if (current !== p) { pass.setPipeline(p.gpu); current = p; }
    if (p.stencil) pass.setStencilReference(stencilRef = d.stencilRef);
    pass.setBindGroup(0, bg, [off]);
    for (let i = 0; i < items.length; i++) if (items[i] && p.bindings[i].kind !== GPU.BIND_SAMPLER) used.add(items[i]);
    for (let s = 0; s < buffers.length; s++) { pass.setVertexBuffer(s, buffers[s].gpu, d.vertexBuffers[s][1]); used.add(buffers[s]); }
    n.draws++;
    if (d.indexed) { pass.setIndexBuffer(ib.gpu, d.index32 ? 'uint32' : 'uint16', d.indexOffset); used.add(ib); pass.drawIndexed(d.count, d.instances, d.first, d.baseVertex, d.firstInstance); }
    else pass.draw(d.count, d.instances, d.first, d.firstInstance);
    return undefined;
  }

  return {
    // one record; a promise for the ones that have to finish before the next
    handle(op, at) {
      switch (op) {
      case GPU.R_SHADER: return early.delete(ring.at) ? undefined : shader(at);
      case GPU.R_PIPELINE: return early.delete(ring.at) ? undefined : pipeline(at);
      case GPU.R_SAMPLER: sampler(at); break;
      case GPU.R_WRITE_BUFFER: writeBuffer(at); break;
      case GPU.R_WRITE_TEXTURE: writeTexture(at); break;
      case GPU.R_PASS: beginPass(at); break;
      case GPU.R_VIEWPORT: viewport = readViewport(g, at); applyViewport(); break;
      case GPU.R_DRAW: if (before) { drawBefore(at); break; } return draw(at);   // (a promise only while its pipeline is made)
      case GPU.R_READ_TEXTURE: return readTexture(at);
      default: break;
      }
      return undefined;
    },
    flush,
    // a resource is being destroyed: true if what was recorded still needs it (it then goes once that is submitted)
    retire(r) {
      if (r.dim !== 0) forget(r);   // (a texture: a bind group found by its id is no longer right; a buffer is in none)
      if (target && (target.color === r || target.depthOf === r)) { endPass(); target = null; }
      if (r.alts) { for (const a of r.alts.values()) retired.push(a.gpu); r.alts = null; }   // (gone once what was recorded is submitted)
      if (!used.has(r)) return false;
      retired.push(r.gpu); used.delete(r); return true;
    },
  };
}
