// SPDX-License-Identifier: GPL-2.0-or-later
// A copy between buffers from any byte to any byte, of any length, as Direct3D and Vulkan have it (Metro Exodus copies
// 16-bit indices one mesh behind another). WebGPU copies whole words from words to words: the words around both places are
// copied into buffers of their own, a compute shader puts the bytes in, and the words go back.
const CODE = `
struct Say { first: u32, start: u32, bytes: u32, words: u32 }
@group(0) @binding(0) var<storage, read> source: array<u32>;
@group(0) @binding(1) var<storage, read_write> made: array<u32>;
@group(0) @binding(2) var<uniform> say: Say;
fn byte(at: u32) -> u32 { return (source[at >> 2u] >> (8u * (at & 3u))) & 255u; }
@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) id: vec3<u32>) {
  let w = id.x + id.y * 4194240u; if w >= say.words { return; }
  var v = made[w];
  for (var k = 0u; k < 4u; k++) {
    let b = 4u * w + k; if b < say.start || b - say.start >= say.bytes { continue; }
    v = (v & ~(255u << (8u * k))) | (byte(b - say.start + say.first) << (8u * k));
  }
  made[w] = v;
}`;
export function bytesCopier(device) {
  let pipe = null; const down = (n) => n - n % 4, up = (n) => Math.ceil(n / 4) * 4, U = GPUBufferUsage;
  // n bytes from so of the buffer s to dof of d (they may be one), recorded into enc, outside of a pass. temps: what goes once the GPU is done
  return (enc, s, so, d, dof, n, temps) => {
    if (!n) return; pipe ??= device.createComputePipeline({ label: 'bytes', layout: 'auto', compute: { entryPoint: 'main', module: device.createShaderModule({ code: CODE }) } });
    const sa = down(so), sn = Math.min(up(so + n), s.size) - sa, da = down(dof), dn = Math.min(up(dof + n), d.size) - da;
    const from = device.createBuffer({ size: sn, usage: U.COPY_DST | U.STORAGE }), made = device.createBuffer({ size: dn, usage: U.COPY_DST | U.COPY_SRC | U.STORAGE }), say = device.createBuffer({ size: 16, usage: U.COPY_DST | U.UNIFORM });
    temps.push(from, made, say); device.queue.writeBuffer(say, 0, new Uint32Array([so - sa, dof - da, n, dn / 4]));
    enc.copyBufferToBuffer(s, sa, from, 0, sn); enc.copyBufferToBuffer(d, da, made, 0, dn);
    const p = enc.beginComputePass(), groups = Math.ceil(dn / 256); p.setPipeline(pipe);
    p.setBindGroup(0, device.createBindGroup({ layout: pipe.getBindGroupLayout(0), entries: [from, made, say].map((buffer, binding) => ({ binding, resource: { buffer } })) }));
    p.dispatchWorkgroups(Math.min(groups, 65535), Math.ceil(groups / 65535)); p.end(); enc.copyBufferToBuffer(made, 0, d, da, dn);
  };
}
