// SPDX-License-Identifier: GPL-2.0-or-later
// A debug aid for the GPU back end: which draw first writes a value no picture should have. The page's
// ?floatscan=<s>[,<limit>[,<frames>[,<all>]]]: in the frames begun <s> seconds after the page started (2 frames, limit 1000),
// each draw and each dispatch is followed by a count over every texel of the float textures it wrote: numbers that are
// none (NaN), infinities, values below 0 and values over the limit, the first texel with each and the largest finite
// value. Also from the console: swGpu.floatScan(<limit>, <frames>, <all>), from the next frame on.
// Logged, when a texture's count grew or its largest value doubled past the limit:
//   floatscan f<frame> d<n> vs <digest> ps <digest> (blend) rt0 #<id> <format> <w>x<h> m<mip>/<slice>: 12 NaN from
//   31,7; 3 INF from ...; 40 over 1000 from ...; max 65504 | t0 #<id> <format> ...
// With <all> (a fourth value of the address, 1) each count is logged, grown or not, and the commands are too, in order:
//   trace f<frame> d<n> vs <digest> ps <digest> -> rt0 #<id> <format> <w>x<h>, ... | t0 #<id> ...
//   trace f<frame> d<n> clear #<id> ... to <r> <g> <b> <a>; copy #<id> ... to #<id> ...
// so that a texture read before it was cleared, or one left from another frame, shows.
// The texels are read as bits: nothing a shader compiler may assume about infinities changes the counts. Every draw
// ends its pass, so a scanned frame is slow; off, it costs nothing.
const KIND = { r16float: [0, 1], rg16float: [0, 2], rgba16float: [0, 4], rg11b10ufloat: [1, 3], r32float: [2, 1], rg32float: [2, 2], rgba32float: [2, 4] };
const BYTES = { r16float: 2, rg16float: 4, rgba16float: 8, rg11b10ufloat: 4, r32float: 4, rg32float: 8, rgba32float: 16 };
const WGSL = `struct P { w: u32, h: u32, row: u32, kind: u32, parts: u32, half: u32, whole: u32, pad: u32 }
struct R { count: array<atomic<u32>, 4>, first: array<atomic<u32>, 4>, most: atomic<u32> }
@group(0) @binding(0) var<storage, read> t: array<u32>;
@group(0) @binding(1) var<storage, read_write> r: R;
@group(0) @binding(2) var<uniform> p: P;
fn seen(k: u32, at: u32) { atomicAdd(&r.count[k], 1u); atomicMin(&r.first[k], at); }
@compute @workgroup_size(8, 8) fn main(@builtin(global_invocation_id) g: vec3<u32>) {
  if (g.x >= p.w || g.y >= p.h) { return; }
  let row = g.y * p.row; let at = g.y * p.w + g.x; var nan = false; var inf = false; var low = false; var over = false;
  for (var i = 0u; i < p.parts; i++) {
    var b = 0u; var sign = 0u; var top = 0x7c00u; var limit = p.half;
    if (p.kind == 0u) { let n = g.x * p.parts + i; b = (t[row + (n >> 1u)] >> (16u * (n & 1u))) & 0xffffu; sign = b >> 15u; b &= 0x7fffu; }
    else if (p.kind == 1u) { let w = t[row + g.x]; if (i == 2u) { b = (w >> 22u) << 5u; } else { b = ((w >> (11u * i)) & 0x7ffu) << 4u; } }
    else { b = t[row + g.x * p.parts + i]; sign = b >> 31u; b &= 0x7fffffffu; top = 0x7f800000u; limit = p.whole; }
    if (b > top) { nan = true; } else if (b == top) { inf = true; } else { atomicMax(&r.most, b); if (b > limit) { over = true; } }
    if (b <= top && b > 0u && sign == 1u) { low = true; }
  }
  if (nan) { seen(0u, at); } if (inf) { seen(1u, at); } if (low) { seen(2u, at); } if (over) { seen(3u, at); }
}`;
// a float's bits, and those of the 16-bit float at or below it
const f32 = new Float32Array(1), u32 = new Uint32Array(f32.buffer);
const bitsOf = (x) => { f32[0] = x; return u32[0]; }, ofBits = (b) => { u32[0] = b; return f32[0]; };
const halfOf = (x) => { if (x >= 65504) return 0x7bff; if (x < 2 ** -14) return Math.floor(x * 2 ** 24); const e = Math.floor(Math.log2(x)); return (e + 15) << 10 | Math.floor((x / 2 ** e - 1) * 1024); };
const ofHalf = (h) => (h >> 10 ? (1 + (h & 1023) / 1024) * 2 ** ((h >> 10) - 15) : (h & 1023) * 2 ** -24);

