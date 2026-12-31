// SPDX-License-Identifier: GPL-2.0-or-later
// A debug aid for the GPU back end: one frame taken apart. SW_GPU_APART=<folder>[,<name>[,<width>[,<n>[,<shader>]]]] on the native host: in
// the first frame that draws after a session's shot of that name (default: the first shot), each run of draws into the same targets and each
// dispatch is followed by a small picture (<width> texels wide, 320) of what it wrote: <n>-<target>-<id>.png in the folder.
// index.txt says for each: the draws, the last one's shaders, the targets' formats and sizes, the least, mean and most of
// each channel, how many texels are no number, and the textures read. Every draw ends its pass in that frame, so it is slow;
// off, it costs nothing. Of the first dispatch of <shader> (the start of its digest) all it is bound to is kept too, after it ran:
// <shader>-<binding>.bin, a texture row by row without gaps. Of a run with <n> or more targets each draw is told of, with its counts, and its first target shown. A picture shows floats divided by their mean times 4 (at least 1), depths between their least and
// most, and integers by their low bits. A volume is shown in four slices, also where it is only read. A texture that has no binding for shaders is said, not shown.
const wgsl = (t, load) => `@group(0) @binding(0) var t: ${t};
@group(0) @binding(1) var<storage, read_write> r: array<vec4<f32>>;
struct P { p: vec4<u32>, z: vec4<u32> };   // (the picture's width and height, the texture's; a volume's slice)
@group(0) @binding(2) var<uniform> q: P;
@compute @workgroup_size(8, 8) fn main(@builtin(global_invocation_id) g: vec3<u32>) {
  let p = q.p;
  if (g.x >= p.x || g.y >= p.y) { return; }
  let at = vec2<i32>(vec2<u32>((g.xy * p.zw + p.zw / 2u) / p.xy)); r[g.y * p.x + g.x] = ${load};
}`;
const KINDS = {
  f: ['texture_2d<f32>', 'textureLoad(t, at, 0)'], u: ['texture_2d<u32>', 'vec4<f32>(textureLoad(t, at, 0))'], i: ['texture_2d<i32>', 'vec4<f32>(textureLoad(t, at, 0))'],
  d: ['texture_depth_2d', 'vec4<f32>(textureLoad(t, at, 0), 0.0, 0.0, 1.0)'], v: ['texture_3d<f32>', 'textureLoad(t, vec3<i32>(at, i32(q.z.x)), 0)'], w: ['texture_3d<u32>', 'vec4<f32>(textureLoad(t, vec3<i32>(at, i32(q.z.x)), 0))'],
};
const kindOf = (r) => { const f = r.gpu.format; return /^depth|^stencil/.test(f) ? 'd' : r.dim === 3 ? (/sint$/.test(f) ? null : /uint$/.test(f) ? 'w' : 'v') : /uint$/.test(f) ? 'u' : /sint$/.test(f) ? 'i' : 'f'; };
const num = (x) => (Number.isFinite(x) ? +x.toPrecision(4) : String(x));

