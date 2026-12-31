// SPDX-License-Identifier: GPL-2.0-or-later
// WebGPU in Node for the native host (docs/native-host.md): the objects the GPU back end (backend.js) uses, over wgpu
// (crates/native-gpu, a Node add-on: tools/build-native-gpu.sh). What a browser does not have is here too: acceleration
// structures (createBlas, createTlas, buildAccelerationStructures, a binding { accelerationStructure: {} }), for WGSL
// with `enable wgpu_ray_query;`. device.rays says whether they work.
//
// An object is a number on the other side (id). A command encoder writes words (commands.rs reads them) and the submit
// hands them over at once, so a draw costs no call. What a list of commands names is kept until it was submitted (refs);
// an object nobody holds any more is let go there when the garbage collector says so.
import fs from 'node:fs'; import path from 'node:path'; import { addon, addonPath } from './addon.mjs'; import { keepForContinuing } from './native-wgsl.js';

export const FLAGS = {
  GPUBufferUsage: { MAP_READ: 1, MAP_WRITE: 2, COPY_SRC: 4, COPY_DST: 8, INDEX: 16, VERTEX: 32, UNIFORM: 64, STORAGE: 128, INDIRECT: 256, QUERY_RESOLVE: 512, BLAS_INPUT: 1024 },
  GPUTextureUsage: { COPY_SRC: 1, COPY_DST: 2, TEXTURE_BINDING: 4, STORAGE_BINDING: 8, RENDER_ATTACHMENT: 16 },
  GPUMapMode: { READ: 1, WRITE: 2 }, GPUShaderStage: { VERTEX: 1, FRAGMENT: 2, COMPUTE: 4 }, GPUColorWrite: { RED: 1, GREEN: 2, BLUE: 4, ALPHA: 8, ALL: 15 },
};
export const RAYS = 'wgpu-ray-query';   // (the feature's name there)
// (wgpu takes an instance's record, its place in the hit groups' table, on a device with ray tracing pipelines only. None is made: rays-join.js)
export const RECORDS = 'wgpu-ray-tracing-pipelines';
const NATIVE = ['texture-component-swizzle', 'wgpu-multiview', 'wgpu-clear-texture', 'wgpu-shader-i16', 'subgroups', 'wgpu-shader-int64', 'wgpu-shader-int64-atomic-min-max', 'wgpu-shader-int64-atomic-all-ops', 'wgpu-texture-int64-atomic', 'wgpu-texture-atomic'];   // (and what else no page asks for: 16-bit integers; waves; 64-bit integers and atomics; a pass into several layers at once)
// SW_GPU_LOAD: how busy the GPU and the add-on's thread are (crates/native-gpu/src/load.rs); 2: by pipeline too
const LOAD = Math.max(0, +process.env.SW_GPU_LOAD || 0); if (LOAD) NATIVE.push('timestamp-query', 'wgpu-timestamp-query-inside-encoders', 'wgpu-timestamp-query-inside-passes');
const ALL = 0xFFFFFFFF;

// What makes SPIR-V of DXIL, a library beside the add-on (tools/build-native-gpu.sh; crates/native-gpu/src/translate.rs)
export const dxilPath = () => path.join(path.dirname(addonPath()), `pisco-dxil.${{ win32: 'dll', darwin: 'dylib' }[process.platform] ?? 'so'}`);
// Microsoft's shader compiler, beside the add-on (tools/build-native-gpu.sh windows)
const dxcPath = () => { const p = path.join(path.dirname(addonPath()), 'dxcompiler.dll'); return process.platform === 'win32' && fs.existsSync(p) ? p : undefined; };

