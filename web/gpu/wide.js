// SPDX-License-Identifier: GPL-2.0-or-later
// The groups of an indirect dispatch, in rows where there are more than WebGPU has a side (dxil-device.js inRows). The GPU knows how
// many there are, so it does the sum: a dispatch of one thread before the app's own, in the same pass.
//   args(pass, buffer, offset)  -> { buffer, offset } of the three numbers to dispatch by; it sets the pass's pipeline and group 0
//   sent()                      the list was sent: the places are used again
const CODE = `
@group(0) @binding(0) var<storage, read> asked: array<u32>;
@group(0) @binding(1) var<storage, read_write> made: array<u32>;
@group(0) @binding(2) var<uniform> at: vec4<u32>;
@compute @workgroup_size(1) fn main() {
  let n = vec3<u32>(asked[at.x], asked[at.x + 1u], asked[at.x + 2u]); var m = n;
  if (n.x > 65535u && n.y == 1u && n.z == 1u) { let rows = (n.x + 65534u) / 65535u; let x = (n.x + rows - 1u) / rows; m = vec3<u32>(x, rows, 1u + x * rows - n.x); }
  made[0] = m.x; made[1] = m.y; made[2] = m.z;
}`, PLACES = 256;
export function wideDispatches(device) {
  let pipe = null, group = null; const pages = [], ids = new WeakMap(), groups = new Map(); let used = 0, id = 0; const stats = { made: 0 };
  const start = () => {
    group = device.createBindGroupLayout({ entries: [{ binding: 0, visibility: 4, buffer: { type: 'read-only-storage' } }, { binding: 1, visibility: 4, buffer: { type: 'storage' } }, { binding: 2, visibility: 4, buffer: { type: 'uniform' } }] });
    pipe = device.createComputePipeline({ label: 'groups in rows', layout: device.createPipelineLayout({ bindGroupLayouts: [group] }), compute: { module: device.createShaderModule({ code: CODE }), entryPoint: 'main' } });
  };
  // (64 words: every place in a range that starts at a multiple of 256)
  const places = () => { const b = device.createBuffer({ size: 64 * 256, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true }), w = new Uint32Array(b.getMappedRange()); for (let i = 0; i < 64; i++) w[64 * i] = i; b.unmap(); return b; };
  let words = null;
  return { stats, sent() { used = 0; }, args(pass, buffer, offset) {
    if (!pipe) { start(); words = places(); } stats.made++;
    const n = used++, page = pages[Math.floor(n / PLACES)] ??= device.createBuffer({ size: 256 * PLACES, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.INDIRECT }), to = n % PLACES * 256, from = offset - offset % 256, word = (offset - from) / 4;
    if (!ids.has(buffer)) ids.set(buffer, ++id); const key = `${ids.get(buffer)}/${offset}/${n}`; let g = groups.get(key);
    if (!g) { if (groups.size > 4096) groups.clear(); groups.set(key, g = device.createBindGroup({ layout: group, entries: [{ binding: 0, resource: { buffer, offset: from, size: Math.min(512, buffer.size - from) } }, { binding: 1, resource: { buffer: page, offset: to, size: 256 } }, { binding: 2, resource: { buffer: words, offset: word * 256, size: 16 } }] })); }
    pass.setPipeline(pipe); pass.setBindGroup(0, g); pass.dispatchWorkgroups(1); return { buffer: page, offset: to };
  } };
}