// save(name, width, height, rgba): a picture; text(name, lines): the index
export function frameApart({ device, log, shot = null, width = 320, each = Infinity, shader = null, save, keep, text }) {
  const pipes = new Map(), reads = [], lines = []; let on = -1, done = false, n = 0, draws = 0, run = null;
  const named = ({ name, r, mip, slice }) => `${name} #${r.id} ${r.gpu.format} ${Math.max(1, r.gpu.width >> mip)}x${Math.max(1, r.gpu.height >> mip)}${mip ? ` m${mip}` : ''}${slice ? `/${slice}` : ''}`;
  const isVolume = (t) => t.r.dim === 3;
  // a volume is shown at an eighth, a quarter, three eighths and half of its depth
  const slices = (t) => { const d = Math.max(1, t.r.gpu.depthOrArrayLayers >> (t.mip || 0)); return [...new Set([1, 2, 3, 4].map((k) => (d * k) >> 3))].map((slice) => ({ ...t, slice })); };
  const picture = (enc, target) => {
    const { r, mip = 0, slice = 0 } = target, kind = kindOf(r), said = named(target), line = lines.push('') - 1;
    if (!kind || (r.samples || 1) > 1 || !(r.gpu.usage & GPUTextureUsage.TEXTURE_BINDING)) { lines[line] = `    ${said}: not shown`; return; }
    if (!pipes.has(kind)) pipes.set(kind, device.createComputePipeline({ layout: 'auto', compute: { module: device.createShaderModule({ code: wgsl(...KINDS[kind]) }), entryPoint: 'main' } }));
    const pipe = pipes.get(kind), W = Math.max(1, r.gpu.width >> mip), H = Math.max(1, r.gpu.height >> mip), w = Math.min(width, W), h = Math.max(1, Math.min(width * 2, Math.round(H * w / W)));
    const out = device.createBuffer({ size: 16 * w * h, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC }), back = device.createBuffer({ size: 16 * w * h, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const par = device.createBuffer({ size: 32, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true }); new Uint32Array(par.getMappedRange()).set([w, h, W, H, slice, 0, 0, 0]); par.unmap();
    const view = r.gpu.createView({ dimension: 'vw'.includes(kind) ? '3d' : '2d', baseMipLevel: mip, mipLevelCount: 1, ...('vw'.includes(kind) ? {} : { baseArrayLayer: slice, arrayLayerCount: 1 }), ...(kind === 'd' ? { aspect: 'depth-only' } : {}) });
    const cp = enc.beginComputePass(); cp.setPipeline(pipe);
    cp.setBindGroup(0, device.createBindGroup({ layout: pipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: view }, { binding: 1, resource: { buffer: out } }, { binding: 2, resource: { buffer: par } }] }));
    cp.dispatchWorkgroups(Math.ceil(w / 8), Math.ceil(h / 8)); cp.end(); enc.copyBufferToBuffer(out, 0, back, 0, 16 * w * h);
    reads.push({ line, said, kind, w, h, back, drop: [out, par], file: `${String(n).padStart(4, '0')}-${target.name}-${r.id}${mip ? `m${mip}` : ''}${slice ? `s${slice}` : ''}` });
  };
  // all a dispatch is bound to, as it is in memory
  const TEXEL = { r32uint: 4, r32float: 4, depth32float: 4, rgba16float: 8, r16float: 2, rg32float: 8, rgba32float: 16, rg8uint: 2, rgb10a2unorm: 4, rg11b10ufloat: 4, rgba8unorm: 4 }, wholes = []; let kept = false;
  const whole = (enc, digest, bindings) => {
    if (kept || !shader || !digest.startsWith(shader)) return; kept = true;
    for (const { name, buffer: b, texture: r } of bindings) {
      const file = `${shader}-${name}`;
      if (b?.buffer && b.buffer.usage & GPUBufferUsage.COPY_SRC) {
        const from = (b.offset || 0) & ~3, size = Math.min(b.size ?? Infinity, b.buffer.size - from) & ~3, back = device.createBuffer({ size, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        enc.copyBufferToBuffer(b.buffer, from, back, 0, size); wholes.push({ file, back, row: size, pitch: size }); lines.push(`    whole ${name}: ${size} bytes from ${b.offset || 0}`);
      } else if (r && TEXEL[r.gpu.format] && r.gpu.usage & GPUTextureUsage.COPY_SRC) {
        const { width, height, depthOrArrayLayers: depth, format } = r.gpu, row = width * TEXEL[format], pitch = Math.ceil(row / 256) * 256, back = device.createBuffer({ size: pitch * height * depth, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        enc.copyTextureToBuffer({ texture: r.gpu, aspect: format === 'depth32float' ? 'depth-only' : 'all' }, { buffer: back, bytesPerRow: pitch, rowsPerImage: height }, [width, height, depth]); wholes.push({ file, back, row, pitch }); lines.push(`    whole ${name}: ${format} ${width}x${height}x${depth}`);
      } else {
        lines.push(`    whole ${name}: not kept${r ? ` (${r.gpu.format} ${r.gpu.width}x${r.gpu.height}x${r.gpu.depthOrArrayLayers}, ${r.gpu.mipLevelCount ?? '?'} levels)` : ''}`);
        if (r && kindOf(r) === 'f') for (let slice = 0; slice < Math.min(32, r.gpu.depthOrArrayLayers); slice++) for (let mip = 0; mip < (r.mips ?? 1); mip++) picture(enc, { name: `whole-${name}`, r, mip, slice });   // (a compressed one: each part as a picture)
      }
    }
  };
  const close = (enc) => { if (!run) return; const x = run; run = null; lines.push(`${String(n).padStart(4, '0')} ${x.draws > 1 ? `${x.draws} draws, the last ` : ''}${x.who}`, `    reads ${x.sources.map(named).join(', ') || '-'}`); for (const t of [...x.targets, ...x.sources.filter(isVolume)]) for (const p of isVolume(t) ? slices(t) : [t]) picture(enc, p); n++; };
  return {
    whole, active: (frame) => frame === on,
    marked(name, frame) { if (!done && on < 0 && (!shot || name === shot)) { on = frame; log(`apart: frame ${frame}, after the shot ${name}`); } },
    present(frame) { if (on < 0 || done || frame <= on) return; if (n < 8) { lines.push(`    present ${frame}`); on = frame; return; } done = true; on = -2; text('index.txt', lines); log(`apart: ${n} parts`); },
    note(said) { if (run || lines.length || on >= 0) if (on >= 0) lines.push(`    then ${said()}`); },
    after(enc, frame, who, targets, sources, args) {
      if (targets.length >= each && !who.startsWith('cs')) { lines.push(`    draw ${++draws}: ${who} ${args}`); picture(enc, { ...targets[0], name: `draw${String(draws).padStart(3, '0')}` }); }
      const key = targets.map((t) => `${t.r.id}/${t.mip}/${t.slice}`).join();
      if (!who.startsWith('cs') && run?.key === key) { run.draws++; run.who = who; for (const s of sources) if (!run.sources.some((x) => x.r === s.r)) run.sources.push(s); return; }
      close(enc); run = { key, who, draws: 1, targets, sources: [...sources] }; if (who.startsWith('cs')) close(enc);
    },
    async flushed() {
      for (const { file, back, row, pitch } of wholes.splice(0)) {
        await back.mapAsync(GPUMapMode.READ); const all = new Uint8Array(back.getMappedRange()), n = all.length / pitch, out = new Uint8Array(row * n);
        for (let y = 0; y < n; y++) out.set(all.subarray(y * pitch, y * pitch + row), y * row);
        back.destroy(); keep(`${file}.bin`, out);
      }
      if (!reads.length) return;
      const list = reads.splice(0); await Promise.all(list.map((x) => x.back.mapAsync(GPUMapMode.READ)));
      for (const { line, said, kind, w, h, back, drop, file } of list) {
        const v = new Float32Array(back.getMappedRange()).slice(), px = new Uint8Array(4 * w * h), least = [Infinity, Infinity, Infinity, Infinity], most = [-Infinity, -Infinity, -Infinity, -Infinity], sum = [0, 0, 0, 0]; let none = 0;
        back.destroy(); for (const b of drop) b.destroy();
        for (let i = 0; i < v.length; i++) { const x = v[i], c = i & 3; if (!Number.isFinite(x)) { none++; continue; } if (x < least[c]) least[c] = x; if (x > most[c]) most[c] = x; sum[c] += x; }
        const mean = sum.map((s) => s / (w * h)), top = Math.max(1, 4 * Math.max(Math.abs(mean[0]), Math.abs(mean[1]), Math.abs(mean[2])));
        for (let i = 0; i < v.length; i += 4) {
          for (let c = 0; c < 3; c++) { const x = v[i + c]; px[i + c] = !Number.isFinite(x) ? (c === 1 ? 0 : 255) : kind === 'd' ? 255 * (x - least[0]) / ((most[0] - least[0]) || 1) : kind === 'u' || kind === 'i' || kind === 'w' ? (most[c] > 255 ? (x * 37) & 255 : x) : 255 * Math.min(1, Math.max(0, x / top)) ** (1 / 2.2); }
          px[i + 3] = 255;
        }
        const channels = kind === 'd' ? 1 : /^r\d+[a-z]/.test(said.split(' ')[2]) ? 1 : 4;
        lines[line] = `    ${said}: ${Array.from({ length: channels }, (_, c) => `${num(least[c])}..${num(mean[c])}..${num(most[c])}`).join('  ')}${none ? `  ${none} no numbers` : ''} -> ${file}.png`;
        save(`${file}.png`, w, h, px);
      }
    },
  };
}