// ---- the words of a command encoder ----
class Words {
  constructor() { this.n = 0; this.room(4096); }
  room(n) { const old = this.u; this.u = new Uint32Array(n); if (old) this.u.set(old); this.f = new Float32Array(this.u.buffer); this.v = new DataView(this.u.buffer); }
  need(k) { if (this.n + k > this.u.length) this.room(Math.max(this.u.length * 2, this.n + k)); }
  put(...a) { this.need(a.length); const u = this.u; let n = this.n; for (let i = 0; i < a.length; i++) u[n++] = a[i]; this.n = n; }
  float(x) { this.need(1); this.f[this.n++] = x; }
  long(x) { this.need(2); this.u[this.n++] = x >>> 0; this.u[this.n++] = Math.floor(x / 4294967296); }
  double(x) { this.need(2); this.v.setFloat64(4 * this.n, x, true); this.n += 2; }
}
const OP = { COPY_BB: 1, COPY_BT: 2, COPY_TB: 3, COPY_TT: 4, CLEAR: 5, RESOLVE: 6, RENDER: 7, COMPUTE: 8, BUILD: 9, STORED: 10, END: 20, PIPELINE: 21, GROUP: 22, VB: 23, IB: 24, VIEWPORT: 25, SCISSOR: 26, BLEND: 27, STENCIL: 28,
  DRAW: 29, DRAW_INDEXED: 30, DRAW_INDIRECT: 31, DRAW_INDEXED_INDIRECT: 32, QUERY: 33, QUERY_END: 34, DISPATCH: 35, DISPATCH_INDIRECT: 36, ORDER: 37 };
const ASPECT = { all: 0, 'stencil-only': 1, 'depth-only': 2 };
const extent = (s) => (typeof s === 'number' ? [s, 1, 1] : Array.isArray(s) ? [s[0], s[1] ?? 1, s[2] ?? 1] : [s.width, s.height ?? 1, s.depthOrArrayLayers ?? 1]);
const origin = (o) => (!o ? [0, 0, 0] : Array.isArray(o) ? [o[0] ?? 0, o[1] ?? 0, o[2] ?? 0] : [o.x ?? 0, o.y ?? 0, o.z ?? 0]);
const rgba = (c) => (!c ? [0, 0, 0, 0] : Array.isArray(c) || ArrayBuffer.isView(c) ? c : [c.r, c.g, c.b, c.a]);
const bytesOf = (d, at = 0, n = undefined) => {   // (WebGPU counts a typed array's offset and size in its elements)
  if (!ArrayBuffer.isView(d)) return new Uint8Array(d, at, n ?? d.byteLength - at);
  const e = d.BYTES_PER_ELEMENT ?? 1; return new Uint8Array(d.buffer, d.byteOffset + at * e, n === undefined ? d.byteLength - at * e : n * e);
};

class Thing { constructor(device, label) { this.device = device; this.id = device.newId(this); this.label = label ?? ''; } }

