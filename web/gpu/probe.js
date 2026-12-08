// SPDX-License-Identifier: GPL-2.0-or-later
// A debug aid for the GPU back end: the page's ?passprobe=<s>@<u>,<v>;<u>,<v>... In the first frame begun <s> seconds
// after the page started, each draw without a depth target (the full-screen passes after a scene) is followed by
// reads of its targets and of the pixel shader's sampled textures at each point (4 x 4 texels around u,v in 0..1),
// and of the pixel shader's constant buffers. Each is logged: "passprobe d<n> ps <digest> rt0 #<id> <format> <w>x<h>
// m<mip> p<k> @x,y: r g b a | ...". Values are as stored (an 8-bit sRGB texel as its byte / 255). A texture that
// cannot be copied from (a depth buffer's float copy) is said, not read: a copy from it would void the submission.
const BYTES = { rgba16float: 8, rgba32float: 16, rg11b10ufloat: 4, rgba8unorm: 4, 'rgba8unorm-srgb': 4, bgra8unorm: 4, 'bgra8unorm-srgb': 4,
  r32float: 4, rg32float: 8, rgb10a2unorm: 4, r16float: 2, rg16float: 4, r8unorm: 1, rg8unorm: 2 };
const half = (b) => { const e = (b >> 10) & 31, m = b & 1023, v = e === 0 ? m / 1024 * 2 ** -14 : e === 31 ? (m ? NaN : Infinity) : (1 + m / 1024) * 2 ** (e - 15); return b & 0x8000 ? -v : v; };
const small = (bits, mb) => { const e = bits >> mb, m = bits & ((1 << mb) - 1); return e === 0 ? m / (1 << mb) * 2 ** -14 : e === 31 ? (m ? NaN : Infinity) : (1 + m / (1 << mb)) * 2 ** (e - 15); };
function texel(f, dv, o) {
  switch (f) {
  case 'rgba16float': return [0, 1, 2, 3].map((k) => half(dv.getUint16(o + 2 * k, true)));
  case 'rg16float': return [0, 1].map((k) => half(dv.getUint16(o + 2 * k, true)));
  case 'r16float': return [half(dv.getUint16(o, true))];
  case 'rgba32float': return [0, 1, 2, 3].map((k) => dv.getFloat32(o + 4 * k, true));
  case 'rg32float': return [0, 1].map((k) => dv.getFloat32(o + 4 * k, true));
  case 'r32float': return [dv.getFloat32(o, true)];
  case 'rg11b10ufloat': { const w = dv.getUint32(o, true); return [small(w & 0x7FF, 6), small((w >>> 11) & 0x7FF, 6), small(w >>> 22, 5)]; }
  case 'rgb10a2unorm': { const w = dv.getUint32(o, true); return [(w & 1023) / 1023, ((w >>> 10) & 1023) / 1023, ((w >>> 20) & 1023) / 1023, (w >>> 30) / 3]; }
  case 'bgra8unorm': case 'bgra8unorm-srgb': return [2, 1, 0, 3].map((k) => dv.getUint8(o + k) / 255);
  default: return Array.from({ length: BYTES[f] }, (_, k) => dv.getUint8(o + k) / 255);
  }
}
const num = (x) => (Number.isFinite(x) ? +x.toPrecision(4) : String(x));

export function passProbe(spec, { device, log }) {
  const [t, pts] = spec.split('@'), at = +t * 1000, points = (pts || '0.5,0.5').split(';').map((p) => p.split(',').map(Number));
  let frame = -1, draws = 0; const reads = [];
  return {
    // (presents: how many frames were presented; the frame being drawn is that number)
    present(presents) { if (frame < 0 && performance.now() >= at) { frame = presents; log(`passprobe: frame ${frame}`); } },
    active: (presents) => presents === frame,
    // targets: [{ name, r, mip, slice }]; cbs: [{ name, buffer, offset, size }]
    afterDraw(enc, ps, targets, cbs) {
      const d = draws++;
      for (const { name, r, mip, slice } of targets) {
        const f = r.gpu.format; if (!BYTES[f] || r.samples > 1 || !(r.gpu.usage & GPUTextureUsage.COPY_SRC)) { log(`passprobe d${d} ps ${ps} ${name} #${r.id} ${f}: not read`); continue; }
        const w = Math.max(1, r.width >> mip), h = Math.max(1, r.height >> mip), cw = Math.min(4, w), ch = Math.min(4, h);
        points.forEach(([u, v], k) => {
          const x0 = Math.max(0, Math.min(w - cw, Math.floor(u * w - 1.5))), y0 = Math.max(0, Math.min(h - ch, Math.floor(v * h - 1.5)));
          const buf = device.createBuffer({ size: 256 * ch, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
          enc.copyTextureToBuffer({ texture: r.gpu, mipLevel: mip, origin: { x: x0, y: y0, z: r.dim === 3 ? 0 : slice } }, { buffer: buf, bytesPerRow: 256 }, { width: cw, height: ch });
          reads.push({ buf, say: (dv) => {
            const rows = [];
            for (let y = 0; y < ch; y++) for (let x = 0; x < cw; x++) rows.push(texel(f, dv, y * 256 + x * BYTES[f]).map(num).join(' '));
            return `passprobe d${d} ps ${ps} ${name} #${r.id} ${f} ${w}x${h} m${mip} p${k} @${x0},${y0}: ${rows.join(' | ')}`;
          } });
        });
      }
      for (const { name, buffer, offset, size } of cbs) {
        const n = Math.min(1024, size ?? 1024, buffer.size - offset) & ~3; if (n <= 0) continue;
        const buf = device.createBuffer({ size: n, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        enc.copyBufferToBuffer(buffer, offset, buf, 0, n);
        reads.push({ buf, say: (dv) => `passprobe d${d} ps ${ps} ${name}: ${Array.from({ length: n / 4 }, (_, i) => num(dv.getFloat32(4 * i, true))).join(' ').replace(/( 0)+$/, '')}` });
      }
    },
    // after a submission: the reads logged in order
    async flushed() {
      if (!reads.length) return;
      const list = reads.splice(0);
      await Promise.all(list.map((x) => x.buf.mapAsync(GPUMapMode.READ)));
      for (const x of list) { log(x.say(new DataView(x.buf.getMappedRange()))); x.buf.unmap(); x.buf.destroy(); }
    },
  };
}
