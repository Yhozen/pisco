// SPDX-License-Identifier: GPL-2.0-or-later
// The groups of an indirect dispatch, in rows where there are more than WebGPU has a side (dxil-device.js inRows). The GPU knows how
// many there are, so it does the sum: a dispatch of one thread before the app's own, in the same pass.
// It costs as much as a small dispatch, and a frame has 1,700 of them, of which one shader's are ever so many. So what each shader
// is asked for is read back: one that was never asked for near as many is left alone, but for one dispatch in 256, which looks
// again.
//   watched(shader)                     the same for a shader that cannot have them: the browser leaves out its dispatch of too many, and
//                                       says nothing, so the log does
//   needed(shader)                      whether its next indirect dispatch goes through here (shader: any object, one a shader)
//   args(pass, buffer, offset, shader)  -> { buffer, offset } of the three numbers to dispatch by; it sets the pass's pipeline and group 0
//   read(encoder)                       before the list is sent: what was asked for, copied out; after(): it was sent
//   sent()                              the places are used again
const CODE = `
@group(0) @binding(0) var<storage, read> asked: array<u32>;
@group(0) @binding(1) var<storage, read_write> made: array<u32>;
@group(0) @binding(2) var<uniform> at: vec4<u32>;
@compute @workgroup_size(1) fn main() {
  let n = vec3<u32>(asked[at.x], asked[at.x + 1u], asked[at.x + 2u]); var m = n;
  if (n.x > 65535u && n.y == 1u && n.z == 1u) { let rows = (n.x + 65534u) / 65535u; let x = (n.x + rows - 1u) / rows; m = vec3<u32>(x, rows, 1u + x * rows - n.x); }
  made[0] = m.x; made[1] = m.y; made[2] = m.z; made[3] = n.x;
}`, PLACES = 256, SURE = 32, NEAR = 16384, AGAIN = 256;
export function wideDispatches(device, later = (f) => f(), log = () => {}) {
  let pipe = null, group = null; const pages = [], ids = new WeakMap(), groups = new Map(); let used = 0, id = 0; const stats = { made: 0, wide: 0, most: 0 }, known = new WeakMap();
  let asked = [], reading = null; const free = [];   // (asked: the shaders of this list's places)
  const start = () => {
    group = device.createBindGroupLayout({ entries: [{ binding: 0, visibility: 4, buffer: { type: 'read-only-storage' } }, { binding: 1, visibility: 4, buffer: { type: 'storage' } }, { binding: 2, visibility: 4, buffer: { type: 'uniform' } }] });
    pipe = device.createComputePipeline({ label: 'groups in rows', layout: device.createPipelineLayout({ bindGroupLayouts: [group] }), compute: { module: device.createShaderModule({ code: CODE }), entryPoint: 'main' } });
  };
  // (64 words: every place in a range that starts at a multiple of 256)
  const places = () => { const b = device.createBuffer({ size: 64 * 256, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true }), w = new Uint32Array(b.getMappedRange()); for (let i = 0; i < 64; i++) w[64 * i] = i; b.unmap(); return b; };
  let words = null;
  const of = (shader) => { let k = known.get(shader); if (!k) known.set(shader, k = { uses: 0, seen: 0, most: 0 }); return k; };
  return { stats, sent() { used = 0; asked = []; },
  needed(shader) { const k = of(shader), n = k.uses++; return k.most >= NEAR || k.seen < SURE || n % AGAIN === 0; },
  watched(shader) { const k = of(shader), n = k.uses++; return !k.told && (k.seen < SURE || n % AGAIN === 0); },
  read(enc) {
    if (!used) return; const l = asked, n = Math.min(used, 4 * PLACES), size = 4 * 4 * PLACES, buffer = free.pop() ?? device.createBuffer({ size: size * 4, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    for (let i = 0; i < n; i++) enc.copyBufferToBuffer(pages[Math.floor(i / PLACES)], i % PLACES * 256 + 12, buffer, 4 * i, 4);
    reading = { l, n, buffer };
  },
  after() {
    if (!reading) return; const { l, n, buffer } = reading; reading = null;
    later(() => buffer.mapAsync(GPUMapMode.READ).then(() => {
      const w = new Uint32Array(buffer.getMappedRange()); for (let i = 0; i < n; i++) { const k = of(l[i]); k.seen++; if (w[i] > 65535 && k.most <= 65535) stats.wide++; if (w[i] > k.most) k.most = w[i]; if (w[i] > 65535 && k.alone && !k.told) { k.told = true; stats.lost = (stats.lost || 0) + 1; log(`gpu: shader ${k.alone} is asked for ${w[i]} groups in a row, a browser has 65535: such a dispatch is left out`); } if (w[i] > stats.most) stats.most = w[i]; }
      buffer.unmap(); free.push(buffer);
    }, () => {}));
  },
  args(pass, buffer, offset, shader, alone = '') {
    if (!pipe) { start(); words = places(); } stats.made++; if (alone) of(shader).alone = alone;
    const n = used++; asked[n] = shader; const page = pages[Math.floor(n / PLACES)] ??= device.createBuffer({ size: 256 * PLACES, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.INDIRECT | GPUBufferUsage.COPY_SRC }), to = n % PLACES * 256, from = offset - offset % 256, word = (offset - from) / 4;
    if (!ids.has(buffer)) ids.set(buffer, ++id); const key = `${ids.get(buffer)}/${offset}/${n}`; let g = groups.get(key);
    if (!g) { if (groups.size > 4096) groups.clear(); groups.set(key, g = device.createBindGroup({ layout: group, entries: [{ binding: 0, resource: { buffer, offset: from, size: Math.min(512, buffer.size - from) } }, { binding: 1, resource: { buffer: page, offset: to, size: 256 } }, { binding: 2, resource: { buffer: words, offset: word * 256, size: 16 } }] })); }
    pass.setPipeline(pipe); pass.setBindGroup(0, g); pass.dispatchWorkgroups(1); return { buffer: page, offset: to };
  } };
}