class GPUBuffer extends Thing {
  constructor(device, d) {
    super(device, d.label); this.size = d.size; this.usage = d.usage; this.mapState = d.mappedAtCreation ? 'mapped' : 'unmapped'; this.ranges = []; this.write = !!d.mappedAtCreation;
    device.native.buffer(this.id, d.size, d.usage, !!d.mappedAtCreation, this.label);
  }
  mapAsync(mode, at = 0, size = this.size - at) {
    this.mapState = 'pending'; this.write = mode === FLAGS.GPUMapMode.WRITE;
    return this.device.answer('mapped', this.id, () => this.device.native.map(this.id, this.write, at, size)).then(() => { this.mapState = 'mapped'; }, (e) => { this.mapState = 'unmapped'; throw e; });
  }
  getMappedRange(at = 0, size = this.size - at) {
    // (a buffer mapped again and again to be written has one array for all of it: the other side has read it by the time the
    // buffer is mapped again)
    const whole = this.write && !at && size === this.size && this.usage & FLAGS.GPUBufferUsage.MAP_WRITE, b = whole ? this.kept ??= new ArrayBuffer(size) : new ArrayBuffer(size);
    if (this.write) this.ranges.push([at, b]); else this.device.native.read(this.id, at, new Uint8Array(b));
    return b;
  }
  // n: how many bytes of it were written, from its start, where the caller knows (uploads.js)
  unmap(n = Infinity) {
    if (this.mapState !== 'mapped') return;
    for (const [at, b] of this.ranges) this.device.native.fill(this.id, at, new Uint8Array(b, 0, Math.min(b.byteLength, n)));
    this.ranges = []; this.mapState = 'unmapped'; this.device.native.unmap(this.id);
  }
  destroy() { this.ranges = []; this.mapState = 'unmapped'; this.device.native.destroy(this.id); }
}
class GPUTexture extends Thing {
  constructor(device, d) {
    super(device, d.label); [this.width, this.height, this.depthOrArrayLayers] = extent(d.size); this.format = d.format; this.usage = d.usage;
    this.mipLevelCount = d.mipLevelCount ?? 1; this.sampleCount = d.sampleCount ?? 1; this.dimension = d.dimension ?? '2d';
    device.native.create('texture', this.id, JSON.stringify(d.wide ? { ...d, id: this.id } : d));
  }
  createView(d = {}) { return new GPUTextureView(this.device, this, d); }
  destroy() { this.device.native.destroy(this.id); }
}
class GPUTextureView extends Thing { constructor(device, texture, d) { super(device, d.label); this.texture = texture; device.native.create('view', this.id, JSON.stringify({ ...d, texture: texture.id })); } }
class Made extends Thing { constructor(device, kind, d) { super(device, d?.label); device.native.create(kind, this.id, JSON.stringify(d ?? {})); } }
class GPUShaderModule extends Thing {
  constructor(device, d) { super(device, d.label); device.native.shader(this.id, device.adapterInfo.backend === 'vulkan' ? d.code : keepForContinuing(d.code), this.label); }
  async getCompilationInfo() { return { messages: JSON.parse(this.device.native.shaderInfo(this.id)) }; }
}
class GroupLayout extends Thing {}
class Pipeline extends Thing {
  constructor(device, d) { super(device, d.label); this.layouts = []; }
  getBindGroupLayout(i) { let l = this.layouts[i]; if (!l) { l = this.layouts[i] = new GroupLayout(this.device, ''); this.device.native.pipelineLayout(l.id, this.id, i); } return l; }
}
const stageOf = (s) => s && { ...s, module: s.module.id, buffers: s.buffers && [...s.buffers], targets: s.targets && [...s.targets] };
const pipelineOf = (d) => JSON.stringify({ ...d, layout: typeof d.layout === 'object' && d.layout ? d.layout.id : null, vertex: stageOf(d.vertex), fragment: stageOf(d.fragment), compute: stageOf(d.compute) });

