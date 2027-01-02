// SPDX-License-Identifier: GPL-2.0-or-later
// The groups of an indirect dispatch, where there may be more than WebGPU has a side: 65,535. A browser leaves such a dispatch out and
// says nothing. The GPU alone knows how many there are, so it works out what each dispatch is given before it: an entry of 256 bytes in
// one buffer, `made`, where the shader finds what the app asked (dxil-device.js foldGroups: the uniform _asked) and the dispatch its numbers.
//   word 0 to 2: the groups the app asked for; 3: how many a row has, 0 where they are as asked; 4 to 6: the groups to dispatch
// Every indirect dispatch goes this way, none by a guess from those before it. So that it costs little, the entries of one buffer of
// arguments are made together: Unreal Engine 5 has the arguments of some thousand dispatches in one. Which ones its dispatches ask for is
// known from the last time; one that is new is made by itself. They are made again in each segment, and after each write to the buffer.
//   args(pass, buffer, offset, segment, writes)  -> where in `made` its entry is, in bytes. It may set the pass's pipeline and group 0: ran()
//   ran()           whether the last args() did
//   made()          the buffer (a uniform, and the arguments); its first entry is zeros: a dispatch whose groups the app says itself
//   stale(buffer)   its entries are to be made again at the next dispatch
//   frame()         at each present
export const ENTRY = 256, ARGS = 16, MOST = 65535;
const CODE = `
@group(0) @binding(0) var<storage, read> asked: array<u32>;
@group(0) @binding(1) var<storage, read_write> made: array<u32>;
@group(0) @binding(2) var<storage, read> list: array<vec2<u32>>;
@compute @workgroup_size(16) fn main(@builtin(global_invocation_id) at: vec3<u32>) {
  if (at.x >= arrayLength(&list)) { return; }
  let e = list[at.x]; let to = e.y * ${ENTRY / 4}u; let n = vec3<u32>(asked[e.x], asked[e.x + 1u], asked[e.x + 2u]); var m = n; var row = 0u;
  if (any(n > vec3<u32>(${MOST}u))) {
    // (more than 32 bits count, or than ${MOST} rows have: none)
    m = vec3<u32>();
    if (all(n > vec3<u32>()) && f32(n.x) * f32(n.y) * f32(n.z) < 4.2e9) { let all_ = n.x * n.y * n.z; let rows = (all_ - 1u) / ${MOST}u + 1u; if (rows <= ${MOST}u) { row = (all_ - 1u) / rows + 1u; m = vec3<u32>(row, rows, 1u); } }
  }
  made[to] = n.x; made[to + 1u] = n.y; made[to + 2u] = n.z; made[to + 3u] = row; made[to + 4u] = m.x; made[to + 5u] = m.y; made[to + 6u] = m.z;
}`, ENTRIES = 16384, KEPT = 240;   // (KEPT: the frames an offset nobody asks for stays in a buffer's list)
export function wideDispatches(device) {
  let pipe = null, layout = null, made = null, frame = 0, next = 1, did = false; const free = [], sets = new Map(), stats = { asked: 0, runs: 0, entries: 0, alone: 0 };
  const start = () => {
    layout = device.createBindGroupLayout({ entries: ['read-only-storage', 'storage', 'read-only-storage'].map((type, binding) => ({ binding, visibility: 4, buffer: { type } })) });
    pipe = device.createComputePipeline({ label: 'groups folded', layout: device.createPipelineLayout({ bindGroupLayouts: [layout] }), compute: { module: device.createShaderModule({ code: CODE }), entryPoint: 'main' } });
  };
  const buffer = () => (made ??= device.createBuffer({ label: 'groups folded', size: ENTRY * ENTRIES, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.UNIFORM | GPUBufferUsage.INDIRECT }));
  const drop = (s) => { for (const e of s.at.values()) free.push(e.slot); s.at.clear(); s.group = null; };
  const slot = () => { if (free.length) return free.pop(); if (next < ENTRIES) return next++; for (const s of sets.values()) drop(s); sets.clear(); return free.pop(); };   // (all in use: the lists begin anew. What was recorded has its entries by then, as the GPU keeps the order)
  // the entries [offset, slot] of a buffer, as a group: the part of the buffer they are in, and their list
  const group = (from, l) => {
    let lo = Infinity, hi = 0; for (const [o] of l) { if (o < lo) lo = o; if (o > hi) hi = o; } lo -= lo % 256;
    const list = device.createBuffer({ size: 8 * l.length, usage: GPUBufferUsage.STORAGE, mappedAtCreation: true }), w = new Uint32Array(list.getMappedRange()); l.forEach(([o, e], i) => { w[2 * i] = (o - lo) / 4; w[2 * i + 1] = e; }); list.unmap();
    return { n: l.length, bind: device.createBindGroup({ layout, entries: [{ binding: 0, resource: { buffer: from, offset: lo, size: Math.min(from.size - lo, hi + 12 - lo) } }, { binding: 1, resource: { buffer: buffer() } }, { binding: 2, resource: { buffer: list } }] }) };
  };
  const run = (pass, g) => { if (!did) pass.setPipeline(pipe); did = true; pass.setBindGroup(0, g.bind); pass.dispatchWorkgroups(Math.ceil(g.n / 16)); stats.runs++; stats.entries += g.n; };
  return { stats, made: buffer, ran: () => did,
  args(pass, from, offset, segment, writes) {
    if (!pipe) start(); did = false; stats.asked++;
    let s = sets.get(from); if (!s) sets.set(from, s = { at: new Map(), group: null, grown: false, segment: -1, writes: -1, used: 0 }); s.used = frame;
    if (s.segment !== segment || s.writes !== writes) {
      s.segment = segment; s.writes = writes;
      if (s.grown) { s.grown = false; for (const [o, e] of s.at) if (frame - e.used > KEPT) { free.push(e.slot); s.at.delete(o); } s.group = s.at.size ? group(from, Array.from(s.at, ([o, e]) => [o, e.slot])) : null; }
      if (s.group) run(pass, s.group);
    }
    let e = s.at.get(offset);
    if (!e) { const to = slot(); if (!sets.has(from)) sets.set(from, s); s.at.set(offset, e = { slot: to, used: frame }); s.grown = true; stats.alone++; run(pass, group(from, [[offset, to]])); }
    e.used = frame; return e.slot * ENTRY;
  },
  stale(from) { const s = sets.get(from); if (s) s.segment = -1; },
  // (a buffer that no dispatch has asked for in a while may be gone)
  frame() { if (++frame % 64 === 0) for (const [b, s] of sets) if (frame - s.used > KEPT) { drop(s); sets.delete(b); } } };
}