export function floatScan(spec, { device, log }) {
  let [s, limit = 1000, frames = 2, all = 0] = (spec || '').split(',').filter(Boolean).map(Number), from = -1, to = -1, at = spec ? s * 1000 : Infinity;
  let pipe = null, scratch = null, scale = 0, draws = 0, lines = 0; const known = new Map(), reads = []; let now = -1;
  const named = ({ name, r, mip }) => `${name} #${r.id} ${r.gpu.format} ${r.gpu.width}x${r.gpu.height}${mip ? ` m${mip}` : ''}`;
  const trace = (text) => { if (lines++ < 6000) log(`trace f${now} d${draws} ${text}`); };
  const setUp = () => { pipe = device.createComputePipeline({ layout: 'auto', compute: { module: device.createShaderModule({ code: WGSL }), entryPoint: 'main' } }); };
  const start = (n) => { from = n; to = n + frames; draws = 0; lines = 0; known.clear(); log(`floatscan: frames ${from} to ${to - 1}, limit ${limit}`); };
  return {
    // (n: how many frames were presented; the frame being drawn is that number)
    present(n) { now = n; if (performance.now() >= at) { at = Infinity; start(n); } else if (n === to) log(`floatscan: ${draws} draws and dispatches, done`); },
    ask(l = 1000, f = 2, a = 0) { limit = l; frames = f; all = a; at = 0; },
    active: (n) => n >= from && n < to,
    // a clear or a copy between them (`text()`: asked for only when it is logged)
    note(text) { if (all && now >= from && now < to) trace(text()); },
    // targets and sources: [{ name, r, mip, slice }]; who: the shaders
    after(enc, frame, who, targets, sources) {
      if (all) trace(`${who} -> ${targets.map(named).join(', ')} | ${sources.map(named).join(', ')}`);
      const d = draws++;
      for (const { name, r, mip, slice } of targets) {
        const f = r.gpu.format, k = KIND[f]; if (!k || (r.samples || 1) > 1) continue;
        if (!pipe) setUp();
        const w = Math.max(1, r.gpu.width >> mip), h = Math.max(1, r.gpu.height >> mip), row = Math.ceil(w * BYTES[f] / 256) * 256, size = row * h;
        const drop = [];
        // (the smaller one may be in commands not submitted yet: destroyed after them)
        if (scale < size) { if (scratch) drop.push(scratch); scratch = device.createBuffer({ size: scale = size, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.STORAGE }); }
        const out = device.createBuffer({ size: 36, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST }), back = device.createBuffer({ size: 36, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        const par = device.createBuffer({ size: 32, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true });
        new Uint32Array(par.getMappedRange()).set([w, h, row / 4, k[0], k[1], halfOf(limit), bitsOf(limit), 0]); par.unmap();
        device.queue.writeBuffer(out, 0, new Uint32Array([0, 0, 0, 0, ~0, ~0, ~0, ~0, 0]));
        enc.copyTextureToBuffer({ texture: r.gpu, mipLevel: mip, origin: { x: 0, y: 0, z: slice } }, { buffer: scratch, bytesPerRow: row }, { width: w, height: h });
        const cp = enc.beginComputePass(); cp.setPipeline(pipe);
        cp.setBindGroup(0, device.createBindGroup({ layout: pipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: { buffer: scratch } }, { binding: 1, resource: { buffer: out } }, { binding: 2, resource: { buffer: par } }] }));
        cp.dispatchWorkgroups(Math.ceil(w / 8), Math.ceil(h / 8)); cp.end(); enc.copyBufferToBuffer(out, 0, back, 0, 36);
        reads.push({ frame, d, who, name, f, w, h, id: r.id, mip, slice, half: k[0] < 2, back, drop: [...drop, out, par], limit,
          from: sources.map(named).join(', ') });
      }
    },
    // after a submission: the counts logged in order
    async flushed() {
      if (!reads.length) return;
      const list = reads.splice(0); await Promise.all(list.map((x) => x.back.mapAsync(GPUMapMode.READ)));
      for (const x of list) {
        const v = new Uint32Array(x.back.getMappedRange()).slice(); x.back.destroy(); for (const b of x.drop) b.destroy();
        const key = `${x.id}/${x.mip}/${x.slice}`, was = known.get(key) ?? { n: [0, 0, 0, 0], most: 0 }, most = x.half ? ofHalf(v[8]) : ofBits(v[8]), n = Array.from(v.subarray(0, 4));
        known.set(key, { n, most });
        if (!(all || n.some((c, i) => c > was.n[i]) || (most > x.limit && most >= 2 * was.most)) || lines++ >= 6000) continue;
        const bad = ['NaN', 'INF', 'below 0', `over ${x.limit}`].map((t, i) => (n[i] ? `${n[i]} ${t} from ${v[4 + i] % x.w},${Math.floor(v[4 + i] / x.w)}` : '')).filter(Boolean);
        log(`floatscan f${x.frame} d${x.d} ${x.who} ${x.name} #${x.id} ${x.f} ${x.w}x${x.h} m${x.mip}/${x.slice}: ${[...bad, `max ${+most.toPrecision(4)}`].join('; ')} | ${x.from}`);
      }
    },
  };
}