// ---- encoders ----
class Pass {
  constructor(enc) { this.enc = enc; this.w = enc.words; this.refs = enc.refs; }
  setPipeline(p) { this.refs.push(p); this.w.put(OP.PIPELINE, p.id); }
  setBindGroup(i, g, offsets, start = 0, n = offsets?.length ?? 0) {
    if (g) this.refs.push(g);
    const w = this.w; w.put(OP.GROUP, i, g ? g.id : 0, n); for (let k = 0; k < n; k++) w.put(offsets[start + k]);
  }
  end() { this.w.put(OP.END); this.enc.open = false; }
  pushDebugGroup() {} popDebugGroup() {} insertDebugMarker() {}
}
class RenderPass extends Pass {
  constructor(enc, from) { super(enc); this.from = from; }
  cancel() { this.w.n = this.from; this.enc.open = false; }   // (as if it had not begun: its clears are not made)
  buffer(op, a, b, at, size) { this.refs.push(b); this.w.put(op, a, b.id); this.w.long(at); this.w.long(size); }
  setVertexBuffer(slot, b, at = 0, size = 0) { if (b) this.buffer(OP.VB, slot, b, at, size); else this.w.put(OP.VB, slot, 0, 0, 0, 0, 0); }
  setIndexBuffer(b, format, at = 0, size = 0) { this.refs.push(b); this.w.put(OP.IB, b.id, format === 'uint32' ? 1 : 0); this.w.long(at); this.w.long(size); }
  setViewport(...a) { this.w.put(OP.VIEWPORT); for (let i = 0; i < 6; i++) this.w.float(a[i]); }
  setScissorRect(x, y, w, h) { this.w.put(OP.SCISSOR, x, y, w, h); }
  setBlendConstant(c) { this.w.put(OP.BLEND); for (const x of rgba(c)) this.w.double(x); }
  setStencilReference(n) { this.w.put(OP.STENCIL, n); }
  draw(n, instances = 1, first = 0, firstInstance = 0) { this.w.put(OP.DRAW, n, instances, first, firstInstance); }
  drawIndexed(n, instances = 1, first = 0, base = 0, firstInstance = 0) { this.w.put(OP.DRAW_INDEXED, n, instances, first, base, firstInstance); }
  drawIndirect(b, at) { this.refs.push(b); this.w.put(OP.DRAW_INDIRECT, b.id); this.w.long(at); }
  drawIndexedIndirect(b, at) { this.refs.push(b); this.w.put(OP.DRAW_INDEXED_INDIRECT, b.id); this.w.long(at); }
  beginOcclusionQuery(i) { this.w.put(OP.QUERY, i); }
  endOcclusionQuery() { this.w.put(OP.QUERY_END); }
}
class ComputePass extends Pass {
  /** The dispatches that follow wait for those before */
  wait() { this.w.put(OP.ORDER); }
  dispatchWorkgroups(x, y = 1, z = 1) { this.w.put(OP.DISPATCH, x, y, z); }
  dispatchWorkgroupsIndirect(b, at) { this.refs.push(b); this.w.put(OP.DISPATCH_INDIRECT, b.id); this.w.long(at); }
}
class Encoder {
  constructor(device) { this.device = device; this.words = device.spare.pop() ?? new Words(); this.words.n = 0; this.refs = []; this.open = false; }
  times(t) { if (t) this.refs.push(t.querySet); this.words.put(t ? t.querySet.id : 0, t?.beginningOfPassWriteIndex ?? ALL, t?.endOfPassWriteIndex ?? ALL); }
  beginRenderPass(d) {
    const from = this.words.n, w = this.words, colors = d.colorAttachments ?? [], z = d.depthStencilAttachment, view = (v) => { if (!v) return 0; const x = v instanceof GPUTexture ? v.createView() : v; this.refs.push(x); return x.id; };
    w.put(OP.RENDER, colors.length);
    for (const c of colors) { w.put(view(c?.view), c?.depthSlice ?? ALL, view(c?.resolveTarget), c?.loadOp === 'load' ? 1 : 2, c?.storeOp === 'discard' ? 0 : 1); for (const x of rgba(c?.clearValue)) w.double(x); }
    w.put(view(z?.view), !z?.depthLoadOp ? 0 : z.depthLoadOp === 'load' ? 1 : 2, z?.depthStoreOp === 'discard' ? 0 : 1); w.float(z?.depthClearValue ?? 0);
    w.put(!z?.stencilLoadOp ? 0 : z.stencilLoadOp === 'load' ? 1 : 2, z?.stencilStoreOp === 'discard' ? 0 : 1, z?.stencilClearValue ?? 0);
    if (d.occlusionQuerySet) this.refs.push(d.occlusionQuerySet);
    w.put(d.occlusionQuerySet?.id ?? 0); this.times(d.timestampWrites); w.put(d.views ?? 0); this.open = true; return new RenderPass(this, from);
  }
  /** These textures' words of 64 bits are for the passes that follow (twins.rs) */
  stored(textures) { this.words.put(OP.STORED, textures.length); for (const t of textures) { this.refs.push(t); this.words.put(t.id); } }
  // (free: its dispatches run side by side, whatever they write, but where it is told to have them wait: order.rs)
  beginComputePass(d) { this.words.put(OP.COMPUTE, d?.free ? 1 : 0); this.times(d?.timestampWrites); this.open = true; return new ComputePass(this); }
  copyBufferToBuffer(s, sa, d, da, n) {
    if (typeof sa === 'object') [d, sa, da, n] = [sa, 0, 0, d];   // (source, destination[, size])
    this.refs.push(s, d); const w = this.words; w.put(OP.COPY_BB, s.id); w.long(sa); w.put(d.id); w.long(da); w.long(n ?? s.size - sa);
  }
  tex(t) { this.refs.push(t.texture); this.words.put(t.texture.id, t.mipLevel ?? 0, ASPECT[t.aspect ?? 'all'], ...origin(t.origin)); }
  buf(b) { this.refs.push(b.buffer); this.words.put(b.buffer.id); this.words.long(b.offset ?? 0); this.words.put(b.bytesPerRow ?? 0, b.rowsPerImage ?? 0); }
  copyBufferToTexture(s, d, n) { this.words.put(OP.COPY_BT); this.buf(s); this.tex(d); this.words.put(...extent(n)); }
  copyTextureToBuffer(s, d, n) { this.words.put(OP.COPY_TB); this.tex(s); this.buf(d); this.words.put(...extent(n)); }
  copyTextureToTexture(s, d, n) { this.words.put(OP.COPY_TT); this.tex(s); this.tex(d); this.words.put(...extent(n)); }
  clearBuffer(b, at = 0, n = 0) { this.refs.push(b); this.words.put(OP.CLEAR, b.id); this.words.long(at); this.words.long(n); }
  resolveQuerySet(q, first, n, b, at) { this.refs.push(q, b); this.words.put(OP.RESOLVE, q.id, first, n, b.id); this.words.long(at); }
  // blases: [{ blas, geometries: [{ vertexBuffer, firstVertex, vertexStride, indexBuffer, firstIndex, transformBuffer, transformOffset }] }];
  // tlases: [{ tlas, instances: [null | { blas, transform (12 numbers, three rows of four), customData, mask, record, flags }] }]
  // (flags: 1 the front face is counter-clockwise, 2 opaque, 4 not opaque, whatever the geometry says)
  buildAccelerationStructures(blases, tlases = []) {
    const w = this.words; w.put(OP.BUILD, blases.length);
    for (const { blas, geometries } of blases) {
      this.refs.push(blas); w.put(blas.id, geometries.length);
      for (const g of geometries) {
        for (const b of [g.vertexBuffer, g.indexBuffer, g.transformBuffer]) if (b) this.refs.push(b);
        w.put(g.vertexBuffer.id, g.firstVertex ?? 0, g.vertexStride, g.indexBuffer?.id ?? 0, g.firstIndex ?? 0, g.transformBuffer?.id ?? 0); w.long(g.transformOffset ?? 0);
      }
    }
    w.put(tlases.length);
    for (const { tlas, instances } of tlases) {
      this.refs.push(tlas); w.put(tlas.id, instances.length); tlas.holds = instances.map((i) => i?.blas);
      for (const i of instances) { if (i) this.refs.push(i.blas); w.put(i ? i.blas.id : 0, i?.customData ?? 0, i?.mask ?? 255, i?.record ?? 0, i?.flags ?? 0); for (let k = 0; k < 12; k++) w.float(i ? i.transform[k] : 0); }
    }
  }
  pushDebugGroup() {} popDebugGroup() {} insertDebugMarker() {}
  finish() { if (this.open) throw new Error('native gpu: an encoder finished inside a pass'); return this; }
}

