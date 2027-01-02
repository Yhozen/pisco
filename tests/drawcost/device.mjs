// SPDX-License-Identifier: GPL-2.0-or-later
// tests/drawcost/device.mjs: a WebGPU device that does nothing but count and note what it is asked, for the page's back
// end (web/gpu/backend.js) run in Node (tests/drawcost/replay.mjs). With `noted` every call goes into a running hash, its
// arguments by value and the objects among them by the order they were made: two runs that ask the same, in the same
// order, have the same hash. Of a typed array or a buffer only its kind and length are noted: the bytes written are not
// in the hash.
const ASYNC = new Set(['onSubmittedWorkDone', 'mapAsync']);
const MADE = /^(create|finish|get|import)/, CALLED = /^(set|draw|dispatch|begin|end|finish|create|copy|clear|write|resolve|push|pop|insert|execute|submit|destroy|configure|unconfigure|get|map|unmap|onSubmitted|import|addEventListener)/;
export function countingDevice({ noted = false } = {}) {
  const calls = new Map(), trace = { hash: 0x811c9dc5, n: 0 }, ids = new WeakMap(); let nextId = 1;
  const mix = (s) => { let h = trace.hash; for (let i = 0; i < s.length; i++) h = Math.imul(h ^ s.charCodeAt(i), 0x01000193); trace.hash = h >>> 0; };
  const val = (v, d = 0) => {
    if (v === null || v === undefined || typeof v !== 'object' && typeof v !== 'function') return String(v);
    const id = ids.get(v); if (id) return '#' + id;
    if (d > 4) return '?'; if (ArrayBuffer.isView(v)) return `[${v.constructor.name} ${v.length}]`;
    if (v instanceof ArrayBuffer || v instanceof SharedArrayBuffer) return `[bytes ${v.byteLength}]`;
    if (Array.isArray(v)) return '[' + v.map((x) => val(x, d + 1)).join(',') + ']';
    return '{' + Object.keys(v).sort().map((k) => k + ':' + val(v[k], d + 1)).join(',') + '}';
  };
  // (the bytes of what is written and copied: of an array by its elements; a texture's by the data given; a buffer made mapped, whole)
  const bytes = {}, size = (name, a) => name === 'writeBuffer' ? (a[4] === undefined ? a[2].byteLength - (a[3] ?? 0) * (a[2].BYTES_PER_ELEMENT ?? 1) : a[4] * (a[2].BYTES_PER_ELEMENT ?? 1)) : name === 'copyBufferToBuffer' ? (typeof a[1] === 'number' ? a[4] : a[2]) ?? a[0].size : name === 'writeTexture' ? a[1].byteLength : name === 'createBuffer' && a[0].mappedAtCreation ? a[0].size : 0;
  const count = (name, args) => { calls.set(name, (calls.get(name) || 0) + 1); const n = size(name, args); if (n) bytes[name] = (bytes[name] ?? 0) + n; if (noted) { trace.n++; mix(name + '(' + args.map((a) => val(a)).join(',') + ')'); } };
  const also = (name) => { calls.set(name, (calls.get(name) || 0) + 1); };   // (not in the hash: when a buffer is mapped again is the GPU's time)
  const named = (o) => { if (noted) ids.set(o, nextId++); return o; };
  const methods = new Map();
  const method = (p) => (...a) => {
    count(p, a);
    if (p === 'createRenderPipelineAsync' || p === 'createComputePipelineAsync') return Promise.resolve(pipeline());
    if (p === 'popErrorScope') return Promise.resolve(null);
    if (p === 'getCompilationInfo') return Promise.resolve({ messages: [] });
    if (ASYNC.has(p)) return Promise.resolve();
    return MADE.test(p) || p.startsWith('begin') ? object({}) : undefined;
  };
  const handler = { get(t, p) {
    if (p in t) return t[p];
    if (typeof p === 'symbol' || p === 'then') return undefined;
    let f = methods.get(p); if (f === undefined) { f = CALLED.test(p) ? method(p) : null; methods.set(p, f); }
    return f ?? undefined;
  } };
  const object = (own) => named(new Proxy(own, handler));
  const pipeline = () => { const layouts = []; return object({ getBindGroupLayout: (i) => (count('getBindGroupLayout', [i]), layouts[i] ??= object({})) }); };
  const limits = new Proxy({ maxBindGroups: 4, maxColorAttachments: 8, maxSampledTexturesPerShaderStage: 16, maxSamplersPerShaderStage: 16,
    maxStorageBuffersPerShaderStage: 10, maxStorageTexturesPerShaderStage: 8, maxUniformBuffersPerShaderStage: 12, maxVertexBuffers: 8, maxVertexAttributes: 16,
    maxBufferSize: 2 ** 32, maxStorageBufferBindingSize: 2 ** 31 - 4, maxUniformBufferBindingSize: 65536, maxTextureDimension1D: 16384, maxTextureDimension2D: 16384,
    maxTextureDimension3D: 2048, maxTextureArrayLayers: 2048, minUniformBufferOffsetAlignment: 256, minStorageBufferOffsetAlignment: 256,
    maxComputeWorkgroupSizeX: 1024, maxComputeWorkgroupSizeY: 1024, maxComputeWorkgroupSizeZ: 64, maxComputeInvocationsPerWorkgroup: 1024,
    maxComputeWorkgroupsPerDimension: 65535, maxComputeWorkgroupStorageSize: 32768, maxInterStageShaderVariables: 28, maxColorAttachmentBytesPerSample: 128,
    maxDynamicUniformBuffersPerPipelineLayout: 8, maxDynamicStorageBuffersPerPipelineLayout: 4, maxBindingsPerBindGroup: 1000, maxBindGroupsPlusVertexBuffers: 24 }, { get: (t, p) => p in t ? t[p] : 1 << 20 });
  const queue = object({ writeBuffers: undefined });   // (the native host's own, native.mjs: a browser has none, and without it the back end goes the page's way)
  const device = object({ limits, queue, lost: new Promise(() => {}),
    features: new Set(['depth-clip-control', 'texture-compression-bc', 'float32-filterable', 'rg11b10ufloat-renderable', 'bgra8unorm-storage', 'indirect-first-instance', 'shader-f16', 'depth32float-stencil8', 'dual-source-blending', 'clip-distances', 'float32-blendable']),
    adapterInfo: { vendor: 'counting', architecture: '', description: 'tests/drawcost/device.mjs' },
    createBuffer: (d) => (count('createBuffer', [d]), object({ size: d.size, usage: d.usage, mapState: 'unmapped', getMappedRange: () => (also('getMappedRange'), new ArrayBuffer(d.size)), mapAsync: () => (also('mapAsync'), Promise.resolve()), unmap: () => also('unmap'), destroy: () => also('destroy') })),
    createTexture: (d) => {
      count('createTexture', [d]); const s = Array.isArray(d.size) ? d.size : [d.size.width, d.size.height ?? 1, d.size.depthOrArrayLayers ?? 1];
      return object({ width: s[0], height: s[1] ?? 1, depthOrArrayLayers: s[2] ?? 1, format: d.format, mipLevelCount: d.mipLevelCount ?? 1, sampleCount: d.sampleCount ?? 1, dimension: d.dimension ?? '2d', usage: d.usage, createView: (v) => (count('createView', [v]), object({})), destroy() {} });
    },
    createRenderPipeline: (d) => (count('createRenderPipeline', [d]), pipeline()), createComputePipeline: (d) => (count('createComputePipeline', [d]), pipeline()),
    createShaderModule: (d) => (count('createShaderModule', [d]), object({ getCompilationInfo: () => Promise.resolve({ messages: [] }) })),
  });
  const canvas = (w = 1280, h = 720) => ({ width: w, height: h, style: { setProperty() {} }, getContext: () => object({ configure() {}, unconfigure() {},
    getCurrentTexture: () => object({ width: w, height: h, depthOrArrayLayers: 1, format: 'bgra8unorm', mipLevelCount: 1, sampleCount: 1, dimension: '2d', createView: () => object({}) }) }) });
  return { device, canvas, calls, trace, bytes };
}
// what the page has and Node does not
export function pageGlobals() {
  Object.assign(globalThis, {
    GPUShaderStage: { VERTEX: 1, FRAGMENT: 2, COMPUTE: 4 },
    GPUBufferUsage: { MAP_READ: 1, MAP_WRITE: 2, COPY_SRC: 4, COPY_DST: 8, INDEX: 16, VERTEX: 32, UNIFORM: 64, STORAGE: 128, INDIRECT: 256, QUERY_RESOLVE: 512 },
    GPUTextureUsage: { COPY_SRC: 1, COPY_DST: 2, TEXTURE_BINDING: 4, STORAGE_BINDING: 8, RENDER_ATTACHMENT: 16 },
    GPUMapMode: { READ: 1, WRITE: 2 }, GPUColorWrite: { RED: 1, GREEN: 2, BLUE: 4, ALPHA: 8, ALL: 15 },
  });
  if (!globalThis.navigator?.gpu) Object.defineProperty(globalThis, 'navigator', { value: { ...globalThis.navigator, gpu: { getPreferredCanvasFormat: () => 'bgra8unorm' } }, configurable: true });
}