class GPUQueue {
  constructor(device) { this.device = device; this.all = new Uint32Array(65536); }
  // (many at once, uploads.js: four numbers each, the buffer's, where in it, where in the bytes, how many)
  writeBuffers(to, bytes) { this.device.native.writeBuffers(to, bytes); }
  writeBuffer(b, at, data, from, size) { const d = bytesOf(data, from, size); if (d.byteLength) this.device.native.writeBuffer(b.id, at, d); }
  writeTexture(dst, data, layout, size) {
    this.device.native.writeTexture(Float64Array.of(dst.texture.id, dst.mipLevel ?? 0, ASPECT[dst.aspect ?? 'all'], ...origin(dst.origin), layout.offset ?? 0, layout.bytesPerRow ?? 0, layout.rowsPerImage ?? 0, ...extent(size)), bytesOf(data));
  }
  // soon: line.rs
  submit(list, soon = false) {
    const d = this.device; let n = 0; for (const e of list) n += e.words.n + 1;
    if (this.all.length < n) this.all = new Uint32Array(2 * n);
    let at = 0; for (const e of list) { this.all[at++] = e.words.n; this.all.set(e.words.u.subarray(0, e.words.n), at); at += e.words.n; }
    d.native.submit(this.all.subarray(0, n), soon);
    for (const e of list) { e.refs.length = 0; if (d.spare.length < 16) d.spare.push(e.words); e.words = null; }
    d.letGo();
  }
  onSubmittedWorkDone() { const id = this.device.nextDone = (this.device.nextDone + 1) % 0x7FFFFFFF; return this.device.answer('done', id, () => this.device.native.done(id)); }
}

class GPUDevice {
  constructor(native, about) {
    this.native = native; this.features = new Set(about.features); this.readWrite = new Set(about.readWrite); this.filters16 = about.filters16; this.volumes = about.volumes; this.orders = !!about.orders;   // (orders: a pass's dispatches side by side, order.rs)
    this.answersDue = 96;   // (lists whose answers are owed at once, at most: a frame of Unreal Engine's is about 90 lists, and with 16 the reader waited for them, docs/native-host.md)
    // (atomics on textures, which no page has: of words of 32 bits, and of 64, twins.rs)
    this.naga = true; this.atomics = this.features.has('wgpu-texture-atomic'); this.atomics64 = this.features.has('wgpu-texture-int64-atomic') && about.backend === 'vulkan'; this.views = this.features.has('wgpu-multiview') ? Math.min(31, about.limits.maxMultiviewViewCount ?? 0) : 0; this.limits = about.limits; this.adapterInfo = infoOf(about); this.rays = this.features.has(RAYS); this.waves = about.waves;   // (waves: the threads of one, at least and at most)
    this.free = []; this.top = 1; this.gone = []; this.waiting = new Map(); this.nextDone = 0; this.nextScope = 0; this.spare = []; this.onuncapturederror = null; this.lost = new Promise((r) => { this.sayLost = r; });
    this.named = LOAD > 1 ? new Map() : null; this.registry = new FinalizationRegistry((id) => { this.gone.push(id); }); this.queue = new GPUQueue(this);
  }
  newId(o) { const id = this.free.pop() ?? this.top++; this.registry.register(o, id); return id; }
  letGo() { if (this.gone.length) { const ids = this.gone; this.gone = []; this.native.forget(Uint32Array.from(ids)); for (const id of ids) this.free.push(id); } }
  // what the other side says later, by what it is and its number. A device that is lost says no more: wgpu keeps to itself the
  // maps it could not wait for. So what waits is answered here, once the loss is said, and what is asked after it at once, as
  // WebGPU has it: bytes and work do not come, a pipeline is there and of no use, an error scope took nothing
  static ends(what, w) { if (what === 'mapped' || what === 'done') w.reject(new Error('the device is lost')); else w.resolve(null); }
  answer(what, id, ask) { if (this.over) return new Promise((resolve, reject) => GPUDevice.ends(what, { resolve, reject })); const p = new Promise((resolve, reject) => { this.waiting.set(`${what} ${id}`, { resolve, reject }); }); this.stay(1); try { ask(); } catch (e) { this.waiting.delete(`${what} ${id}`); this.stay(-1); throw e; } return p; }
  // (Node ends when nothing is left to do: while an answer is due, there is)
  stay(n) { this.due = (this.due ?? 0) + n; if (this.due && !this.timer) this.timer = setInterval(() => {}, 1 << 30); else if (!this.due && this.timer) { clearInterval(this.timer); this.timer = null; } }
  // (an error after the loss is not counted: bytes for a lost device have no staging buffer. A page's device says none then)
  heard(events) {
    for (const e of events) {
      if (e.what === 'error' && this.over) continue;
      if (e.what === 'error') { if (this.onuncapturederror) this.onuncapturederror({ error: { message: e.message } }); else console.error(`gpu: ${e.message}`); continue; }
      if (e.what === 'lost') {
        this.over = true; this.sayLost({ reason: e.why, message: e.message });
        for (const [k, w] of this.waiting) { this.stay(-1); GPUDevice.ends(k.split(' ')[0], w); }
        this.waiting.clear(); continue;
      }
      if (e.what === 'made') this.native.place();
      const k = `${e.what} ${e.id}`, w = this.waiting.get(k); if (!w) continue;   // (answered when the device was lost)
      this.waiting.delete(k); this.stay(-1);
      if (e.error) w.reject(new Error(e.error)); else w.resolve(e.message);
    }
  }
  createBuffer(d) { return new GPUBuffer(this, d); }
  createTexture(d) { return new GPUTexture(this, d); }
  createSampler(d) { return new Made(this, 'sampler', d); }
  createShaderModule(d) { return new GPUShaderModule(this, d); }
  createQuerySet(d) { const q = new Made(this, 'queries', d); q.count = d.count; q.type = d.type; q.destroy = () => this.native.destroy(q.id); return q; }
  createBindGroupLayout(d) { return new Made(this, 'groupLayout', d); }
  createPipelineLayout(d) { return new Made(this, 'layout', { ...d, bindGroupLayouts: d.bindGroupLayouts.map((l) => l?.id ?? null) }); }
  createBindGroup(d) {
    const g = new Thing(this, d.label), a = new Float64Array(5 * d.entries.length); let n = 0;
    for (const { binding, resource: r } of d.entries) {
      const b = r instanceof GPUBuffer ? { buffer: r } : r.buffer instanceof GPUBuffer ? r : null, v = r instanceof GPUTexture ? r.createView() : r;
      a.set(b ? [binding, 0, b.buffer.id, b.offset ?? 0, b.size ?? 0] : [binding, v instanceof GPUTextureView ? 1 : v.top ? 3 : 2, v.id, 0, 0], n); n += 5;
    }
    this.native.group(g.id, d.layout.id, a, g.label); return g;
  }
  pipeline(kind, d, later) {
    const p = new Pipeline(this, d), text = pipelineOf(d); this.named?.set(p.id, `${kind} ${[d.vertex, d.fragment, d.compute].filter(Boolean).map((s) => s.module.label.slice(0, 32)).join(' ') || d.label || ''}`);
    if (!later) { this.native.create(kind, p.id, text); return p; }
    return this.answer('made', p.id, () => this.native.createLater(kind, p.id, text)).then(() => p);
  }
  createRenderPipeline(d) { return this.pipeline('render', d); }
  createComputePipeline(d) { return this.pipeline('compute', d); }
  async createRenderPipelineAsync(d) { return this.pipeline('render', d, true); }
  async createComputePipelineAsync(d) { return this.pipeline('compute', d, true); }
  createCommandEncoder() { return new Encoder(this); }
  pushErrorScope(filter) { this.native.pushScope(filter); }
  popErrorScope() { const id = this.nextScope = (this.nextScope + 1) % 0x7FFFFFFF; return this.answer('scope', id, () => this.native.popScope(id)).then((m) => (m ? { message: m } : null)); }
  // { geometries: [{ vertexFormat, vertexCount, indexFormat, indexCount, flags (1: opaque) }], flags (wgpu's: 1 may be
  // updated, 4 fast to trace, 8 fast to build), update: built again from what it was, where that is allowed }
  createBlas(d) { return new Made(this, 'blas', d); }
  // { maxInstances, flags, update }
  createTlas(d) { const t = new Made(this, 'tlas', d); t.top = true; t.maxInstances = d.maxInstances; return t; }
  destroy() { this.native.lose?.(); }   // (an add-on built before it had this does nothing)
}
const infoOf = (a) => ({ vendor: a.driver, architecture: '', device: a.name, description: `${a.name} (${a.backend}, ${a.driverInfo || a.driver})`, driver: a.driverInfo || a.driver, backend: a.backend });

// navigator.gpu: { backend: 'vulkan' | 'dx12' | 'metal', name: a part of the GPU's name } choose the adapter (SW_GPU_BACKEND, SW_GPU_NAME)
export function openGpu({ backend = process.env.SW_GPU_BACKEND, name = process.env.SW_GPU_NAME } = {}) {
  const file = addonPath();
  if (!fs.existsSync(file)) throw new Error(`no native GPU add-on at ${file}: tools/build-native-gpu.sh builds it`);
  const native = addon(); let device = null;
  // (events of the window and the sound go to who opened them: window.mjs)
  const heard = () => { const of = Object.groupBy(JSON.parse(native.take()), (e) => (e.what === 'window' || e.what === 'sound' ? 'window' : 'gpu')); if (of.gpu) device?.heard(of.gpu); for (const e of of.window ?? []) gpu.heard?.(e); };
  process.on('exit', () => native.finish());   // (what was asked for last is done first)
  const module = ({ spirv, json }) => ({ bytes: spirv, json: JSON.parse(json) });
  const gpu = {
    native, heard: null,
    // dxil-translate.js's tools, when the library is there
    tools: native.dxilLibrary(dxilPath()) ? { spirv: async (b, entry) => module(await native.dxil(b, entry)), spirvNow: (b, entry) => module(native.dxilNow(b, entry)), wgsl: (b) => native.wgslOf(b), check: (text) => native.wgslCheck(text) } : null,
    getPreferredCanvasFormat: () => 'bgra8unorm',
    async requestAdapter() {
      const about = JSON.parse(native.open(JSON.stringify({ backend, name, dxc: dxcPath() }), heard));
      return {
        features: new Set(about.features), limits: about.limits, info: infoOf(about), memory: about.memory ?? 0,
        async requestDevice({ requiredFeatures = [], requiredLimits = {} } = {}) {
          const rays = about.features.includes(RAYS) && process.env.SW_GPU_RAYS !== '0' ? [RAYS, RECORDS].filter((f) => about.features.includes(f)) : [];
          device = new GPUDevice(native, JSON.parse(native.request(JSON.stringify({ features: [...new Set([...requiredFeatures, ...rays, ...NATIVE.filter((f) => about.features.includes(f))])], limits: { ...requiredLimits, ...(about.features.includes('wgpu-multiview') ? { maxMultiviewViewCount: about.limits.maxMultiviewViewCount } : {}) }, load: LOAD })))); return device;
        },
      };
    },
  };
  return gpu;
}


// A canvas nobody sees: its context's texture is a texture of the canvas's size (what tests read back)
export class HiddenCanvas {
  constructor(width = 1, height = 1) { this.width = width; this.height = height; this.style = { setProperty() {} }; this.dataset = {}; }
  getContext() { return this.context ??= new HiddenContext(this); }
}
class HiddenContext {
  constructor(canvas) { this.canvas = canvas; this.texture = null; }
  configure(c) { this.c = c; this.texture = null; }
  getCurrentTexture() {
    const { width, height } = this.canvas, t = this.texture;
    if (t && t.width === width && t.height === height) return t;
    t?.destroy(); return this.texture = this.c.device.createTexture({ label: 'canvas', size: [width, height], format: this.c.format, viewFormats: this.c.viewFormats, usage: this.c.usage ?? FLAGS.GPUTextureUsage.RENDER_ATTACHMENT | FLAGS.GPUTextureUsage.COPY_SRC | FLAGS.GPUTextureUsage.TEXTURE_BINDING });
  }
}
// what a page has, for backend.js
export function install(options) {
  Object.assign(globalThis, FLAGS); const gpu = openGpu(options);
  Object.defineProperty(globalThis.navigator, 'gpu', { value: gpu, configurable: true }); return gpu;
}
