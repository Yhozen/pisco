// SPDX-License-Identifier: GPL-2.0-or-later
// The WebGPU back end: interprets the front end's ring (rt/d3d12_cmd.h) on the page's main thread (it never
// blocks: it waits with Atomics.waitAsync and awaits WebGPU's promises). D3D12 state becomes WebGPU passes,
// pipelines and bind groups; CPU-visible buffers are uploaded from guest memory when a submission uses them;
// a present draws the frame into the canvas. Shaders come translated ahead of time (tools/shader-prep.mjs):
// <title folder>/shaders/<container digest>.wgsl + .json, bindings by register (dxil2spv.cpp's scheme). A DXBC
// shader that has none (one the app compiled at run time) is translated here, from the bytes its pipeline state carries.
// A SPIR-V one (Vulkan's) is named by the SHA-256 of its bytes (spirv.js); its pipeline state's trailer gives each
// stage's entry point and specialization constants (WGSL overrides by @id), and a negative-height viewport draws it
// with y not flipped (the override pisco_ysign, rt/d3d12_cmd.h).
// A front end that is not Direct3D 12 (Direct3D 9) sends explicit records instead: explicit.js runs those, on
// the same resources and with the same present.
import { descriptors, OLD } from './descs.js';
import { VERTEX_FORMATS, VERTEX_SIZE } from './vertex-formats.js';
import { countRefreshes } from './refresh.js';
import { GPU } from './cmd.gen.js';
import { Ring, words } from './ring.js';
import { memWrite, memFill, memCopy, memWait } from './memops.js';
import { Counts, EXECUTE_LATE, PART_DRAWS } from './counts.js';
import { Times } from './times.js';
import { Stops } from './stops.js'; import { cameFrom, askedFor } from './copied.js';
import { sentBook, mergeSpans, rangesWith, rangesWithout, rangesPart, word4, fillsInOrder, WRITE_ONLY, READ_LATE } from './sent.js';
import { overComputeLimits } from './compute-limits.js';
import { Addresses } from './addresses.js';
import { pipelineLayouts, sampledIn, firstOnly, nearestIn, ofDirect3D11 } from './layouts.js';
import { startExplicit } from './explicit.js';
import { raysOf } from './rays.js'; import { bytesCopier } from './copy-bytes.js'; import { raysPipelines } from './rays-pipeline.js';
import { viewShape, viewFrom, wrongNumbers } from './view-shape.js';
import { viewFormats } from './view-formats.js';
import { uploads, AFTER } from './uploads.js';
import { joinedSubmits } from './joined.js';
import { piecesOf, encoderOf, cuts } from './pieces.js';
import { lateStorage } from './storage.js';
import { isExplicit } from './records.js';
import { translate, isDxbc, drawnFlat, withoutClipDistances, typedView, typedFault, smallWritten, smallStores, typedBytes, elementBytes, bufferClear, texelWords, texelSize, texelsOnTexture, earlyDepth, layered, severalLayers, allLayers, overStrip as stripShader, inItsRow, pitchOf, ROOM, primitiveIdFrom, primitiveOf, viewsAnywhere, rangeFrom, readingVertices, FETCH, FIRST_SHIFT, EARLY_DEPTH, ROW_TEXELS } from './dxbc2wgsl.js';
import { forNaga, forBrowser } from './dxil-device.js';
import { wideDispatches, ARGS } from './wide.js';
import { answerBlocks } from './answer-blocks.js';
import { isSpirv, shaderDigest, psoTrailer, specValue } from './spirv.js';
import { passProbe as makePassProbe } from './probe.js';
import { floatScan as makeFloatScan } from './floatscan.js';
import { groupCheck } from './group-check.js';
import { pipelinePolicy, pipelineStats, keyOf, stageNames, parseName, withoutPlaces, PipelineRecord, FrameBudget, KeptModules, collection, warmUp, LateShaders, shaderFiles, shippedRecord, sayFirst, pixelIo, vertexFor, commonState, guessDescriptor, isPatches, PATCHES_OF_3, layersAPass, severalNow, depthAlone, stripNow } from './pipelines.js';
// (the name of the fragment stage that has no output: no shader's digest)
const NO_OUTPUT = 'none';
const GROUP_AT_FAULT = /BindGroup(?!Layout)|bind group(?! layout)|Command(Buffer|Encoder)|(Render|Compute)Pass|RenderBundle|submit/i;
const MANY_LISTS = 16;   // (after a frame of more lists, no bytes go by writeBuffer first: Gothic 1 Remake's 70 lists made 640 such calls a frame, each a copy of its own for the browser)
const JOINED = 32;   // (command buffers a submit waits for: joined.js)

const FORMATS = {
  1: 'rgba32float', 2: 'rgba32float', 3: 'rgba32uint', 4: 'rgba32sint', 9: 'rgba16float', 10: 'rgba16float', 11: 'rgba16unorm', 12: 'rgba16uint', 13: 'rgba16snorm', 14: 'rgba16sint',
  15: 'rg32float', 16: 'rg32float', 17: 'rg32uint', 18: 'rg32sint', 19: 'depth32float-stencil8', 20: 'depth32float-stencil8',
  23: 'rgb10a2unorm', 24: 'rgb10a2unorm', 25: 'rgb10a2uint', 26: 'rg11b10ufloat', 27: 'rgba8unorm', 28: 'rgba8unorm', 29: 'rgba8unorm-srgb', 30: 'rgba8uint', 31: 'rgba8snorm', 32: 'rgba8sint',
  33: 'rg16float', 34: 'rg16float', 35: 'rg16unorm', 36: 'rg16uint', 37: 'rg16snorm', 38: 'rg16sint',
  39: 'r32float', 40: 'depth32float', 41: 'r32float', 42: 'r32uint', 43: 'r32sint', 44: 'depth24plus-stencil8', 45: 'depth24plus-stencil8', 46: 'r32float',
  48: 'rg8unorm', 49: 'rg8unorm', 50: 'rg8uint', 51: 'rg8snorm', 52: 'rg8sint', 53: 'r16float', 54: 'r16float', 55: 'depth16unorm', 56: 'r16unorm', 57: 'r16uint', 58: 'r16snorm', 59: 'r16sint',
  60: 'r8unorm', 61: 'r8unorm', 62: 'r8uint', 63: 'r8snorm', 64: 'r8sint', 65: 'r8unorm',
  70: 'bc1-rgba-unorm', 71: 'bc1-rgba-unorm', 72: 'bc1-rgba-unorm-srgb', 73: 'bc2-rgba-unorm', 74: 'bc2-rgba-unorm', 75: 'bc2-rgba-unorm-srgb', 76: 'bc3-rgba-unorm', 77: 'bc3-rgba-unorm', 78: 'bc3-rgba-unorm-srgb',
  79: 'bc4-r-unorm', 80: 'bc4-r-unorm', 81: 'bc4-r-snorm', 82: 'bc5-rg-unorm', 83: 'bc5-rg-unorm', 84: 'bc5-rg-snorm',
  85: 'rgba8unorm', 86: 'rgba8unorm', 87: 'bgra8unorm', 88: 'bgra8unorm', 90: 'bgra8unorm', 91: 'bgra8unorm-srgb', 92: 'bgra8unorm', 93: 'bgra8unorm-srgb',
  94: 'bc6h-rgb-ufloat', 95: 'bc6h-rgb-ufloat', 96: 'bc6h-rgb-float', 97: 'bc7-rgba-unorm', 98: 'bc7-rgba-unorm', 99: 'bc7-rgba-unorm-srgb',
};
// the formats WebGPU lets a texture be bound as storage (its core list; bgra8unorm with a feature): Direct3D 11 lets
// an unordered access view have others (Asteroids' r8unorm), which are then only sampled and drawn into
const STORAGE = new Set(['rgba8unorm', 'rgba8snorm', 'rgba8uint', 'rgba8sint', 'rgba16uint', 'rgba16sint', 'rgba16float',
  'r32uint', 'r32sint', 'r32float', 'rg32uint', 'rg32sint', 'rg32float', 'rgba32uint', 'rgba32sint', 'rgba32float']);
// more formats a storage texture may have with WebGPU's texture-formats-tier1 (written only), and the ones a shader may
// read and write with texture-formats-tier2 (without it: r32float, r32uint, r32sint)
const STORAGE_TIER1 = new Set(['r8unorm', 'r8snorm', 'r8uint', 'r8sint', 'rg8unorm', 'rg8snorm', 'rg8uint', 'rg8sint', 'r16unorm', 'r16snorm', 'r16uint', 'r16sint', 'r16float',
  'rg16unorm', 'rg16snorm', 'rg16uint', 'rg16sint', 'rg16float', 'rgba16unorm', 'rgba16snorm', 'rgb10a2uint', 'rgb10a2unorm', 'rg11b10ufloat']);
const STORAGE_RW = new Set(['r32float', 'r32uint', 'r32sint']);
const STORAGE_RW_TIER2 = new Set(['r8unorm', 'r8uint', 'r8sint', 'rgba8unorm', 'rgba8uint', 'rgba8sint', 'r16uint', 'r16sint', 'r16float', 'rgba16uint', 'rgba16sint', 'rgba16float',
  'rgba32uint', 'rgba32sint', 'rgba32float']);
const RGB32 = { 6: 12, 7: 12, 8: 12 };   // (the texel bytes of formats WebGPU has no texture of: a SPIR-V texel buffer's)
const SRGB = { rgba8unorm: 'rgba8unorm-srgb', 'rgba8unorm-srgb': 'rgba8unorm', bgra8unorm: 'bgra8unorm-srgb', 'bgra8unorm-srgb': 'bgra8unorm',
  'bc1-rgba-unorm': 'bc1-rgba-unorm-srgb', 'bc1-rgba-unorm-srgb': 'bc1-rgba-unorm', 'bc2-rgba-unorm': 'bc2-rgba-unorm-srgb', 'bc2-rgba-unorm-srgb': 'bc2-rgba-unorm', 'bc3-rgba-unorm': 'bc3-rgba-unorm-srgb', 'bc3-rgba-unorm-srgb': 'bc3-rgba-unorm', 'bc7-rgba-unorm': 'bc7-rgba-unorm-srgb', 'bc7-rgba-unorm-srgb': 'bc7-rgba-unorm' };
const BLEND = [null, 'zero', 'one', 'src', 'one-minus-src', 'src-alpha', 'one-minus-src-alpha', 'dst-alpha', 'one-minus-dst-alpha', 'dst', 'one-minus-dst', 'src-alpha-saturated', null, null, 'constant', 'one-minus-constant', 'src1', 'one-minus-src1', 'src1-alpha', 'one-minus-src1-alpha'];
const BLEND_OP = [null, 'add', 'subtract', 'reverse-subtract', 'min', 'max'];
const COMPARE = [null, 'never', 'less', 'equal', 'less-equal', 'greater', 'not-equal', 'greater-equal', 'always'];
const STENCIL_OP = [null, 'keep', 'zero', 'replace', 'increment-clamp', 'decrement-clamp', 'invert', 'increment-wrap', 'decrement-wrap'];
// how many primitives n vertices make, by topology (points, lines, a strip of them, triangles, a strip of them), and the
// vertices of one: for a geometry shader that makes triangles
const primitives = (topology, n) => ({ 1: n, 2: n >> 1, 3: Math.max(0, n - 1), 4: Math.floor(n / 3), 5: Math.max(0, n - 2) }[topology] ?? 0), VERTICES_OF = { 1: 1, 2: 2, 3: 2, 4: 3, 5: 3 };
const LONGEST_STRIP = 1024;   // (indices: each vertex of such a draw looks for the strip's start among those before it)
const TOPOLOGY = { 1: 'point-list', 2: 'line-list', 3: 'line-strip', 4: 'triangle-list', 5: 'triangle-strip' };
const ADDRESS = [null, 'repeat', 'mirror-repeat', 'clamp-to-edge', 'clamp-to-edge', 'clamp-to-edge'];
const isDepth = (f) => f && f.startsWith('depth');
// colour formats WebGPU can render to without optional features
const renderableAlways = (f) => f && !isDepth(f) && !/snorm|^bc|rg11b10|rgb9e5|16unorm/.test(f);
// a render target of a signed or 16-bit normalized format, where the device cannot draw into those: the float
// format with the same channels, which holds every value of it (not clamped to the format's range)
const DRAWN_AS = { rgba8snorm: 'rgba16float', rg8snorm: 'rg16float', r8snorm: 'r16float', rgba16snorm: 'rgba16float', rg16snorm: 'rg16float', r16snorm: 'r16float',
  rgba16unorm: 'rgba16float', rg16unorm: 'rg16float', r16unorm: 'r16float' };
const blockOf = (f) => (f && f.startsWith('bc') ? 4 : 1);
const WORK = new Set([GPU.L_DRAW, GPU.L_DRAW_INDEXED, GPU.L_DRAW_INDEXED_X, GPU.L_DRAW_INDIRECT, GPU.L_DRAW_INDEXED_INDIRECT, GPU.L_DISPATCH, GPU.L_DISPATCH_INDIRECT, GPU.L_RAYS_BUILD, GPU.L_RAYS_DISPATCH]);
const L_CONSTANTS = GPU.L_CONSTANTS, L_DRAW = GPU.L_DRAW, L_DRAW_INDEXED = GPU.L_DRAW_INDEXED, L_SCISSORS = GPU.L_SCISSORS, L_VIEWPORTS = GPU.L_VIEWPORTS;
const L_TABLE = GPU.L_TABLE, L_BLEND_FACTOR = GPU.L_BLEND_FACTOR, L_STENCIL_REF = GPU.L_STENCIL_REF;
const u64 = (lo, hi) => hi * 4294967296 + lo; // GPU addresses fit a double
// A vertex buffer's slot when a list says what is in it (was: what it had; a size of 0: nothing): one told what it has
// stays the same object, with the place a draw found for it (f, good for the resources of epoch). BioShock Remastered
// sets its 7 slots at each draw, 79 % of them to what they had (docs/bioshock.md#the-frame-rate-at-the-dock)
export const vertexSlot = (was, va, size, stride) => (!size ? null : was && was.va === va && was.size === size && was.stride === stride ? was : { va, size, stride, epoch: -1, f: null });

// ---- root signatures (RTS0, versions 1.0 and 1.1) ----
function findPart(b, fourcc) {
  if (b.length >= 32 && String.fromCharCode(...b.subarray(0, 4)) === 'DXBC') {
    const dv = new DataView(b.buffer, b.byteOffset, b.byteLength), n = dv.getUint32(28, true);
    for (let i = 0; i < n; i++) { const o = dv.getUint32(32 + 4 * i, true); if (String.fromCharCode(...b.subarray(o, o + 4)) === fourcc) return b.subarray(o + 8, o + 8 + dv.getUint32(o + 4, true)); }
    return null;
  }
  return b;
}
export function parseRootSignature(bytes) {
  const b = findPart(bytes, 'RTS0'); if (!b) return null;
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength), r = (o) => dv.getUint32(o, true);
  const version = r(0), params = [], samplers = [];
  for (let i = 0; i < r(4); i++) {
    const at = r(8) + 12 * i, type = r(at), vis = r(at + 4), p = r(at + 8);
    if (type === 0) {
      const ranges = []; let next = 0;
      for (let k = 0; k < r(p); k++) {
        const q = r(p + 4) + (version >= 2 ? 24 : 20) * k;
        const count = r(q + 4), off = r(q + (version >= 2 ? 20 : 16));
        const start = off === 0xFFFFFFFF ? next : off;
        ranges.push({ type: r(q), count, base: r(q + 8), space: r(q + 12), offset: start });
        next = start + (count === 0xFFFFFFFF ? 0 : count);
      }
      params.push({ type, vis, ranges });
    } else if (type === 1) params.push({ type, vis, reg: r(p), space: r(p + 4), num: r(p + 8) });
    else params.push({ type, vis, reg: r(p), space: r(p + 4) });
  }
  for (let i = 0; i < r(12); i++) {
    const at = r(16) + 52 * i;
    samplers.push({ filter: r(at), u: r(at + 4), v: r(at + 8), w: r(at + 12), aniso: r(at + 20), compare: r(at + 24), maxLod: dv.getFloat32(at + 36, true), reg: r(at + 40), space: r(at + 44) });
  }
  return { params, samplers };
}

// the app layout of a texture in guest memory (rt/gdk/d3d12.c d3d12_footprints(): subresources one after another,
// 512-byte aligned, rows 256-byte aligned): [{offset, pitch, rows, width, height, depth, mip, layer}]
const BYTES = { 'rgba32float': 16, 'rgba32uint': 16, 'rgba32sint': 16, 'rgba16float': 8, 'rgba16unorm': 8, 'rgba16uint': 8, 'rgba16snorm': 8, 'rgba16sint': 8, 'rg32float': 8, 'rg32uint': 8, 'rg32sint': 8,
  'rg8unorm': 2, 'rg8uint': 2, 'rg8snorm': 2, 'rg8sint': 2, 'r16float': 2, 'r16unorm': 2, 'r16uint': 2, 'r16snorm': 2, 'r16sint': 2, 'depth16unorm': 2, 'r8unorm': 1, 'r8uint': 1, 'r8snorm': 1, 'r8sint': 1 };
const texelBytes = (f) => (f.startsWith('bc1') || f.startsWith('bc4') ? 8 : f.startsWith('bc') ? 16 : BYTES[f] ?? 4);
// the bytes of a texture's texel or block that a copy through a buffer takes as they are; 0: the texture has other bits
// than the app's (it is made in another format: DRAWN_AS, a depth format in the place of another), or WebGPU does not
// copy them (depths of 24 bits, depths with a stencil)
const plainBytes = (r) => (r.format === 'depth32float' || r.format === 'depth16unorm' || (!isDepth(r.format) && r.format === FORMATS[r.dxgi]) ? texelBytes(r.format) : 0);
export function titleLayout(r) {
  const out = []; let off = 0; const bl = blockOf(r.format), bpe = texelBytes(r.format);
  const layers = r.dim === 3 ? 1 : r.depth;
  for (let layer = 0; layer < layers; layer++) for (let mip = 0; mip < r.mips; mip++) {
    const w = Math.max(1, r.width >> mip), h = Math.max(1, r.height >> mip), d = r.dim === 3 ? Math.max(1, r.depth >> mip) : 1;
    const rows = Math.ceil(h / bl), pitch = Math.ceil(Math.ceil(w / bl) * bpe / 256) * 256;
    off = Math.ceil(off / 512) * 512;
    out.push({ offset: off, pitch, rows, width: w, height: h, depth: d, mip, layer });
    off += pitch * rows * d;
  }
  return { subs: out, size: off };
}

// A render pass that is drawn into each layer of its targets (docs/spec/shaders.md#a-layer-of-the-target): what is set and
// drawn is kept, and played at its end into `first`, an open pass into the first layer, and into a pass of each of `descs`,
// the other layers'. row: the vertex buffer that says which layer it is, 8 bytes each. Where every pipeline has one for
// several layers a pass (several: made beside it, in the background) and the draws are small, it is played once for so
// many layers (severalNow, pipelines.js). size: the pixels of a layer; again: the first layer's pass once more, as `first` left it; count: stats.layers;
// drawn: told each pipeline for several layers that is drawn with; whole: gives the passes into many layers at once, or null (allAt); strip: of depth alone, draws all of it in another way and
// gives true, or does nothing and gives false (overStrip); null: there is a colour target
class LayerPass {
  constructor(enc, first, descs, row, size, again, count, drawn, strip, whole) { Object.assign(this, { enc, first, descs, row, size, again, count, drawn, strip, whole, layers: descs.length + 1, ops: [] }); }
  setBindGroup(i, bg, off, start, n) { if (off) this.ops.push(['setBindGroup', [i, bg, off.slice(start, start + n), 0, n]]); else this.ops.push(['setBindGroup', [i, bg]]); }   // (the places are in an array that is written again)
  play(p, k, several) {
    for (const [what, a] of this.ops) if (what === 'setVertexBuffer' && a[1] === this.row) p.setVertexBuffer(a[0], this.row, 8 * k, 8); else if (several && what === 'setPipeline') { p.setPipeline(a[0].several.pl); this.drawn(a[0].several.pl); } else p[what](...a);
    p.end(); this.count.passes++;
  }
  // all its layers in one pass, or a few of many each, on a device that can (whole: those passes, once every pipeline has its form for it; allAt)
  atOnce() {
    const all = this.whole?.(this); if (!all) return false; let k = 0;
    for (const d of all) {
      const p = this.enc.beginRenderPass(d);
      for (const [what, a] of this.ops) if (what === 'setVertexBuffer' && a[1] === this.row) p.setVertexBuffer(a[0], this.row, 8 * k, 8); else if (what === 'setPipeline') { const pl = a[0].views.get(d.views); p.setPipeline(pl); this.drawn(pl); } else p[what](...a);
      p.end(); this.count.passes++; this.count.whole++; k += d.views;
    }
    return true;
  }
  end() {
    if (this.atOnce() || this.strip?.(this)) return;
    const how = severalNow(this.ops, this.layers, this.size), n = this.layers, m = how?.layers, desc = (k) => (k ? this.descs[k - 1] : this.again());
    // (from the first layer on, or, where fewer are left over so, from the second: the first's pass is open already)
    let k = 0; if (how && 1 + Math.floor(n / m) + n % m <= 1 + Math.floor((n - 1) / m) + (n - 1) % m) { this.first.end(); this.count.passes++; } else this.play(this.first, k++, false);
    while (k < n) {
      if (!how || k + m > n) { this.play(this.enc.beginRenderPass(desc(k)), k++, false); continue; }
      const colorAttachments = []; for (let j = 0; j < m; j++) { const c = desc(k + j).colorAttachments; for (let i = 0; i < how.targets; i++) colorAttachments.push(c[i]); }
      this.play(this.enc.beginRenderPass({ label: 'layers', colorAttachments }), k, true); this.count.several++; k += m;
    }
  }
}
for (const what of ['setPipeline', 'setVertexBuffer', 'setIndexBuffer', 'setViewport', 'setScissorRect', 'setBlendConstant', 'setStencilReference', 'draw', 'drawIndexed', 'drawIndirect', 'drawIndexedIndirect']) LayerPass.prototype[what] = function (...a) { this.ops.push([what, a]); };

// The host's picture options (docs/rendering.md), none of them the app's doing:
//   scale        the render scale, 1 to 4: a target a front end says may be drawn larger (GPU_RESOURCE_SCALABLE:
//                Direct3D 9's and OpenGL's) has that many texels a pixel each way. Records keep the app's pixels
//   aniso        anisotropic filtering, 2 to 16, for every sampler the app filters linearly (0: the app's own; 1: none, not even the app's)
//   displaySize  (frame width, height) -> the canvas's size in the display's pixels, or null: the frame's own. The
//                frame is then drawn into the canvas by area (present), not stretched by the page
// and a switch: `before` (SW_GPU_DRAWS=before) draws an explicit record and reads the ring as before this work
// (explicit.js drawBefore, ring.js runBefore), to tell a fault or a slowdown of the new path from one of the rest;
// `verify` (SW_GPU_VERIFY): what was sent of a buffer is checked against guest memory at each use (sent.js);
// `capture`: a GPU capture (capture.js, SW_GPU_CAPTURE) that sees each record before it is handled
// Pipelines (pipelines.js, docs/rendering.md#pipelines): `pipelines` the policy for a draw whose pipeline is not made
// (wait, skip, or a frame's time in ms: pipelines.js); `records` texts (or a promise of them) of pipeline records whose pipelines are made at the start, in
// the background (with the image's shaders/pipelines.txt, unless `warm` is false); `foresight` false: no pipeline
// guessed for a pixel shader when the app makes it (GPU_R_SHADER_MADE); `savePipelines(text)`, called now
// and then with this run's record, the given records' pipelines with it (the page keeps it in its own storage);
// `shaderStore` { get(digest), put(digest, { code, info }) }: where the shaders translated here are kept for later runs
// `translator`(bytes, geometry): a promise of { code, info } for a shader of shader model 6 that has no translation (dxil-translate.js); null: there is none
// `hitches`: each frame of at least so many ms is logged with what it waited for (stops.js); 0: none, and nothing is timed
// `storage`: 'written': a render target a shader may write gets the usage for it at the first such write (storage.js); 'made': when it is made
// `pieces`: a segment is sent in pieces of so many passes (pieces.js); 0: in one, null: as the device and the app need it
const WIDE = ['wgpu-shader-int64', 'wgpu-shader-int64-atomic-all-ops', 'wgpu-texture-int64-atomic'];   // (64-bit integers, and atomic operations on them)
export async function startBackend({ memory, ring: ringAddr, wide = false, device, canvas, dir, log = console.log, onFrame = null, keepAll = false, onShot = null, onPresent = null, fetchFile = fetch, onUntranslated = null, passProbe = null, floatScan = null, apart: takeApart = null, scale = 1, aniso = 0, displaySize = null, before = false, verify = false, capture = null,
  pipelines = 'wait', records = [], warm = true, foresight = true, savePipelines = null, shaderStore = null, translator = null, hitches = 0, pieces = null, storage = 'written' }) {
  scale = Math.max(1, Math.min(4, Math.floor(+scale || 1))); aniso = Math.max(0, Math.min(16, Math.floor(+aniso || 0)));
  const ring = new Ring(memory, ringAddr, wide, (device.features.has('texture-compression-bc') ? GPU.FEATURE_BC : 0) | (device.features.has('timestamp-query') ? GPU.FEATURE_TIMESTAMP : 0) | (device.rays ? GPU.FEATURE_RAYS : 0) | (device.features.has('texture-formats-tier1') ? GPU.FEATURE_FORMATS : 0) | (device.features.has('shader-f16') && device.features.has('wgpu-shader-i16') ? GPU.FEATURE_16BIT : 0)
    | (WIDE.every((f) => device.features.has(f)) || device.features.has('atomic-vec2u-min-max') ? GPU.FEATURE_INT64 : 0) | (device.features.has('subgroups') && device.waves ? GPU.FEATURE_WAVES | Math.log2(device.waves[0]) << GPU.FEATURE_WAVE_LEAST_SHIFT | Math.log2(device.waves[1]) << GPU.FEATURE_WAVE_MOST_SHIFT : 0)), g = ring.g;
  if (typeof requestAnimationFrame === 'function') countRefreshes(ring, GPU.H_REFRESHES);
  // The log of long frames (stops.js). answered(p): the ring waits for something the GPU gives back. The waits it does not
  // wrap are seen as the page's own time: a timestamp's first submit, the debug aids' (probe, floatscan), a capture's
  const stops = hitches > 0 ? new Stops({ least: hitches, say: (l) => console.log(l) }) : null, answered = stops ? (p) => stops.wait('answers', p) : (p) => p;
  if (stops) {
    ring.around = (kind, p) => stops.wait(kind, p);
    for (const [call, kind] of [['writeTexture', 'textures'], ['writeBuffer', 'buffers'], ['submit', 'submits']]) {
      const f = device.queue[call]; device.queue[call] = function (...a) { const t0 = performance.now(); try { return f.apply(this, a); } finally { stops.spent(kind, performance.now() - t0); } };
    }
  }
  // what is sent of buffers in guest memory, and the account of all that is sent (sent.js); copies: what was sent of
  // large buffers compared page by page
  const place = { head: () => ring.word(GPU.H_HEAD), at: () => ring.at };
  const book = sentBook({ memory, wide, g, log, verify, place, write: (r, off, buf, from, n) => writeFrom(r.gpu, off, buf, from, n) }), copies = book.copies;
  // The device is lost (GPU_H_LOST): the app is told before anything it waits for moves on. gone(): something failed, is
  // that why? A promise that fails may do so a little before the device says that it is lost: 1 s is given it, once
  let patience = 1000;
  let over = false; const lost = () => { over = true; ring.set(GPU.H_LOST, 1); return true; }, isLost = device.lost.then(lost);
  const gone = async () => { if (over) return true; const is = await Promise.race([isLost, new Promise((r) => setTimeout(r, patience, false))]); if (!is) patience = 50; return is; };
  // A buffer of the GPU's mapped to be read: true, or false when its bytes do not come. And the work sent so far done, or
  // never to be (a GPU process that ended). Neither is ever rejected: the app would wait for ever for what comes after
  const mapped = (b) => b.mapAsync(GPUMapMode.READ).then(() => true, async (e) => { if (!await gone()) log(`gpu: bytes that were to be read back did not come: ${e.message}`); return false; });
  let segmentsThen = 0;
  const joined = joinedSubmits(device, device.queue.writeBuffers ? 1 : JOINED);
  const blocks = answerBlocks();
  const workDone = () => new Promise((r) => joined.later(() => device.queue.onSubmittedWorkDone().then(r, () => r())));
  // (what a record throws on a lost device is not the app's end: a buffer that cannot be made there, say. The first is said)
  let threw = 0;
  ring.failed = async (e) => { const is = await gone(); if (is && !threw++) log(`gpu: the device is lost, and a record failed: ${e?.message ?? e}`); return is; };
  const res = new Map(), rootsigs = new Map(), psos = new Map(), shaders = new Map(), queryHeaps = new Map();
  const clipDistances = device.features.has('clip-distances');   // (SV_ClipDistance; requested by the page)
  // the formats this device can have a storage texture of, and of those the ones a shader may read and write
  const storable = (f) => STORAGE.has(f) || (f === 'bgra8unorm' && device.features.has('bgra8unorm-storage')) || (STORAGE_TIER1.has(f) && device.features.has('texture-formats-tier1'));
  // the colour formats this device can draw into: texture-formats-tier1 adds the signed and the 16-bit normalized ones
  const tier1 = device.features.has('texture-formats-tier1');
  const renderable = (f) => renderableAlways(f) || (tier1 && f && !isDepth(f) && /snorm|16unorm/.test(f)) || (f === 'rg11b10ufloat' && device.features.has('rg11b10ufloat-renderable'));
  // (readWrite: the native host's device says it of each format)
  const readWritable = (f) => STORAGE_RW.has(f) || device.readWrite?.has(f) || (STORAGE_RW_TIER2.has(f) && device.features.has('texture-formats-tier2'));
  const vas = new Addresses(); // buffers by address: those that have one (Direct3D 9's and OpenGL's have none: their records name a buffer by its id)
  // What was worked out from resources and kept (bindGroups, constants) is old when they change. A resource destroyed says so
  // itself (r.gone). resEpoch counts the changes that make all of it old: a resource renamed; one made where something was
  // kept that found none (lacked), with the id of another, or at an address inside one; and DEAD_KEPT destroyed, so that the
  // dead are let go. (A game makes and destroys some in most frames: each made every binding of every draw old)
  // rec: while a draw's binding is worked out, what it did that a draw must do again, bindGroups
  let resEpoch = 0, goneCount = 0, lacked = false, dead = 0, rec = null;   // (goneCount: resources that are gone, ever)
  const DEAD_KEPT = 1024;
  const errors = { count: 0, kinds: {} };   // (kinds: how many of each, by its first line with its numbers as #; 50 kinds at most)
  const probe = passProbe ? makePassProbe(passProbe, { device, log }) : null, viewOf = new WeakMap(); // (?passprobe: probe.js)
  let scan = floatScan ? makeFloatScan(floatScan, { device, log }) : takeApart?.({ device, log }) ?? null;   // (?floatscan: floatscan.js; or asked for from the console)
  // (the first 20, then each other first line once: a later kind of error is not hidden behind an early one's repeats)
  let errorKinds = 0, refusedOnce = false;
  const refused = (m) => { errors.count++; const k = 'a bind group was refused'; errors.kinds[k] = (errors.kinds[k] ?? 0) + 1; log(m); };
  device.onuncapturederror = (e) => {
    if (!refusedOnce && /\bSubmit\b|CommandBuffer/.test(e.error.message)) { refusedOnce = true; joined.apart(); if (!device.queue.writeBuffers) log('gpu: a submit was refused: from here on each list goes alone'); }
    const m = e.error.message, k = m.split('\n')[0].replace(/\d+/g, '#'), known = k in errors.kinds;
    if (errors.count++ < 20 || (!known && errorKinds < 50)) log(`gpu: WebGPU error: ${m}`);
    if (known || errorKinds++ < 50) errors.kinds[k] = (errors.kinds[k] ?? 0) + 1;
    // (the first error in which a group may be at fault: all are made again, each checked, group-check.js. One of a layout or a
    // pipeline alone is none: the check costs an answer a group from then on, 180 a frame in Gothic 1 Remake)
    if (!checked.on && GROUP_AT_FAULT.test(m)) { checked.on = true; groupAge++; sweepGroups(true); }
  };
  const ctx = canvas.getContext('webgpu'), canvasFormat = navigator.gpu.getPreferredCanvasFormat();
  // (the canvas's sRGB view: what present writes through when it averages a frame as light)
  // (a browser that takes no view format for a canvas: the averages are then of the colours as they are)
  let canvasLight = SRGB[canvasFormat] && displaySize ? SRGB[canvasFormat] : null;
  try { ctx.configure({ device, format: canvasFormat, alphaMode: 'opaque', viewFormats: canvasLight ? [canvasLight] : [] }); }
  catch (e) { if (!canvasLight) throw e; canvasLight = null; ctx.configure({ device, format: canvasFormat, alphaMode: 'opaque' }); }
  let samplerCache = new Map(), pipelineCache = new Map(), presents = 0, lastPresent = 0;
  // (a turn of the thread's loop: what waits to run, as a count read back, runs before it comes back)
  const PART_MS = 2, CUT_WORDS = 4096; let letGo = 0;   // (letGo: when it last had one)
  const bell = new MessageChannel(); let rung = null; bell.port1.onmessage = () => rung();
  const turn = () => new Promise((r) => { rung = r; bell.port2.postMessage(0); });
  const counts = new Counts(ring, (id) => res.get(id), (r, offset, n) => book.stale(r, offset, n), device.queue.writeBuffers ? device.answersDue : undefined), times = new Times(device, Math.max(counts.atMost, device.answersDue ?? 0) + 1, gone);   // (occlusion queries; timestamps)
  // settled(): when the frames read back for onFrame so far have been given to it (the page waits for it before it
  // says the app ended: an app that ends at a frame, SW_EXIT_FRAMES, would lose its last one)
  const inflight = new Set();
  const stats = { executes: 0, draws: 0, presents: 0, segments: 0, parts: 0, turns: 0, cuts: 0, owedWaits: 0, readbacks: 0, errors, skipped: {}, settled: () => { stops?.end(); return Promise.all([...inflight, saveRecord(true)]); }, fileCall: (c) => stops?.read(c), stops: () => stops?.frames() ?? [], scale, aniso, frameGaps: { longest: 0, over50: 0, over250: 0 },
    scaled: { targets: 0, depthAlts: 0, writes: 0, reads: 0 },   // (the render scale: targets drawn larger, and what was done for them)
    compute: { dispatches: 0, passes: 0, ahead: 0, waits: 0, waited: 0, longest: 0 },   // (dispatches, and the compute passes they are in; their pipelines asked for ahead of them, and the times and the ms the ring waited for one, or for its shader)
    computeLine: () => { const c = stats.compute; return c.dispatches ? `gpu compute: ${c.dispatches} dispatches in ${c.passes} passes; ${stats.pipes.compute} pipelines (${c.ahead} ahead of their dispatches), ${c.waits} waits of ${Math.round(c.waited)} ms in all (the longest ${Math.round(c.longest)} ms)` : ''; },
    // (textures copied for shaders that read or write them as WebGPU does not: texelsOf, bitsAs, numbersAs; and level by level depthAsFloat, floatAsDepth)
    copies: { texels: { copies: 0, bytes: 0 }, bits: { copies: 0, bytes: 0 }, numbers: { copies: 0, bytes: 0 }, floats: { copies: 0, bytes: 0 }, depths: { copies: 0, bytes: 0 }, formats: { copies: 0, bytes: 0 }, own: { copies: 0, bytes: 0 } },   // (formats: copies the app asked for, copyThrough; own: asItWas)
    copiesLine: () => {
      const n = Math.max(1, stats.presents), of = ([k, what]) => { const c = stats.copies[k]; return c.copies ? [`${what} ${c.copies} (${(c.copies / n).toFixed(2)} a frame, ${(c.bytes / n / 1048576).toFixed(2)} MiB)`] : []; };
      const parts = Object.entries({ texels: 'texels as words for shaders', bits: "bits read in a view's format", numbers: 'numbers in a format with a filter, or a stencil', floats: 'levels of depth buffers read as floats', depths: 'levels of float textures compared as depths', formats: 'copies between textures of two formats' }).flatMap(of); return parts.length ? `gpu copies: ${parts.join('; ')}` : '';
    },
    layers: { draws: 0, passes: 0, several: 0, whole: 0, strips: 0 },   // (draws whose vertex shader chooses the target's layer, of targets of several, and the passes they took, several of those of more than one layer: drawLayers, LayerPass; and how often their depths were drawn over a strip of the layers: overStrip)
    geometryLine: () => (stats.primitives ? `gpu geometry: ${stats.primitives.draws} draws whose geometry shader makes triangles, ${stats.primitives.calls} calls of it${stats.primitives.indirect ? `, and those of ${stats.primitives.indirect} indirect ones` : ''}` : ''),
    layersLine: () => (stats.layers.draws ? `gpu layers: ${stats.layers.draws} draws whose shaders choose the target's layer, in ${stats.layers.passes} passes${stats.layers.several || stats.layers.strips ? ` (${[stats.layers.several && `${stats.layers.several} of several layers each`, stats.layers.strips && `${stats.layers.strips} times over a strip of the layers`].filter(Boolean).join(', ')})` : ''}` : ''),
    bare: { draws: 0, passes: 0 },   // (draws with neither a colour target nor a depth buffer, and their passes: beginBare)
    bareLine: () => (stats.bare.draws ? `gpu no target: ${stats.bare.draws} draws without a render target, in ${stats.bare.passes} passes` : ''),
    viewBytes: { straight: 0, padded: 0 },   // (of the views copied for shaders, uniformCopy)
    sent: book.stats, sentLine: () => book.line() + (stats.uniformCopies ? `; ${stats.uniformCopies} copies of views read as uniform buffers or through textures, ${stats.viewBytes.straight} bytes straight from the buffer and ${stats.viewBytes.padded} through a padded one` : ''),   // (what was sent to the GPU, sent.js)
    queriesLine: () => counts.line() && `${counts.line()}; ${stats.parts} parts of lists sent before the list's end, ${stats.cuts} after a copy the app reads (${stats.segments} submits of lists in all), ${stats.owedWaits} waits for bytes owed that later work of the list takes, the thread let go ${stats.turns} times in a list`,   // (counts.js)
    timesLine: () => times.line(),   // (times.js)
    get pipelines() { return this.pipes?.made ?? 0; }, shot: (name) => mark(`shot ${name}`) };   // (pipelines made, pipelines.js; the frame presented last, to onShot)
  // bind groups: each pipeline's layouts kept, and a group of the same objects made once (a draw each made one, at
  // hundreds of draws a frame). Kept across segments and frames: a group is keyed by its objects, and a destroyed
  // resource's are never bound again (a new resource has new ones); the groups not asked for in 64 presents are dropped
  // (a tree of maps: the layout, then each binding's object, a buffer's as the buffer, its offset and its size; at its
  // end {bg, used}, used the frame it was last asked for. Every 64 presents the groups not asked for in them are
  // dropped, a destroyed resource's among them, and the maps left empty. A key string made and hashed each draw was
  // the largest cost of a draw whose set changed from the last)
  const checked = groupCheck({ device, log: refused });
  // (a refused group's shaders, and what each of its slots held)
  const whoOf = (pl, group, entries, ks, list) => `shaders ${pl.stages.map((x) => x?.digest ?? '-').join(' ')}, group ${group}: ` + entries.map(({ binding, resource: x }, j) => {
    const { b, type } = list[ks[j]], i = viewOf.get(x), slot = { cbv: 'b', srv: 't', uav: 'u', sampler: 's' }[b.kind] ?? b.kind;
    return `${binding} (${slot}${b.register}${type ? ` as ${type}` : ''}): ${i ? `${i.r.format} ${i.r.width}x${i.r.height}x${i.r.depth}, level ${i.mip}, layer ${i.slice}, ${i.r.samples || 1} samples` : x.buffer ? `a buffer of ${x.buffer.size} bytes, ${x.size ?? 'the rest'} from ${x.offset ?? 0}` : 'a sampler or an empty slot'}`;
  }).join('; ').slice(0, 1500);
  // The bind groups made, found again by a hash of the layout and of what they bind, then compared thing by thing: a leaf
  // {layout, things, bg, used: the frame it was last asked for, next: one of the same hash}. A thing's number (hid) is kept
  // on it: an object's its own, a buffer binding's its buffer's, offset's and size's. (As maps in maps, one for each thing
  // bound, making and sweeping them was a tenth of the page's work in Shadow of the Tomb Raider's market)
  const groupTable = new Map(); let groupFrame = 0, groupLeaves = 0, groupAge = 0, nextHid = 1;
  const mixed = (h, x) => { h = Math.imul(h ^ x, 0x9E3779B1); return h ^ h >>> 15; };
  const hidOf = (x) => x.hid ??= x.buffer ? mixed(mixed(hidOf(x.buffer), x.offset ?? 0), x.size ?? -1) : mixed(0, nextHid++);
  const sameThing = (a, b) => a === b || (!!a && !!b && !!a.buffer && a.buffer === b.buffer && (a.offset ?? 0) === (b.offset ?? 0) && a.size === b.size);
  // (n things: things[k], or things[ks[k]])
  const groupHash = (layout, things, n, ks) => { let h = hidOf(layout); for (let j = 0; j < n; j++) h = mixed(h, hidOf(things[ks ? ks[j] : j])); return h & 0x3FFFFFFF; };
  const groupFound = (hash, layout, things, n, ks) => {
    for (let l = groupTable.get(hash); l; l = l.next) {
      if (l.layout !== layout || l.things.length !== n) continue;
      let j = 0; while (j < n && sameThing(l.things[j], things[ks ? ks[j] : j])) j++;
      if (j === n) return l;
    }
    return null;
  };
  const groupKept = (hash, layout, things, bg) => {
    if (groupLeaves >= 65536) sweepGroups(true);   // (an app that never presents)
    groupLeaves++; const l = { layout, things, bg, used: groupFrame, next: groupTable.get(hash) }; groupTable.set(hash, l); return l;
  };
  const sweepGroups = (all) => {
    if (all) { groupTable.clear(); groupLeaves = 0; return; }
    for (const [hash, first] of groupTable) {
      let head, n = 0; for (let l = first, next; l; l = next) { next = l.next; if (l.used < groupFrame - 64) n++; else { l.next = head; head = l; } }
      if (n) { groupLeaves -= n; if (head) groupTable.set(hash, head); else groupTable.delete(hash); }
    }
  };
  const nextGroups = () => { wideOnes.frame(); if (++groupFrame % 64 === 0) sweepGroups(false); };
  // a buffer full of a word, for fills on the GPU: 4 KiB to 1 MiB, copied as often as a fill is long. The last 8 kept;
  // one that goes is for the caller to end once the GPU is done (old: the segment's temps)
  const fills = new Map();
  const filled = (word, n, old) => {
    const size = Math.max(4096, Math.min(1048576, 2 ** Math.ceil(Math.log2(n)))); let b = fills.get(word);
    fills.delete(word);
    if (!b || b.size < size) {
      if (b) old.push(b);
      b = device.createBuffer({ size, usage: GPUBufferUsage.COPY_SRC, mappedAtCreation: true });
      new Uint32Array(b.getMappedRange()).fill(word); b.unmap();
    }
    fills.set(word, b); if (fills.size > 8) { const [k, b] = fills.entries().next().value; fills.delete(k); old.push(b); }
    return b;
  };
  const ID = Symbol('id'); let nextId = 1;
  const idOf = (o) => o[ID] ??= nextId++;
  // What descriptors were worked out to (bindGroups), found again by a hash of their words: a table for each kind of
  // binding, not for each pipeline's (2,000 pipelines of 15 bindings each had 8,192 places each: hundreds of MB). All
  // of it is old once resEpoch has changed: it is emptied then. An entry rests on the words, and on the resource they name
  // being there: pipelines of other root signatures, draws and dispatches have the same
  const descTables = new Map(), DESC_PLACES = 8192, descs = descriptors(memory, wide, log), setsOf = [[], []];   // (setsOf: the sets by their index, those of descs' newer table and of its older: recall)
  const descTable = (key) => { let t = descTables.get(key); if (!t) descTables.set(key, t = { epoch: -1, places: new Array(DESC_PLACES).fill(null), all: new Map() }); return t; };
  // a pipeline's bindings, worked out once: each group and binding as the first stage that has it, what kind of
  // descriptor and texture dimension it takes, and whether some stage may write it (a UAV; a SPIR-V storage buffer
  // every stage reads only is not read back). groups: [group, its bindings' indices in list], in order
  const bindingsOf = (pl) => pl.bindings ??= (() => {
    const list = [], groups = [], seen = new Set(), own = pl.own, cbs = own ? [] : null, unfiltered = nearestIn(pl.stages);
    for (let si = 0; si < pl.stages.length; si++) for (const b of pl.stages[si].info.resources) {
      const stg = pl.stages[si], gkey = `${b.group}/${b.binding}`;
      if (seen.has(gkey)) continue;
      seen.add(gkey);
      const vis = b.vis ?? pl.visibility?.[si] ?? 0;   // (a geometry shader's, in the vertex shader's module: dxbc2wgsl.js besideVertex)
      if (own && (b.kind === 'cbv' || b.kind === 'asked')) { cbs.push({ b, vis, need: own.sizes.get(gkey) }); continue; }
      const writes = b.kind === 'uav' && !pl.stages.every((s2) => { const o = s2.info.resources.find((q) => q.group === b.group && q.binding === b.binding); return !o || o.readonly; });
      const type = stg.types[gkey] || '', isBuffer = type.startsWith('array') || type.startsWith('ptr') || !!stg.buffers?.has(gkey);
      const dimension = type.startsWith('texture_cube_array') ? 'cube-array' : type.startsWith('texture_cube') || type.startsWith('texture_depth_cube') ? 'cube' : type.includes('2d_array') ? '2d-array' : type.startsWith('texture_3d') || type.includes('storage_3d') ? '3d' : type.startsWith('texture_1d') || type.includes('storage_1d') ? '1d' : '2d';
      const descKind = { srv: GPU.D_SRV, uav: GPU.D_UAV, uavsize: GPU.D_UAV, srvfirst: GPU.D_SRV, uavfirst: GPU.D_UAV, sampler: GPU.D_SAMPLER, cbv: GPU.D_CBV }[b.kind];   // (not of an acceleration structure: GPU_D_RAYS)
      (groups[b.group] ??= [b.group, []])[1].push(list.length);
      const uniform = b.kind === 'srv' && +/^array<vec4<u32>, (\d+)>$/.exec(type)?.[1] * 16 || 0;   // (a buffer read as a uniform one: its bytes)
      // (of all the stages that read it: they have one entry in the layout. alone: no sampler reads it, and its loads take
      // the first component)
      const readers = pl.stages.filter((s2) => s2.types[gkey]), filtered = readers.some((s2) => s2.through?.has(gkey)), alone = !filtered && readers.every((s2) => s2.firsts?.has(gkey)), nearest = b.kind === 'sampler' && unfiltered.has(gkey);
      // (how a buffer's view that starts anywhere is bound, and for a uniform that says where it starts, how that buffer's
      // is: 'length' when a stage needs that, else 'exact')
      const of = b.kind.endsWith('first') ? `${b.group}/${b.binding - FIRST_SHIFT}` : gkey, hows = pl.stages.map((s2) => s2.info.resources.find((q) => `${q.group}/${q.binding}` === of)?.anywhere), anywhere = hows.includes('length') ? 'length' : hows.includes('exact') ? 'exact' : '';
      // (what a descriptor becomes rests on these, and for a buffer read as a uniform one or through a texture on the shader: its size, and its name in the log)
      const table = descTable([b.kind, type, isBuffer, writes, dimension, filtered, nearest, !!b.texels, !!b.texel, !!stg.info.spirv, anywhere, uniform || b.inTexture ? `${stg.digest}/${b.register}` : ''].join('|'));
      // (loads: the shader reads what it, or a draw before, wrote there. Direct3D 11 keeps draws in order for that; 12 has barriers)
      const loads = writes && !!pl.eleven && (isBuffer ? pl.stages.some((s2) => s2.info.resources.some((q) => q.loads && q.group === b.group && q.binding === b.binding)) : type.includes('read_write'));
      list.push({ b, stg, type, isBuffer, uniform, writes, loads, vis, descKind, dimension, filtered, alone, nearest, anywhere, table, prefix: `|${b.binding}:` });
    }
    cbs?.sort((x, y) => x.b.binding - y.b.binding);   // (the order of the offsets a group is set with)
    const writesBuffers = list.some((x) => x.writes && x.isBuffer), writesTwo = list.filter((x) => x.writes && (x.anywhere || (x.b.texel && !x.stg.info.spirv))).length > 1;
    const writesTextures = list.some((x) => x.writes && (x.b.texels || x.type.startsWith('texture_storage')));
    // (the uniforms that say where the views of a stage's typed buffers begin: at, their own place in the list, of, the
    // buffers', in the order of the words; words and row: what the last draw had)
    const places = list.flatMap(({ b, stg }, k) => (b.kind !== 'places' ? [] : [{ at: k, row: null, words: [], of: stg.info.resources.filter((q) => q.place !== undefined).sort((x, y) => x.place - y.place).map((q) => list.findIndex((x) => x.b.group === q.group && x.b.binding === q.binding)) }]));
    return { list, places, writesBuffers, writesTextures, writesTwo, groups: groups.filter(Boolean), layouts: own ? own.groups.slice() : [], q: null, spots: new Map(), got: null, shared: false, items: new Array(list.length), cbs: cbs && { asked: cbs.findIndex((x) => x.b.kind === 'asked'), list: cbs, group: cbs[0].b.group, rs: null, at: null, from: new Array(cbs.length).fill(null), epoch: -1, bufs: new Array(cbs.length).fill(null), off: new Uint32Array(cbs.length), leaf: null } };
  })();
  // what a binding of a kind takes of a root signature: [root parameter type, descriptor range type]
  const WANT = { depth: [-1, -1], vertices: [-1, -1], indices: [-1, -1], cbv: [2, 2], srv: [3, 0], uav: [4, 1], uavsize: [4, 1], srvfirst: [3, 0], uavfirst: [4, 1], places: [-1, -1], asked: [-1, -1], sampler: [-1, 3] };
  // Root constants (a uniform block, or a SPIR-V shader's push constants, which it reads as a storage buffer): 256
  // bytes each in buffers of 1024 kept for the run, so the groups that hold them are kept too. A segment's n-th set of
  // values is the (n % 1024)-th of the (n / 1024)-th buffer, made when a segment first has that many (a draw each
  // with its own push constants, 4000 a segment, bound past the end of one buffer: WebGPU errors and nothing drawn).
  // A segment writes them before its submit (queue.writeBuffer), and the queue runs that after the work of the
  // segments submitted before
  const UNIFORMS = 1024, UNIFORM_ROOM = 256 * UNIFORMS + 65536, uniformBuffers = [];   // (a shader may declare 64 KiB from the last slot on)
  const uniformBuffer = (k) => uniformBuffers[k] ??= device.createBuffer({ size: UNIFORM_ROOM, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.STORAGE | GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
  // (the binding of the n-th set, made once; uniformWords: what a segment writes, kept for the next)
  const uniformSlots = [], uniformSlot = (n) => uniformSlots[n] ??= { buffer: uniformBuffer(Math.floor(n / UNIFORMS)), offset: (n % UNIFORMS) * 256, size: 256, slot: true, n };
  // An indirect draw with a geometry shader that makes triangles (rowOf): from the app's arguments, its own and its row,
  // 256 bytes apart in buffers kept for the run, the n-th of a segment's always in the same place
  const argBuffers = [], argRow = (n) => ({ buffer: argBuffers[n >> 8] ??= device.createBuffer({ size: 65536, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.INDIRECT | GPUBufferUsage.VERTEX }), offset: (n & 255) * 256, size: 48 });
  let argPipeline = null, askedNone = null; const wideOnes = wideDispatches(device); stats.wide = wideOnes.stats;   // (indirect dispatches of more than 65,535 groups)
  const argPipe = () => (argPipeline ??= device.createComputePipeline({ label: 'arguments', layout: 'auto', compute: { entryPoint: 'main', module: device.createShaderModule({ code: `
struct Say { pad: vec4<u32>, rem: vec4<u32>, at: u32, indexed: u32, per: u32, less: u32, calls: u32, first: u32 }
@group(0) @binding(0) var<storage, read> args: array<u32>;
@group(0) @binding(1) var<storage, read_write> made: array<vec4<u32>, 3>;
@group(0) @binding(2) var<uniform> say: Say;
@compute @workgroup_size(1) fn main() {
  let n = args[say.at]; let k = say.at + 2u + say.indexed;
  made[0] = vec4<u32>(select(0u, (n - say.less) / say.per, n > say.less) * say.calls, args[say.at + 1u], 0u, 0u);
  made[1] = vec4<u32>(select(0u, args[say.at + 2u], say.indexed == 1u) + say.first, args[k], args[k + 1u], 0u);
  made[2] = say.rem;
}` }) } }));
  // the root constants' values as a list's records set them: blocks of 64 words in one array kept for the run (block 0
  // all zeros: a parameter not set), made again by each list. A record that sets some words makes a new block, so a
  // block a draw has is never changed. (A typed array of 256 bytes each record was a quarter of the page's time at
  // 4000 draws a frame: V8 keeps that size outside its heap.)
  let cWords = new Uint32Array(64 * 1024), cTop = 1, cMax = 0;   // (cMax: the most words a record has set, from the first)
  const cBlock = () => { if ((cTop + 1) * 64 > cWords.length) { const n = new Uint32Array(cWords.length * 2); n.set(cWords); cWords = n; } return cTop++; };
  stats.groups = { asked: 0, made: 0, again: 0 }; stats.bindings = { again: 0, sets: 0, found: 0, worked: 0 };
  // (shader: the digests a pipeline without a translation lacks: stats.skippedBy counts its draws and dispatches by them)
  const skip = (why, shader) => {
    scan?.note(() => `left out: ${why}${shader ? ` (${shader})` : ''}`);
    stats.skipped[why] = (stats.skipped[why] || 0) + 1;
    if (shader) { stats.skippedBy ??= {}; stats.skippedBy[shader] = (stats.skippedBy[shader] || 0) + 1; }
  };
  const warned = {};   // what is said once a run
  const drawWrites = new WeakSet(); let drawWritten = false;   // the buffers a draw's shader has written, and whether there is any (useBuffers)

  // the resource an address is in, as vas keeps it: [its first address, the one past its last, the resource] (null: none)
  const vaEntry = (va) => vas.at(va);
  const findVA = (va) => { const e = vaEntry(va); return e ? { r: e[2], offset: va - e[0] } : null; };
  // an address in guest memory (untagged, or in the console's GPU-visible region), not a PC GPU-only buffer's
  // (rt/gdk/d3d12.c va_next: from 8 GiB in wasm32, from 1 TiB in wasm64, whose memory goes to 16 GiB)
  const isGuest = (va) => { if (wide) return va < 2 ** 40; const hi = Math.floor(va / 4294967296); return hi === 0 || (hi >= 4 && hi < 8); };
  const guestBytes = (a, n) => { g.refresh(); return new Uint8Array(g.buf, g.gp(a), n); };
  // (a resource the app has ended, and the copies made of it: destroyed when the GPU is done with them, uploads.js)
  const destroy = (r) => {
    for (const c of r.asUniform?.values() ?? []) { c.buffer?.destroy(); c.texels?.destroy(); }
    if (r.retired) return;
    r.gpu.destroy(); r.asFloat?.gpu.destroy(); r.asDepth?.gpu.destroy();
    for (const t of r.texelBuffers?.values() ?? []) { t.words.buffer.destroy(); t.size.buffer.destroy(); }
    for (const c of r.copies?.values() ?? []) { c.gpu.destroy(); c.words?.destroy(); for (const w of c.copies?.values() ?? []) w.gpu.destroy(); }
  };
  stats.joined = joined.stats;
  const sending = uploads({ device, later: joined.later, holds: joined.holds, first: joined.first, destroy, spent: stops ? (ms) => stops.spent('buffers', ms) : null }); stats.uploads = sending.stats;   // (buffers' bytes through mapped buffers of our own: every submit here is its, and what ends is destroyed after the next one)
  stats.pieces = piecesOf(device, pieces);   // (a list's work in pieces: pieces.js. passes: may be changed as it runs)
  let writeShared = true; // writeBuffer / writeTexture straight from shared memory, until the browser refuses
  const writeBuf = (buf, off, src) => {
    if (writeShared) { try { device.queue.writeBuffer(buf, off, src); return; } catch (e) { writeShared = false; log(`gpu: writeBuffer from shared memory refused (${e.message}): copying`); } }
    device.queue.writeBuffer(buf, off, src.slice());
  };
  // the same from n bytes at `from` of an ArrayBuffer or the guest's shared one: no view made of them
  const writeFrom = (buf, off, bytes, from, n) => {
    if (sending.write(buf, off, bytes, from, n)) return;
    if (writeShared) { try { device.queue.writeBuffer(buf, off, bytes, from, n); return; } catch (e) { writeShared = false; log(`gpu: writeBuffer from shared memory refused (${e.message}): copying`); } }
    device.queue.writeBuffer(buf, off, new Uint8Array(bytes, from, n).slice());
  };

  // ---- resources ----
  function createResource(w) {
    const [id, dim, fmt, wlo, whi, height, depth, mips, samples, flags, heap, blo, valo, vahi, bhi = 0] = w;
    const backing = g.addr(blo, bhi);   // a guest address (0: none)
    const r = { id, dim, dxgi: fmt, format: FORMATS[fmt], width: u64(wlo, whi), height, depth, mips, samples, flags, heap, backing, va: u64(valo, vahi), views: new Map(), usedIn: 0, uses: [], useN: 0, ownAt: -1, drawStored: false, gone: false };   // (uses: useBuffer's; ownAt: the last set of targets it was one of; drawStored: a draw's shader has written it: touch)
    if (dim === 0) {
      r.size = r.width;
      const usage = GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST | GPUBufferUsage.VERTEX | GPUBufferUsage.INDEX | GPUBufferUsage.UNIFORM | GPUBufferUsage.STORAGE | GPUBufferUsage.INDIRECT;
      // A D3D12 buffer (flag 0x80000000) gets 64 KiB past the end: a constant buffer view near the end still has
      // the 64 KiB its translated shader declares (D3D12's limit; WebGPU checks the bound range against it).
      // Direct3D 9's buffers are their own size. Only the real size is ever uploaded.
      r.room = Math.ceil(r.size / 4) * 4 + (flags & 0x80000000 ? 65536 : 0);   // (r.gpu.size, which is a call into WebGPU: draws ask each time)
      r.gpu = device.createBuffer({ size: r.room, usage });
      if (r.va) { if (vas.at(r.va)) resEpoch++; vas.add(r.va, r.size, r); }
      book.created(r);
    } else {
      let f = r.format;
      if (!f) { log(`gpu: texture ${id}: DXGI format ${fmt} has no WebGPU format; using rgba8unorm`); f = 'rgba8unorm'; }
      if ((flags & 2) && !isDepth(f)) f = fmt === 39 || fmt === 41 ? 'depth32float' : 'depth24plus-stencil8';
      if ((flags & 1) && DRAWN_AS[f] && !renderable(f)) {
        if (!warned.drawnAs) { warned.drawnAs = true; log(`gpu: a render target of ${f}, which this device cannot draw into: made as ${DRAWN_AS[f]}`); }
        f = DRAWN_AS[f];
      }
      r.format = f;
      let usage = GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.COPY_SRC;
      // render targets, multisampled textures, and unordered access views (cleared in a render pass, GPU_L_CLEAR_UAV)
      if ((flags & 3) || samples > 1 || ((flags & 4) && renderable(f))) usage |= GPUTextureUsage.RENDER_ATTACHMENT;
      const stored = (flags & 4) && samples <= 1 && storable(f);
      if (stored) usage |= GPUTextureUsage.STORAGE_BINDING;
      if (stored && device.atomics && f === 'r32uint') usage |= 0x10000;   // (STORAGE_ATOMIC: texelsOnTexture)
      r.words64 = stored && device.atomics64 && f === 'rg32uint' && dim === 2;
      // a target the front end lets the host draw larger (GPU_RESOURCE_SCALABLE): r.scale texels a pixel each way, as
      // many as the device's largest texture allows. r.width and r.height stay the app's: the records' pixels
      if (scale > 1 && dim === 2 && (flags & 0x20000000) && (flags & 3) && depth === 1 && mips === 1 && samples <= 1) { r.scale = Math.max(1, Math.min(scale, Math.floor(device.limits.maxTextureDimension2D / Math.max(r.width, height)))); if (r.scale > 1) stats.scaled.targets++; }
      const k = r.scale || 1, size = { width: r.width * k, height: dim === 1 ? 1 : height * k, depthOrArrayLayers: depth };
      const viewFormats = SRGB[f] ? [SRGB[f]] : [];
      if (dim === 1 && mips > 1) log(`gpu: texture ${id}: a 1D texture of ${mips} levels: it has its first alone, as WebGPU's`);
      r.made = { size, format: f, usage, mipLevelCount: dim === 1 ? 1 : mips, sampleCount: samples, dimension: dim === 3 ? '3d' : dim === 1 ? '1d' : '2d', viewFormats, ...(r.words64 ? { wide: true } : {}) };   // (explicit.js makes it again)
      // (a render target: without that until a shader writes it, storage.js. Not one of Vulkan's, whose sets are bound elsewhere, nor one with texels in app memory)
      if (stored && (flags & 1) && !backing && id < GPU.ID_VULKAN) storages.made(r);
      r.gpu = device.createTexture(r.made);
      if (backing) { r.app = titleLayout(r); r.hash = -1; } // texels in app memory: the GPU follows them
    }
    if (lacked || res.has(id)) { resEpoch++; lacked = false; }
    res.set(id, r);
  }
  const view = (r, { format, dim, mip = 0, mips = 1, slice = 0, slices = 1, aspect = 'all', alpha = false }) => {
    // (a resource's views by the first level and layer, each with what else it is of: a key string made each time was garbage)
    const at = slice * 32 + mip, list = r.views.get(at);
    if (list) for (let k = 0; k < list.length; k++) { const e = list[k]; if (e.format === format && e.dim === dim && e.mips === mips && e.slices === slices && e.aspect === aspect && e.alpha === alpha) return e.v; }
    const entry = { format, dim, mips, slices, aspect, alpha, v: null };
    // a view of one aspect of a depth and stencil texture is in that aspect's format (WebGPU refuses the texture's)
    if (aspect === 'depth-only') format = { 'depth24plus-stencil8': 'depth24plus', 'depth32float-stencil8': 'depth32float' }[format] || format;
    else if (aspect === 'stencil-only' && format.includes('stencil8')) format = 'stencil8';
    const d = { format, dimension: dim, baseMipLevel: mip, mipLevelCount: mips, baseArrayLayer: slice, arrayLayerCount: dim === '3d' ? 1 : slices, aspect };
    if (dim === 'cube') d.arrayLayerCount = 6;
    // (no sRGB format is one a shader can write: the view of a texture that one writes says that it is for the rest)
    if (format.endsWith('-srgb') && r.gpu.usage & GPUTextureUsage.STORAGE_BINDING) d.usage = r.gpu.usage & ~GPUTextureUsage.STORAGE_BINDING;
    if (format === 'r64uint') d.wide = true;   // (over an rg32uint one: texelsOnTexture)
    if (r.dim === 3 && dim === '2d-array') d.flat = true;   // (its slices as layers: the native host's, openLayers)
    // DXGI_FORMAT_A8_UNORM reads as (0, 0, 0, a). WebGPU has no such format: the texture is r8unorm, and a view of
    // it a shader reads (alpha) gives its red as alpha where the device can (texture-component-swizzle). Without that it reads as red
    if (alpha) {
      if (device.features.has('texture-component-swizzle')) d.swizzle = '000r';
      else if (!warned.a8) { warned.a8 = true; log('gpu: a texture of alpha only (A8_UNORM) on a device without texture-component-swizzle: it reads as red'); }
    }
    const v = entry.v = r.gpu.createView(d); if (list) list.push(entry); else r.views.set(at, [entry]); viewOf.set(v, { r, mip, slice, entry });
    return v;
  };
  const descriptor = (a) => { g.refresh(); const i = g.gp(a) / 4; return g.u32.slice(i, i + 8); };
  // where a binding's root argument is in a root signature: a static sampler, a root view, root constants, or a
  // table and the descriptor's place in it (null: none). Worked out once a pipeline and root signature (bindGroups).
  // (vis: the stage asking, as D3D12_SHADER_VISIBILITY; a parameter visible to another stage only is not its)
  const locate = (rs, kind, space, reg, vis = 0) => {
    const want = WANT[kind];
    if (kind === 'sampler') { const s = rs.samplers.find((s) => s.reg === reg && s.space === space); if (s) return { sampler: s }; }
    for (let i = 0; i < rs.params.length; i++) {
      const p = rs.params[i];
      if (vis && p.vis && p.vis !== vis) continue;
      if (p.type === want[0] && p.reg === reg && p.space === space) return { i, view: true };
      if (kind === 'cbv' && p.type === 1 && p.reg === reg && p.space === space) return { i, constants: p.num };
      if (p.type === 0) for (const rg of p.ranges) {
        if (rg.type !== want[1] || rg.space !== space || reg < rg.base || (rg.count !== 0xFFFFFFFF && reg >= rg.base + rg.count)) continue;
        return { i, table: rg.offset + reg - rg.base };
      }
    }
    return null;
  };
  // (what a pipeline is made for of the views bound: view-formats.js, texelFormatsOf)
  const boundFormats = viewFormats({ g, res, locate }); stats.viewFormats = boundFormats.stats;
  const storages = lateStorage(device, storage === 'written'); stats.storage = storages.stats;
  stats.storageLine = () => { const s = stats.storage; return s.without ? `gpu storage: ${s.without} render targets made without the usage for a shader's writes, ${s.again} of them made again with it at the first` : ''; };
  stats.piecesLine = () => { const p = stats.pieces; return p.cut ? `gpu pieces: ${p.cut} of ${stats.segments} submits of lists sent in pieces of ${p.passes} passes, ${p.sent} pieces` : ''; };
  stats.uploadsLine = () => { const u = stats.uploads; return u.writes ? `gpu uploads: ${u.writes} writes of buffers, ${(u.bytes / 1048576).toFixed(1)} MiB, through ${u.parts} mapped buffers${u.full ? `; ${u.full} times none was free` : ''}` : ''; };
  stats.viewFormatsLine = () => { const v = stats.viewFormats; return v.asked ? `gpu view formats: ${v.asked} views asked for their formats before draws and dispatches, ${v.worked} worked out` : ''; };
  const viewFormat = (r, dxgi) => { const f = dxgi ? FORMATS[dxgi] : r.format; return f && (f === r.format || SRGB[r.format] === f) ? f : r.format; };
  // a texture in app memory: uploaded again when its bytes changed (no write protection in wasm: a hash)
  const hashGuest = (a, n) => { g.refresh(); const w = new Uint32Array(g.buf, g.gp(a), n >>> 2); let h = 2166136261; for (let i = 0; i < w.length; i++) h = Math.imul(h ^ w[i], 16777619); return h >>> 0; };
  const syncTitleTexture = (r) => {
    if (rec) rec.push(2, r, 0, 0);
    if (r?.away) broughtHome(r);
    if (!r?.app) return;
    const h = hashGuest(r.backing, r.app.size); if (h === r.hash) return;
    r.hash = h; wroteTexture(r);
    for (const s of r.app.subs) {
      const src = guestBytes(r.backing + s.offset, s.pitch * s.rows * s.depth); book.count('textures', src.length);
      const dst = { texture: r.gpu, mipLevel: s.mip, origin: { x: 0, y: 0, z: r.dim === 3 ? 0 : s.layer } };
      const layout = { bytesPerRow: s.pitch, rowsPerImage: s.rows }, size = { width: s.width, height: s.height, depthOrArrayLayers: s.depth };
      if (writeShared) { try { device.queue.writeTexture(dst, src, layout, size); continue; } catch (e) { writeShared = false; } }
      device.queue.writeTexture(dst, src.slice(), layout, size);
    }
  };

  const copyBytes = bytesCopier(device);
  const rays = device.rays ? raysOf({ device, g, said: (s) => once(s, s) }) : null; stats.rays = rays?.stats ?? null; stats.raysLine = () => [rays?.line(), raysPipes.line()].filter(Boolean).join('; ');   // (acceleration structures: the native host's device has them)
  const pipeStats = stats.pipes = pipelineStats();   // (pipelines.js: what was made, waited for and skipped)
  // The policy for a draw whose pipeline is not made, and each frame's budget for waiting (pipelines.js)
  const policy = pipelinePolicy(pipelines), budget = new FrameBudget(policy, pipeStats); pipeStats.policy = policy.name; if (stops) budget.around = (kind, p) => stops.wait(kind, p);
  if (policy.unknown) log(`gpu: pipelines=${policy.unknown} is not a policy (wait, skip, or milliseconds): waiting`);
  else if (policy.name !== 'wait') log(`gpu: a draw whose pipeline is not made ${policy.budget ? `is waited for until ${policy.budget} ms after the last frame, then skipped` : 'is skipped'} until it is (pipelines=${policy.name})`);

  const explicit = startExplicit({ device, mapped, workDone, g, res, view, writeBuf, log, stats, sent: book.count, renamed: () => resEpoch++, tables: { FORMATS, VERTEX_FORMATS, BLEND, BLEND_OP, COMPARE, STENCIL_OP, TOPOLOGY, ADDRESS }, texelBytes, aniso, before, ring, budget, pipes: pipeStats, wroteTexture: (r, mip, layer) => wroteTexture(r, mip, layer), answered });

  // ---- shaders and pipelines ----
  // A shader's module, made when a pipeline first needs it (a Direct3D 11 pixel shader's own never is: its pipelines
  // take the one with its bindings moved up, shifted). code(): its WGSL. Once a module of a shader is made, the
  // shader's WGSL is let go (a game's are 8 KB each, of thousands) unless a form of it may still be made that cannot
  // be had again (reload): one translated here and not kept by the page, or one whose textures are aliased per draw
  // letGo(): the module goes (KeptModules), and is made again if another pipeline needs it. ready(): it is there, or can
  // be made without waiting for the WGSL (wait); compiled: it was there once
  const kept = new KeptModules({ collect: collection(), stats: pipeStats });
  const withModule = (o, code, base = o) => {
    let m = null;
    o.ready = () => !!m || o.code != null || base.code != null; o.wait = () => reload(base); o.letGo = () => { const was = m; m = null; return was; };
    Object.defineProperty(o, 'module', { get: () => { if (!m) { pipeStats.modules++; if (o.compiled) pipeStats.modulesAgain++; m = device.createShaderModule({ label: o.name ?? base.name, code: code() }); o.compiled = true; if (base.again && !base.aliases) base.code = null; } return m; } });
    return o;
  };
  // A form of a shader (how: what its name says was done to its translation, pipelines.js): all the shader says of
  // itself but the changes. Its WGSL is its own, kept, unless `base` is given: the shader whose WGSL it is worked out from
  const formOf = (sh, how, code, changes, base) => withModule({ digest: sh.digest, info: sh.info, types: sh.types, buffers: sh.buffers, through: sh.through, firsts: sh.firsts, aliases: sh.aliases, numbers: sh.numbers, takes: sh.takes, gives: sh.gives, deep: sh.deep, reads: sh.reads, feeds: sh.feeds, modes: sh.modes, stored: sh.stored, layerAt: sh.layerAt, ...changes, name: `${sh.name}|${how}` }, code, base);
  // (dir: the app's folder's URL, or a function from a name in it to a URL, null when it has none: a drive.json's)
  const besideRing = stops ? (kind, p) => stops.during(kind, p) : (kind, p) => p;
  const fileAt = async (rel) => { const u = typeof dir === 'function' ? dir(rel) : dir + rel; return u ? besideRing('shader files', fetchFile(u)).catch((e) => ({ ok: false, why: `the request failed: ${e.message}` })) : { ok: false, absent: true, why: 'the image has no such file' }; };
  // A shader's translation, from one of two places: the page's store (shaderStore: what this or an earlier run
  // translated here, by this translator, docs/rendering.md#pipelines; null when it is not there), or the image's files
  // ({ why } when it cannot be had). Each asked once at a time, for a pipeline state's and the warm-up's both
  const onceAtATime = (f) => { const asked = new Map(); return (digest) => { let p = asked.get(digest); if (!p) { asked.set(digest, p = f(digest)); p.finally(() => asked.delete(digest)); } return p; }; };
  const fromStore = onceAtATime(async (digest) => { const t = shaderStore && await shaderStore.get(digest).catch(() => null); if (t) pipeStats.stored++; return t || null; });
  const fromFiles = onceAtATime((digest) => shaderFiles(fileAt, digest));   // (a pair's too, `<vertex shader's>+<geometry shader's>`)
  // What gives a translation made here again (info: what it says of the shader): the store, and when it no longer has it
  // the image's files, if theirs says the same of the shader. One that says another thing is another translator's
  const fromEither = (info) => async (digest) => {
    const own = await fromStore(digest); if (own) return own;
    const f = await fromFiles(digest); if (!f.why && JSON.stringify(f.info) === JSON.stringify(info)) return f;
    return { why: `the page's store no longer has it, and ${f.why ?? 'the image\'s file is of another translation'}` };
  };
  // a vertex shader's clip distances need the device's 'clip-distances'; without it they are dropped
  // (and a texture with atomics is one on a device that has them: texelsOnTexture)
  const onTexture = (code, info) => (device.atomics && info.resources.some((b) => b.texels) ? texelsOnTexture(code, info, { small: device.atomics, large: device.atomics64 }) : { code, info });
  // (and what naga reads, which is the native host's device, is not all a browser asks for, nor has: dxil-device.js. why: it has not what the shader does)
  const prepared = (digest, code, info) => {
    const own = onTexture(code, info), r = device.naga ? { code: forNaga(own.code), info: own.info } : forBrowser(own.code, own.info, device.limits.maxStorageBuffersPerShaderStage, device.features.has('atomic-vec2u-min-max'), { uniforms: device.limits.maxUniformBuffersPerShaderStage, dynamic: device.limits.maxDynamicUniformBuffersPerPipelineLayout }); if (r.why) return r; code = r.code;
    if (!clipDistances && info.clipDistances && code.includes('enable clip_distances;')) { code = withoutClipDistances(code); once('noclip', `gpu: the device has no clip-distances: SV_ClipDistance is dropped (shader ${digest} and others)`); }
    return { code, info: r.info };
  };
  // (again: what gives its translation again, fromEither or fromFiles; null: nothing. A shader's WGSL has to fit what its
  // translation says of it (info): the image's may be an older translator's, with other bindings)
  const typesOf = (code) => Object.fromEntries(Array.from(code.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var(?:<[^>]*>)?\s+\w+\s*:\s*([^;]+);/g), (m) => [`${m[1]}/${m[2]}`, m[3].trim()]));
  const made = (digest, code, info, again) => {
    const r = prepared(digest, code, info); if (r.why) { log(`gpu: shader ${digest} is not to be had here: ${r.why}`); return null; } ({ code, info } = r);
    if (info.notes?.some((x) => x.startsWith('SV_ViewportArrayIndex is dropped'))) once('viewports', `gpu: shader ${digest} (others are not named) chooses a viewport: all it draws goes to the first`);
    const types = {};
    // (which bindings are buffers is said by their address space: SPIR-V's translations, and DXIL's, have structs there)
    const buffers = new Set();
    for (const m of code.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var(<[^>]*>)?\s+\w+\s*:\s*([^;]+);/g)) { types[`${m[1]}/${m[2]}`] = m[4].trim(); if (/^<(storage|uniform)/.test(m[3] || '')) buffers.add(`${m[1]}/${m[2]}`); }
    const sh = { digest, name: digest, info, types, code, buffers, again, through: info.spirv ? null : sampledIn(code), firsts: info.spirv ? null : firstOnly(code) };
    // (which of the vertex's and the instance's number a Direct3D vertex shader reads: 1, 2. There they do not count
    // the draw's first ones, WebGPU's do: movedOf. Vulkan's count them, as WebGPU's)
    // (of a strip for each point: the point's number is WebGPU's instance_index; vertex_index is the back end's own)
    sh.numbers = info.primitives ? 0 : info.points ? (code.includes('@builtin(instance_index)') ? 2 : 0) : info.spirv ? 0 : (code.includes('@builtin(vertex_index)') ? 1 : 0) | (code.includes('@builtin(instance_index)') ? 2 : 0);
    sh.takes = info.stage === 'vertex' && !info.spirv ? new Map(Array.from(code.matchAll(/@location\((\d+)\) a\d+: vec4<(\w)32>/g), (m) => [+m[1], m[2]])) : null;   // (a vertex shader's inputs: location -> f, u or i)
    // (what goes from one to the other: a vertex shader's outputs, a pixel shader's inputs, their locations)
    const between = (name) => { const s = info.spirv ? null : new RegExp(`struct ${name} \\{([^}]*)\\}`).exec(code); return s ? new Set(Array.from(s[1].matchAll(/@location\((\d+)\)/g), (m) => +m[1])) : null; };
    if (info.stage === 'vertex') sh.feeds = between('VsOut'); else if (info.stage === 'pixel') sh.reads = between('PsIn');
    // (and how each is interpolated: location -> "linear, center", as the WGSL says it)
    const modes = (name) => { const s = info.spirv ? null : new RegExp(`struct ${name} \\{([^}]*)\\}`).exec(code); return s ? new Map(Array.from(s[1].matchAll(/@location\((\d+)\) @interpolate\(([^)]*)\) l\d+:/g), (m) => [+m[1], m[2]])) : null; };
    sh.modes = info.stage === 'vertex' ? modes('VsOut') : info.stage === 'pixel' ? modes('PsIn') : null;
    sh.gives = info.stage === 'pixel' && !info.spirv ? new Map(Array.from(code.matchAll(/@location\((\d+)\) t\d+: vec4<(\w)32>/g), (m) => [+m[1], m[2]])) : null;   // (a pixel shader's outputs, likewise)
    sh.deep = info.stage === 'pixel' && !info.spirv && /^ *@builtin\(frag_depth\) depth: f32,$/m.test(code);   // (a pixel shader that writes depth)
    sh.aliases = (sh.sampled = sampledTextures(sh)).length > device.limits.maxSampledTexturesPerShaderStage || info.resources.filter((b) => b.kind === 'sampler').length > device.limits.maxSamplersPerShaderStage;
    return withModule(sh, () => sh.code);
  };
  // a shader's WGSL again, for a form of it not made yet (false: it cannot be had)
  const sayGone = sayFirst(log);
  const reload = async (sh) => {
    if (sh.code != null) return true;
    const f = await sh.again?.(sh.digest);
    if (f && !f.why) sh.code ??= prepared(sh.digest, f.code, f.info).code; else sayGone(sh.digest, `gpu: shader ${sh.digest}: its translation is gone: ${f?.why ?? 'nothing keeps it'}`);
    return sh.code != null;
  };
  // (bytes: the container, which the pipeline state carries. A DXBC one is translated here from them at once when the
  // page's store does not have it, and kept there: the image is not asked for its files, a trip to the server while a
  // frame waits, unless this page cannot translate it. Another kind comes from the files. name: the shader's name in a
  // pipeline's key, its digest and what was done to its translation, pipelines.js. geometry: the geometry shader joined
  // to it, when bytes are a vertex shader's; the name is then both digests with a +, and the image has no file of it)
  const shader = (digest, bytes, geometry = null) => {
    if (!shaders.has(digest)) shaders.set(digest, (async () => {
      const own = await fromStore(digest); if (own) return made(digest, own.code, own.info, fromEither(own.info));
      let failed = null;
      if (isDxbc(bytes)) {
        const t0 = performance.now(); let code, info;
        try { ({ wgsl: code, info } = translate(bytes, { clipDistances: true, geometry })); } catch (e) { failed = e; }
        if (!failed) {
          const t = performance.now() - t0; pipeStats.translated++; stops?.spent('translations', t);
          log(`gpu: shader ${digest} translated at run time (${t.toFixed(1)} ms)`);
          const again = !!shaderStore && await shaderStore.put(digest, { code, info }).then(() => true, () => false);
          return made(digest, code, info, again ? fromEither(info) : null);
        }
      }
      const f = await fromFiles(digest); if (!f.why) return made(digest, f.code, f.info, fromFiles);
      if (!failed && translator && !isSpirv(bytes)) {
        const t0 = performance.now(), r = await translator(bytes, geometry).catch((e) => { failed = e; return null; });
        if (r) {
          pipeStats.translated++; log(`gpu: shader ${digest} translated at run time (${(performance.now() - t0).toFixed(1)} ms)`);
          const again = !!shaderStore && await shaderStore.put(digest, r).then(() => true, () => false);
          return made(digest, r.code, r.info, again ? fromEither(r.info) : null);
        }
        onUntranslated?.(digest, geometry ? Uint8Array.from([...bytes, ...geometry]) : bytes);
      }
      if (failed) once(`untranslated|${geometry ? digest.split('+')[1] + failed.message : digest}`, `gpu: shader ${digest} has no translation, and translating it at run time failed: ${failed.message}`);   // (a geometry shader's reason once, whichever vertex shader it is with)
      else { log(`gpu: shader ${digest} has no translation (tools/shader-prep.mjs): ${f.why}`); onUntranslated?.(digest, geometry ? Uint8Array.from([...bytes, ...geometry]) : bytes); }   // (a pair: one after the other)
      return null;
    })());
    return shaders.get(digest);
  };
  // the warm-up's: a shader by its digest, from the store or the image's files (null: it cannot be had, and the log says
  // why; nothing is kept of it but its digest, in lacking, so that a pipeline state's bytes still translate it)
  const noShader = sayFirst(log), lacking = new Set();
  const shaderByDigest = async (digest) => {
    if (shaders.has(digest)) return shaders.get(digest);
    const own = await fromStore(digest), f = own ?? (shaders.has(digest) ? null : await fromFiles(digest));
    if (shaders.has(digest)) return shaders.get(digest);   // (the app's bytes came meanwhile)
    if (f.why) { lacking.add(digest); noShader(digest, `gpu: warm-up: no shader ${digest}: ${f.why}`); return null; }
    shaders.set(digest, Promise.resolve(made(digest, f.code, f.info, own ? fromEither(f.info) : fromFiles)));
    return shaders.get(digest);
  };
  // A root signature that gives the vertex and the pixel stage parameters of their own (Direct3D 11's, rt/windows-x64/
  // d3d11.c) can bind different resources to the same register in the two stages, where the WGSL of both says the
  // same @group/@binding. The pixel shader's bindings then move up by 500 (shader model 5.0's registers are below
  // 128; WebGPU's limit is 1000): its own module, its resources' bindings and its types' keys.
  // (a register of space 5 and on has a binding of 500 and more itself)
  const ownPlace = (b) => b.binding < STAGE_SHIFT || b.binding === 100 * b.space + b.register;
  const STAGE_SHIFT = 500, movedUp = (k) => { const [g, b] = k.split('/'); return `${g}/${+b + STAGE_SHIFT}`; };
  const shifted = (sh) => sh.shifted ??= formOf(sh, 's', () => sh.code.replace(/@binding\((\d+)\)/g, (m, b) => `@binding(${+b + STAGE_SHIFT})`), {
    info: { ...sh.info, resources: sh.info.resources.map((b) => ({ ...b, binding: b.binding + STAGE_SHIFT })) },
    types: Object.fromEntries(Object.entries(sh.types).map(([k, v]) => [movedUp(k), v])),
    through: sh.through && new Map(Array.from(sh.through, ([k, samplers]) => [movedUp(k), samplers.map(movedUp)])), firsts: sh.firsts && new Set(Array.from(sh.firsts, movedUp)),
    stored: sh.stored && new Set(Array.from(sh.stored, (b) => b + STAGE_SHIFT)),
  }, sh);
  // A Direct3D 12 shader whose structured and raw buffers' views may start at any element (dxbc2wgsl.js viewsAnywhere):
  // the first of its forms, itself when it has no such buffer. (the shader's WGSL must be there: unplaced.) Its WGSL is
  // worked out from the shader's each time, which is let go and had again for both. Each such buffer says how it is
  // placed (anywhere), and the uniforms beside the exact ones are bindings of their own (uavfirst, srvfirst)
  const placed = (sh) => {
    if (sh.placed) return sh.placed;
    const v = viewsAnywhere(sh.code); if (!v) return (sh.placed = sh);
    const { places } = v, types = typesOf(v.code);   // (not v: what is made below would keep its text)
    const resources = sh.info.resources.flatMap((b) => {
      const how = places.get(`${b.group}/${b.binding}`); if (!how) return [b];
      return [{ ...b, anywhere: how }, ...(how === 'exact' ? [{ kind: `${b.kind}first`, space: b.space, register: b.register, count: 1, resourceKind: 0, group: b.group, binding: b.binding + FIRST_SHIFT, ...(b.vis ? { vis: b.vis } : {}) }] : [])];
    });
    let of = null, last = null;   // (the WGSL it was worked out from, and it: until the module is made)
    const worked = () => { if (sh.code == null) return (of = last = null); if (of !== sh.code) { of = sh.code; last = viewsAnywhere(of).code; } return last; };
    const f = formOf(sh, 'b', () => { const c = worked(); of = last = null; return c; }, { info: { ...sh.info, resources }, types, again: sh.again }, sh);
    Object.defineProperty(f, 'code', { get: worked, set: (c) => { sh.code = c; of = last = null; } });
    return (sh.placed = f);
  };
  const ofDirect3D12 = (p) => !p.spirv && !ofDirect3D11(p.id), unplaced = (sh) => sh && !sh.placed && sh.code == null;
  // A pixel shader whose tests come before it ([earlydepthstencil]) with the depth test in it (dxbc2wgsl.js): cmp, the
  // pipeline's comparison, with the ends the depth is held between where they are not 0 and 1. What it is tested against is the pass's own depth, which such a pass only reads (beginPass)
  const testedFirst = (sh, cmp) => {
    const m = (sh.earlies ??= new Map()), k = `${EARLY_DEPTH.group}/${EARLY_DEPTH.binding}`; let v = m.get(cmp);
    if (!v) { const code = earlyDepth(sh.code, cmp); m.set(cmp, v = formOf(sh, `e=${cmp}`, () => code, { code, info: { ...sh.info, resources: [...sh.info.resources, { kind: 'depth', space: 0, register: 0, count: 1, ...EARLY_DEPTH }] }, types: { ...sh.types, [k]: 'texture_depth_2d' } })); }
    return v;
  };
  // The comparison to put into it, '' for none: a test that passes always, or one that cannot be told there: a pipeline
  // that writes depth (the pass then cannot read it), several samples, a stencil that counts what fails the depth test,
  // and a depth bias (k.bias, or the pipeline's), which the depth the shader is given is without. Without depth clipping
  // the test holds the depth between the viewport's ends (k.range), and so does the shader: a form of it for each two
  // ends, 16 at most (an app that moves them each frame would have a pipeline made each frame)
  const earlyTest = (p, ps, depthFormat, samples, k) => {
    if (!ps?.info.early || !depthFormat || !p.depth.enable) return '';
    const cmp = COMPARE[p.depth.func] || 'less', st = p.depth.stencil && depthFormat.includes('stencil'), op = (f) => STENCIL_OP[f.depthFail] || 'keep', func = (f) => COMPARE[f.func] || 'always';
    const biased = k.bias ? k.bias[0] || k.bias[2] : p.raster.bias || p.raster.slope;
    const no = samples > 1 ? 'several samples' : p.depth.write ? 'the draw writes depth' : biased ? 'a depth bias' : k.range && !ps.earlies?.has(cmp + k.range) && ps.earlies?.size >= 16 ? 'no depth clipping, and more than 16 ranges of depth' : st && (op(p.depth.front) !== 'keep' || op(p.depth.back) !== 'keep') ? 'its stencil counts what fails the depth test' : '';
    if (cmp !== 'always' && no) once(`early|${ps.digest}|${no}`, `gpu: shader ${ps.digest} asks for the tests before it; tested after it: ${no}`);
    else if (st && (func(p.depth.front) !== 'always' || func(p.depth.back) !== 'always')) once(`early|${ps.digest}|stencil`, `gpu: shader ${ps.digest} asks for the tests before it; its stencil is tested after it`);
    return no || cmp === 'always' ? '' : cmp + k.range;
  };
  // A shader that declares more sampled textures than the stage may have (WebGPU's 16, SwiftShader's and many GPUs':
  // an ezEngine forward pixel shader declares and reads 17) is made again, per draw, with the registers bound to the
  // same view as an earlier register reading that one: their declarations go. alias: "17=8,20=8" (register=register). The same
  // of samplers, of which a stage has 16 in a browser: "s404=s2" (by their bindings, as their names in the WGSL are)
  const aliased = (sh, alias) => {
    const m = (sh.aliased ??= new Map()); let v = m.get(alias);
    if (!v) {
      const all = alias.split(',').map((x) => x.split('=')), to = new Map(all.filter(([x]) => x[0] !== 's').map((x) => x.map(Number))), samplers = new Map(all.filter(([x]) => x[0] === 's'));
      let code = sh.code.replace(/^@group\(1\) @binding\((\d+)\) var t\d+:[^;]*;\n?/gm, (x, b) => (to.has(+b) ? '' : x))
        .replace(/\bt(\d+)\b/g, (x, r) => (to.has(+r) ? `t${to.get(+r)}` : x));
      if (samplers.size) code = code.replace(/^@group\(2\) @binding\(\d+\) var (s\d+):[^;]*;\n?/gm, (x, n) => (samplers.has(n) ? '' : x)).replace(/\bs\d+\b/g, (n) => samplers.get(n) ?? n);
      const gone = (b) => (b.group === 1 && to.has(b.binding)) || (b.group === 2 && samplers.has(`s${b.binding}`));
      v = formOf(sh, `a=${alias}`, () => code, { code, through: sh.through && sampledIn(code), firsts: sh.firsts && firstOnly(code), aliases: true, info: { ...sh.info, resources: sh.info.resources.filter((b) => !gone(b)) },
        types: Object.fromEntries(Object.entries(sh.types).filter(([k]) => { const [g, b] = k.split('/'); return !gone({ group: +g, binding: +b }); })) });
      m.set(alias, v);
      if (m.size <= 4) log(`gpu: shader ${sh.digest}: ${[...to].map(([x, y]) => `t${x} as t${y}`).concat([...samplers].map(([x, y]) => `${x} as ${y}`)).join(', ')} (bound to the same; the stage's are too many)`);
    }
    return v;
  };
  // A pixel shader whose output at a target is another kind of number than the target's (a float, and R32_UINT): the
  // target gets the bits (docs/spec/shaders.md, "The outputs of a pixel shader"); WebGPU refuses the pair.
  // And one that writes depth, drawn without a depth buffer: Direct3D 11 ignores its depth, WebGPU refuses it too.
  // kinds: "<location>:<f, u or i>,...", and "z" for no depth, '' for none
  const kindOfFormat = (f) => (/uint$/.test(f) ? 'u' : /sint$/.test(f) ? 'i' : 'f');
  const otherKinds = (ps, formats, depthFormat) => { let out = ps?.deep && (!depthFormat || depthFormat === 'stencil8') ? 'z' : ''; if (ps?.gives) for (let i = 0; i < formats.length; i++) { const g = formats[i] && ps.gives.get(i), k = g && kindOfFormat(formats[i]); if (g && g !== k) out += `${out && ','}${i}:${k}`; } return out; };
  const outputsAs = (sh, kinds) => {
    const m = (sh.asKinds ??= new Map()); let v = m.get(kinds);
    if (!v) {
      let code = sh.code;
      for (const [at, k] of kinds.split(',').map((x) => x.split(':'))) if (at === 'z') {
        code = code.replace(/^ *@builtin\(frag_depth\) depth: f32,\n/m, '').replace(/^ *o\.depth = [^\n]*\n/m, '');
        // (no output left: WGSL has no struct without a member)
        if (/^struct PsOut \{\s*\}/m.test(code)) code = code.replace(/^struct PsOut \{\s*\}\n/m, '').replace(/^(fn main\(.*\)) -> PsOut \{/m, '$1 {').replace(/^ *var o: PsOut;\n/m, '').replace(/^ *return o;\n/m, '');
      } else code = code.replace(new RegExp(`(@location\\(${at}\\) t${at}: vec4<)\\w32>`), `$1${k}32>`)
        .replace(new RegExp(`\\bo\\.t${at} = (?:bitcast<vec4<\\w32>>\\((.*?)\\)|(.*?));`), (x, cast, plain) => `o.t${at} = ${k === 'u' ? cast ?? plain : `bitcast<vec4<${k}32>>(${cast ?? plain})`};`);
      m.set(kinds, v = formOf(sh, `o=${kinds}`, () => code, { code }));
    }
    return v;
  };
  // A pixel shader drawn with a vertex shader that does not give all it reads (docs/spec/shaders.md, "An input the
  // vertex shader does not give"): what is not given reads as zeros. WebGPU makes no such pipeline.
  // list: the locations, "1,3", '' for none
  const notFed = (vs, ps) => (ps?.reads && vs.feeds ? [...ps.reads].filter((l) => !vs.feeds.has(l)).join(',') : '');
  const unfed = (sh, list) => {
    const m = (sh.unfedForms ??= new Map()); let v = m.get(list);
    if (!v) {
      let code = sh.code;
      for (const l of list.split(',')) { let type = 'vec4<f32>'; code = code.replace(new RegExp(`^\\s*@location\\(${l}\\)[^\\n]*\\bl${l}: ([\\w<>]+),?\\n`, 'm'), (x, t) => { type = t; return ''; }).replace(new RegExp(`\\bi\\.l${l}\\b`, 'g'), `${type}()`); }
      // (none left, nor its position: WGSL has no struct without a member)
      if (/^struct PsIn \{\s*\}/m.test(code)) code = code.replace(/^struct PsIn \{\s*\}\n/m, '').replace('fn main(i: PsIn)', 'fn main()');
      m.set(list, v = formOf(sh, `i=${list}`, () => code, { code, reads: new Set([...sh.reads].filter((l) => !list.split(',').includes(String(l)))) }));
    }
    return v;
  };
  // A vertex shader's outputs as the pixel shader it is drawn with reads them (docs/spec/shaders.md, "How an input is
  // interpolated"): Direct3D says it in the pixel shader alone, WebGPU wants the two to say the same. And with more
  // outputs than the device passes on, those the pixel shader does not read go.
  // how: "<location>:<mode>,...", '' for none; the mode a letter for perspective, linear or flat, then c or s for
  // centroid or sample, or - for an output that goes
  const MODES = { p: 'perspective, center', pc: 'perspective, centroid', ps: 'perspective, sample', l: 'linear, center', lc: 'linear, centroid', ls: 'linear, sample', f: 'flat' };
  const MODE_OF = Object.fromEntries(Object.entries(MODES).map(([k, v]) => [v, k]));
  const modesFor = (vs, ps) => {
    if (!vs.modes || (ps && !ps.modes)) return '';
    const m = vs.readBy ??= new Map(), by = ps?.digest ?? ''; let v = m.get(by);
    if (v === undefined) {
      const most = device.limits.maxInterStageShaderVariables ?? 16, many = vs.modes.size > most || [...vs.modes.keys()].some((l) => l >= most), out = [];
      for (const [at, mode] of vs.modes) { const want = ps?.modes.get(at); if (want === undefined) { if (many) out.push(`${at}:-`); } else if (want !== mode && MODE_OF[want]) out.push(`${at}:${MODE_OF[want]}`); }
      m.set(by, v = out.join(','));
    }
    return v;
  };
  const givenAs = (sh, how) => {
    const m = (sh.readForms ??= new Map()); let v = m.get(how);
    if (!v) {
      let code = sh.code; const modes = new Map(sh.modes), feeds = sh.feeds && new Set(sh.feeds);
      for (const [at, k] of how.split(',').map((x) => x.split(':'))) {
        if (k === '-') { code = code.replace(new RegExp(`^\\s*@location\\(${at}\\) @interpolate\\([^)]*\\) l${at}: [^\\n]*\\n`, 'm'), '').replace(new RegExp(`^\\s*o\\.l${at} = [^\\n]*\\n`, 'm'), ''); modes.delete(+at); feeds?.delete(+at); }
        else { code = code.replace(new RegExp(`(@location\\(${at}\\) @interpolate\\()[^)]*(\\) l${at}:)`), `$1${MODES[k]}$2`); modes.set(+at, MODES[k]); }
      }
      m.set(how, v = formOf(sh, `m=${how}`, () => code, { code, modes, feeds }));
    }
    return v;
  };
  // A shader some of whose constant buffers are read as storage buffers, as its pipeline has more than the device allows
  // at dynamic offsets (layouts.js storedOf). list: their bindings, "3,5"
  const storedConstants = (sh, list) => {
    const m = (sh.storedForms ??= new Map()); let v = m.get(list);
    if (!v) {
      const stored = new Set(list.split(',').map(Number)), code = sh.code.replace(/^(@group\(0\) @binding\((\d+)\) )var<uniform>/gm, (x, at, b) => (stored.has(+b) ? `${at}var<storage, read>` : x));
      m.set(list, v = formOf(sh, `c=${list}`, () => code, { code, stored }));
    }
    return v;
  };
  // A vertex shader joined to a geometry shader that makes triangles, with the reading of its vertices for a pipeline state
  // and a draw's keys (dxbc2wgsl.js readingVertices). How: what its name says of it, '' for a draw of other primitives
  const fetchOf = (p, vs, k, ibFormat) => {
    if (VERTICES_OF[k.topo] !== vs.info.primitives.vertices) return '';
    let how = `${k.topo}${ibFormat ? (ibFormat === 'uint16' ? 'h' : 'w') : ''}`; const met = new Set(), running = {};
    for (let i = 0; i < p.elements.length; i++) {
      const e = p.elements[i], input = vs.info.inputs.find((x) => x.semantic.toUpperCase() === e.name.toUpperCase() && x.index === e.index), off = e.offset === 0xFFFFFFFF ? (running[e.slot] ?? 0) : e.offset;
      running[e.slot] = off + (typedBytes(e.format) || 4);
      if (!input || met.has(input.location)) continue;   // (an input named twice: the first counts, as in keyed)
      met.add(input.location); how += `,${input.location}:${e.slot}:${off}:${e.format}:${k.strides[i]}:${e.instance ? e.step : 'v'}`;
    }
    return how;
  };
  // A pixel shader whose SV_PrimitiveID is the geometry shader's, joined to the vertex shader it is drawn with
  // (dxbc2wgsl.js primitiveIdFrom). from: that one's info.primitiveId. Also one that reads its location as another type
  const numberFrom = (vs) => vs.info.primitiveId, takesNumber = (vs, ps) => !!ps && !!numberFrom(vs) && (!!ps.info.primitiveId || !!ps.reads?.has(parseInt(numberFrom(vs), 10)));
  const primitiveIdForm = (sh, from) => {
    const m = (sh.idForms ??= new Map()); let v = m.get(from);
    if (!v) { const code = primitiveIdFrom(sh.code, from), at = parseInt(from, 10); m.set(from, v = formOf(sh, `p=${from}`, () => code, { code, reads: new Set([...(sh.reads ?? []), at]), modes: new Map([...(sh.modes ?? []), [at, 'flat']]) })); }
    return v;
  };
  // (null: more buffers than a stage may have, which is said once)
  const fetched = (sh, how) => {
    const m = (sh.fetchForms ??= new Map()); let v = m.get(how);
    if (v === undefined) {
      const f = readingVertices(sh.code, sh.info.inputs, how), n = f && (f.code.match(/ var<storage/g) || []).length, most = device.limits.maxStorageBuffersPerShaderStage;
      if (!f || n > most) { v = null; once(`fetched|${sh.digest}`, `gpu: shader ${sh.digest} is not drawn: it reads ${f ? `${n} buffers, with those of its vertices and indices` : 'more than 16 vertex buffers'}, and the device allows a stage ${most}`); }
      else {
        const more = f.slots.map((slot, i) => ({ kind: 'vertices', space: 0, register: slot, count: 1, resourceKind: 0, group: 1, binding: FETCH + i, nth: i })); if (/^\d+[hw]/.test(how)) more.push({ kind: 'indices', space: 0, register: 0, count: 1, resourceKind: 0, group: 1, binding: FETCH + 16 });
        v = formOf(sh, `g=${how}`, () => f.code, { code: f.code, info: { ...sh.info, resources: [...sh.info.resources, ...more] }, types: { ...sh.types, ...Object.fromEntries(more.map((b) => [`1/${b.binding}`, 'array<u32>'])) }, takes: new Map([[0, 'u'], [1, 'u']]) });
      }
      m.set(how, v);
    }
    return v;
  };
  // A vertex shader that chooses the layer of the target, with the pass's layer as an input at a location of its own
  // (dxbc2wgsl.js layered): the first one it has no input at. The input is a vertex buffer of one element (layerRow), in
  // the first slot the pipeline leaves free, so it takes no binding and no pipeline a layer. Null: no room for it
  const layerForm = (sh) => {
    if (sh.layered !== undefined) return sh.layered;
    let at = 0; while (sh.takes.has(at)) at++;
    if (at >= device.limits.maxVertexAttributes) return (sh.layered = null);
    const code = layered(sh.code, at);
    return (sh.layered = formOf(sh, 'l', () => code, { code, layerAt: at }));
  };
  // The two shaders of a pipeline that draws into several layers a pass (layersAPass). how: "<layers>:<location>" of the
  // vertex shader (the output that says which of them a triangle goes to), with ":<targets>" of the pixel shader. Null: it cannot be so
  const severalForm = (sh, how) => {
    const m = (sh.severalForms ??= new Map()); let v = m.get(how);
    if (v === undefined) {
      const [layers, slot, targets] = how.split(':').map(Number);
      if (targets) { const code = severalLayers(sh.code, { layers, slot, targets }); v = code && formOf(sh, `l=${how}`, () => code, { code }); }
      else { let at = 0; while (sh.takes.has(at)) at++; v = null; if (at < device.limits.maxVertexAttributes) { const code = layered(sh.code, at, { layers, slot }); v = code && formOf(sh, `l=${how}`, () => code, { code, layerAt: at }); } }
      m.set(how, v);
    }
    return v;
  };
  // The vertex shader of a pipeline for a pass into n layers at once (dxbc2wgsl.js allLayers), and the pipeline, made
  // in the background when a pass asks for it (allAt). Null: it cannot be so. (Where a layer is a view of the pass:
  // device.views, how many at most, the native host's; 0 in a browser)
  const viewsForm = (sh, n) => {
    const m = (sh.viewsForms ??= new Map()); let v = m.get(n);
    if (v === undefined) {
      let at = 0; while (sh.takes.has(at)) at++; v = null;
      if (at < device.limits.maxVertexAttributes) { const code = allLayers(sh.code, at); v = code && formOf(sh, `v=${n}`, () => code, { code, layerAt: at }); }
      m.set(n, v);
    }
    return v;
  };
  const viewsIt = async (e, key, eleven, vs, ps, last, n) => {
    const desc = JSON.parse(key); if (desc.fragment && !ps) return null;
    while (vs.code == null) if (!(await reload(vs))) return null;
    const v = viewsForm(vs, n); if (!v) return null;
    desc.views = n; return twinOf(e, desc, last(v, ps), eleven);
  };
  // The pass into all layers at once of what a LayerPass kept (first, descs: the layers' passes; all: gives the first's attachments, each a
  // view of all the layers; fresh: whether nothing was drawn into the first yet). Null: a pipeline is not there (it is asked
  // for), or the layers do not all begin alike
  // (layersAtOnce: into how many of n layers a pass draws: all, or, of more than the device takes, the largest power of two that divides them; 0: not so)
  const layersAtOnce = (n) => { if (device.views >= n) return n; let m = 1; while (2 * m <= device.views && n % (2 * m) === 0) m *= 2; return m > 3 ? m : 0; };
  const plainly = (a) => a && JSON.stringify({ ...a, view: 0, depthSlice: 0 }), alike = (a, b) => plainly(a.depthStencilAttachment) === plainly(b.depthStencilAttachment) && a.colorAttachments.every((c, i) => plainly(c) === plainly(b.colorAttachments[i]));
  const allAt = (p, first, descs, all, fresh) => {
    const n = p.layers, m = layersAtOnce(n); let there = true;
    for (const [what, a] of p.ops) if (what === 'setPipeline') {
      const pl = a[0], twins = pl.views ??= new Map(), twin = twins.get(m); if (twin) continue; there = false; if (twins.has(m)) continue;
      twins.set(m, undefined); (pl.entry.views?.(m) ?? Promise.resolve(null)).catch((err) => { log(`gpu: into all layers at once (shaders ${pl.stages.map((x) => x.name).join(' ')}): ${err.message}`); return null; }).then((x) => twins.set(m, x));
    }
    if (!there) return null;
    const from = fresh ? first : { colorAttachments: first.colorAttachments.map((c) => c && { ...c, loadOp: 'load', clearValue: undefined }), depthStencilAttachment: first.depthStencilAttachment && { ...first.depthStencilAttachment, depthLoadOp: 'load', stencilLoadOp: first.depthStencilAttachment.stencilLoadOp && 'load' } };
    if (!descs.every((d) => alike(from, d))) return null;
    if (fresh) p.first.cancel(); else { p.first.end(); p.count.passes++; }
    const passes = []; for (let k = 0; k < n; k += m) passes.push({ label: 'all layers', views: m, ...all(from, k, m) });
    return passes;
  };
  // ... and that pipeline, made in the background beside the one for a layer a pass (e: its entry; key; vs, ps: its shaders
  // before the forms whose names come after l=, which `last` makes): what its passes are drawn with once it is there. Only
  // where the two take the same bind groups, which a layout of our own says (layouts.js)
  const besideIt = async (e, key, eleven, vs, ps, last) => {
    const desc = JSON.parse(key), fit = layersAPass(desc, device.limits); if (!fit || !vs.feeds) return;
    let slot = 0; while (vs.feeds.has(slot) || ps.reads?.has(slot)) slot++;
    if (slot + 4 > (device.limits.maxInterStageShaderVariables ?? 16)) return;   // (clip distances and built-in inputs count too)
    const how = `${fit.layers}:${slot}`, howPs = `${how}:${fit.targets}`;
    while ((vs.code == null && !vs.severalForms?.has(how)) || (ps.code == null && !ps.severalForms?.has(howPs))) for (const sh of [vs, ps]) if (!(await reload(sh))) return;
    const v = severalForm(vs, how), q = severalForm(ps, howPs); if (!v || !q) return;
    desc.fragment.targets = Array.from({ length: fit.layers }, () => desc.fragment.targets.slice(0, fit.targets)).flat();
    const wide = await twinOf(e, desc, last(v, q), eleven); if (wide) (await e.promise).several = { ...fit, topology: desc.primitive.topology, pl: wide };
  };
  // (the pipeline of this descriptor and these shaders, to be drawn with in the place of e's; null: it cannot be)
  const twinOf = async (e, desc, stages, eleven) => {
    desc.vertex.module = stages[0].name; if (desc.fragment) desc.fragment.module = stages[1].name;
    const k = keyOf(desc); let e2 = byKey.get(keyFor(eleven, k));
    if (!e2) { for (let x; (x = stages.find((y) => y.ready && !y.ready()));) if (!(await x.wait())) return null; e2 = byKey.get(keyFor(eleven, k)) ?? makeKeyed(k, desc, stages, false, eleven); }
    else if (e2.warm && !e2.hit) { e2.hit = true; pipeStats.warm.hit++; }
    const [pl, twin] = await Promise.all([e.promise, e2.promise]);
    if (!pl?.own || pl.own !== twin?.own) return null;
    used.use(twin.key, presents); return twin;
  };
  // ---- depth alone into several layers, over a strip of them in one pass (docs/spec/shaders.md#a-layer-of-the-target) ----
  // The strip's format for a depth buffer's: one that has the same depths, there and back. Depths of 24 bits are floats on
  // an Apple GPU and in SwiftShader (measured: none of 65,536 differs); on another GPU they may be whole numbers
  const floats24 = /^(apple|google)$/.test(device.adapterInfo?.vendor ?? '');
  const stripFormat = (f) => (f === 'depth16unorm' ? f : f.startsWith('depth32float') || (f.startsWith('depth24plus') && floats24) ? 'depth32float' : null);
  // The shaders of such a pipeline (dxbc2wgsl.js overStrip, inItsRow). slot: the location that gives the pixel shader the
  // layer's first row, null: it reads no position. Null: it cannot be so
  const stripForm = (sh, slot) => {
    const m = (sh.stripForms ??= new Map()); let v = m.get(slot);
    if (v === undefined) {
      let code = null, at = 0;
      if (!sh.takes) code = inItsRow(sh.code, slot);
      else {
        while (sh.takes.has(at)) at++;
        // (clip distances take the last of the outputs' locations, four each)
        const outputs = Math.max(-1, slot ?? -1, ...sh.feeds) + 1 + Math.ceil(((sh.info.clipDistances ?? 0) + 2) / 4);
        if (at < device.limits.maxVertexAttributes && outputs <= (device.limits.maxInterStageShaderVariables ?? 16)) code = stripShader(sh.code, at, slot);
      }
      m.set(slot, v = code && formOf(sh, slot === null ? 't' : `t=${slot}`, () => code, sh.takes ? { code, layerAt: at } : { code }));
    }
    return v;
  };
  // ... and the pipeline (as besideIt's; ps: null without a pixel shader), made when a pass asks for it (askStrip)
  const stripIt = async (e, key, eleven, vs, ps, last) => {
    const desc = JSON.parse(key), format = stripFormat(desc.depthStencil.format); if (!format || !vs.feeds) return null;
    while (vs.code == null || (ps && ps.code == null)) for (const sh of [vs, ps]) if (sh && !(await reload(sh))) return null;
    let slot = null;
    if (ps && /\bi\.pos\b/.test(ps.code)) {
      if (ps.reads.size + 4 > (device.limits.maxInterStageShaderVariables ?? 16)) return null;   // (built-in inputs may count too)
      slot = 0; while (vs.feeds.has(slot) || ps.reads.has(slot)) slot++;
    }
    const v = stripForm(vs, slot), q = slot === null ? ps : stripForm(ps, slot); if (!v || (ps && !q)) return null;
    desc.depthStencil.format = format; if (desc.fragment) desc.fragment.targets = [];
    return twinOf(e, desc, last(v, q), eleven);
  };
  // Those asked for, one at a time and none while a draw's own is being made: nothing waits for them
  const stripsAsked = new Set(); let stripBusy = false;
  const askStrip = (pl) => { if (pl.entry.strip) stripsAsked.add(pl); else pl.strip = null; nextStrip(); };
  const nextStrip = () => {
    if (stripBusy || making.size || !stripsAsked.size) return;
    const [pl] = stripsAsked; stripBusy = true;
    pl.entry.strip().catch((err) => { log(`gpu: over a strip (shaders ${pl.stages.map((x) => x.name).join(' ')}): ${err.message}`); return null; })
      .then((twin) => { pl.strip = twin; stripsAsked.delete(pl); stripBusy = false; nextStrip(); });
  };
  // Depths drawn from a texture's into another's: a layer into its rows of the strip, and back. The first instance less
  // 65,536 is how many rows further down they are read. (WebGPU copies depths by whole levels only.) A pipeline a format,
  // made in the background: undefined until it is there
  let depthsModule = null, depthsLayout = null; const depthsPipes = new Map();
  const depthsPipe = (format) => {
    if (!depthsPipes.has(format)) {
      depthsPipes.set(format, undefined);
      depthsModule ??= device.createShaderModule({ code: `
struct Out { @builtin(position) pos: vec4f, @location(0) @interpolate(flat) by: i32 }
@group(0) @binding(0) var t: texture_depth_2d;
@vertex fn vs(@builtin(vertex_index) i: u32, @builtin(instance_index) k: u32) -> Out { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return Out(vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1), i32(k) - 65536); }
@fragment fn fs(o: Out) -> @builtin(frag_depth) f32 { return textureLoad(t, vec2i(o.pos.xy) + vec2i(0, o.by), 0); }` });
      depthsLayout ??= device.createBindGroupLayout({ entries: [{ binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'depth' } }] });
      device.createRenderPipelineAsync({ layout: device.createPipelineLayout({ bindGroupLayouts: [depthsLayout] }), vertex: { module: depthsModule, entryPoint: 'vs' }, fragment: { module: depthsModule, entryPoint: 'fs', targets: [] }, depthStencil: { format, depthWriteEnabled: true, depthCompare: 'always' }, primitive: { topology: 'triangle-list' } })
        .then((pl) => depthsPipes.set(format, pl), (err) => log(`gpu: over a strip (depths of ${format}): ${err.message}`));
    }
    return depthsPipes.get(format);
  };
  const depthsOf = (v) => device.createBindGroup({ layout: depthsLayout, entries: [{ binding: 0, resource: v }] });
  // The strips, by format and size, kept while they are used: STRIPS bytes in all, and none longer than 64 presents after its
  // last use (present). One that goes is for the caller to end once the GPU is done (old: the segment's temps). row: the
  // vertex buffer with a layer's height and how many there are
  const strips = new Map(), STRIPS = 1 << 26, STRIP_TEXELS = 1 << 23;
  const stripOf = (format, w, h, n, old) => {
    const key = `${format}|${w}|${h}|${n}`; let s = strips.get(key);
    if (s) strips.delete(key);
    else {
      const height = n * pitchOf(h), bytes = w * height * texelBytes(format);
      for (const [k, x] of strips) { let all = bytes; for (const y of strips.values()) all += y.bytes; if (all <= STRIPS) break; strips.delete(k); old.push(x.texture, x.row); }
      const texture = device.createTexture({ label: 'a strip of layers', size: { width: w, height }, format, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING }), v = texture.createView();
      const row = device.createBuffer({ size: 8, usage: GPUBufferUsage.VERTEX, mappedAtCreation: true }); new Uint32Array(row.getMappedRange()).set([h, n]); row.unmap();
      s = { texture, row, view: v, group: depthsOf(v), bytes, height, at: 0 };
    }
    strips.set(key, s); s.at = presents; return s;
  };
  // What was kept of a pass of depth alone (p: the LayerPass; d: its first layer, dsView's; at: the layers' attachments; drawn:
  // whether the first had something drawn before), drawn into a strip of the layers in one pass, then each layer's rows into
  // the layer. False: nothing is done, and it goes on as a pass a layer: why is said once, but for pipelines that are not
  // made yet. The two ways give depths that differ a little. So a depth buffer that draws are tested against while
  // they show something else is never drawn so (r.tested), and one that is new to this has a pass a layer in its first two
  // frames, in which such draws are met. Nor is one that no shader has read (r.sampled): its depths are there for such draws,
  // which may come later, and what a strip wrote is not mended then. globalThis.__layersInPasses (a test's switch): a pass a layer from the next pass on
  const overStrip = (enc, old, p, d, at, w, h, drawn) => {
    if (globalThis.__layersInPasses) return false;
    const { r } = d, n = p.layers, format = stripFormat(r.format), pitch = pitchOf(h), max = device.limits.maxTextureDimension2D, cleared = at.map((x) => (x.depthLoadOp === 'clear' ? x.depthClearValue : null)), values = new Set(cleared.slice(1).filter((x) => x !== null));
    if (r.stripAt !== presents) { r.stripAt = presents; r.stripFrames = (r.stripFrames ?? 0) + 1; }
    const how = !clipDistances ? { why: 'the device has no clip-distances' } : !format ? { why: `depths of ${r.format} on this GPU` } : r.tested ? { why: 'draws of more than depth are tested against it' }
      : values.size > 1 ? { why: 'its layers are cleared to different depths' } : w > max || n * pitch > max || w * n * pitch > STRIP_TEXELS ? { why: 'a strip of them is too large' } : !r.sampled && r.stripFrames > 2 ? { why: 'no shader has read them' } : stripNow(p.ops, n, w, h);
    const say = (text) => once(`depth alone|${n}|${w}x${h}|${text}`, `gpu: depth alone into ${n} layers of ${w}x${h}: ${text}`);
    if (how.why) { say(`a pass a layer: ${how.why}`); return false; }
    if (!r.sampled) return false;
    const into = depthsPipe(format), back = depthsPipe(r.format); for (const pl of how.lacks) askStrip(pl);
    if (how.lacks.length || !into || !back || r.stripFrames <= 2) return false;
    say('one pass over a strip');
    const s = stripOf(format, w, h, n, old), clear = [...values][0] ?? cleared[0] ?? 1, row = (k) => k * pitch + ROOM;
    p.first.end();   // (its clears are made: of the stencil too)
    const q = enc.beginRenderPass({ label: 'a strip of layers', colorAttachments: [], depthStencilAttachment: { view: s.view, depthLoadOp: 'clear', depthClearValue: clear, depthStoreOp: 'store' } });
    // (the layers that have something else than that first)
    for (let k = 0; k < n; k++) if (cleared[k] !== clear || (k === 0 && drawn)) {
      q.setPipeline(into); q.setBindGroup(0, depthsOf(view(r, { format: r.format, dim: '2d', mip: d.mip, slice: d.slice + k, aspect: 'depth-only' })));
      q.setViewport(0, row(k), w, h, 0, 1); q.setScissorRect(0, row(k), w, h); q.draw(3, 1, 0, 65536 - row(k));
    }
    q.setViewport(0, 0, w, s.height, 0, 1); q.setScissorRect(0, 0, w, s.height);
    for (const [what, a] of p.ops) {
      if (what === 'setPipeline') { q.setPipeline(a[0].strip); p.drawn(a[0].strip); }
      else if (what === 'setVertexBuffer' && a[1] === p.row) q.setVertexBuffer(a[0], s.row);
      else if (what === 'setViewport') q.setViewport(0, 0, w, s.height, a[4], a[5]);
      else if (what !== 'setScissorRect') q[what](...a);
    }
    q.end();
    for (let k = 0; k < n; k++) {
      const b = enc.beginRenderPass({ label: 'a layer of a strip', colorAttachments: [], depthStencilAttachment: { ...(k ? at[k] : d.load), depthLoadOp: 'clear', depthClearValue: 0 } });
      b.setPipeline(back); b.setBindGroup(0, s.group); b.draw(3, 1, 0, 65536 + row(k)); b.end();
    }
    p.count.passes += n + 2; p.count.strips++; return true;
  };
  // (its buffer: for each layer of a view of n layers a row (layer, n); of each n met, a buffer. Without a target, n is
  // 0, and its row (0, 0) leaves nothing out)
  const layerBuffers = new Map();
  const layerRow = (n) => {
    let b = layerBuffers.get(n);
    if (!b) {
      layerBuffers.set(n, b = device.createBuffer({ size: 8 * Math.max(1, n), usage: GPUBufferUsage.VERTEX, mappedAtCreation: true }));
      const w = new Uint32Array(b.getMappedRange()); for (let k = 0; k < n; k++) { w[2 * k] = k; w[2 * k + 1] = n; } b.unmap();
    }
    return b;
  };
  const sampledTextures = (sh) => sh.info.resources.filter((b) => b.kind === 'srv' && (sh.types[`${b.group}/${b.binding}`] || '').startsWith('texture_'));
  // ---- what a null view reads: zeros, of the binding's WGSL type (WebGPU's resources start as zeros) ----
  // (a buffer's that a shader writes is one of its own: what is stored there is not what a null view gives to read, and
  // WebGPU refuses one buffer both written and read)
  const asides = [];   // (setAside's buffers: the n-th of a dispatch's, by their size)
  const nulls = new Map();
  // (n: an unordered access view's binding. WebGPU refuses one resource bound twice to be written, so each has its own.
  // What a shader writes to one stays there, and is what it reads from it after: host.md says so)
  const nullResource = (kind, type, n = 0) => {
    const key = kind === 'cbv' || kind === 'vertex' ? kind : type.startsWith('array') || type.startsWith('ptr') ? (kind === 'uav' ? `written${n}` : 'buffer') : kind === 'uav' ? `${type}${n}` : type;
    if (nulls.has(key)) return nulls.get(key);
    let v = null;
    if (key === 'cbv' || key === 'buffer' || key.startsWith('written') || key === 'vertex') v = { buffer: device.createBuffer({ size: 65536, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.STORAGE | GPUBufferUsage.VERTEX }) };
    else if (type.startsWith('texture_') && !type.startsWith('texture_storage')) {
      const m = /^texture_(depth_)?(multisampled_)?(1d|2d_array|2d|3d|cube_array|cube)(?:<(\w+)>)?/.exec(type);
      if (m) {
        const [, depth, ms, dim, s] = m, cube = dim.startsWith('cube');
        const format = depth ? 'depth32float' : s === 'i32' ? 'rgba8sint' : s === 'u32' ? 'rgba8uint' : 'rgba8unorm';
        const t = device.createTexture({ size: { width: 1, height: 1, depthOrArrayLayers: cube ? 6 : 1 }, format, sampleCount: ms ? 4 : 1, dimension: dim === '1d' ? '1d' : dim === '3d' ? '3d' : '2d',
          usage: GPUTextureUsage.TEXTURE_BINDING | (ms ? GPUTextureUsage.RENDER_ATTACHMENT : 0) });
        v = t.createView({ dimension: { '2d_array': '2d-array', cube_array: 'cube-array' }[dim] || dim });
      }
    } else {
      const m = /^texture_storage_(1d|2d_array|2d|3d)<(\w+)/.exec(type);
      if (m) v = device.createTexture({ size: { width: 1, height: 1, depthOrArrayLayers: 1 }, format: m[2], dimension: m[1] === '1d' ? '1d' : m[1] === '3d' ? '3d' : '2d', usage: GPUTextureUsage.STORAGE_BINDING }).createView({ dimension: m[1] === '2d_array' ? '2d-array' : m[1] });
    }
    nulls.set(key, v);
    return v;
  };
  // ---- a depth texture read as a float texture ----
  // Direct3D 11 reads a depth buffer through an R24_UNORM_X8 or R32_FLOAT view as Texture2D<float>, sampled with a
  // filtering sampler. WebGPU binds depth only as texture_depth_* or as an unfilterable float texture. The translated
  // shader says texture_2d<f32> (the bytecode does not say depth): it reads a float copy instead, made by a render pass
  // from the depth, again when the depth was written since (r.gen, counted by the writes below)
  const floatOfDepth = device.features.has('float32-filterable') ? 'r32float' : 'r16float';
  const depthCopyModule = device.createShaderModule({ code: `
@group(0) @binding(0) var t: texture_depth_2d;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn fs(@builtin(position) p: vec4f) -> @location(0) vec4f { return vec4f(textureLoad(t, vec2i(p.xy), 0), 0, 0, 1); }` });
  let depthCopyPipe = null;
  // (the copy as a resource-like object, for view(); before(): ends the pass the copy is recorded outside of)
  const depthAsFloat = (r, enc, before) => {
    if (rec) rec.no ||= 1;
    if (!r.asFloat) {
      const dim = r.dim === 3 ? '3d' : '2d';
      r.asFloat = { gpu: device.createTexture({ size: { width: r.width, height: r.height, depthOrArrayLayers: r.depth }, label: 'depth as float', format: floatOfDepth, mipLevelCount: r.mips, dimension: dim, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT }), views: new Map(), format: floatOfDepth, gen: -1, parts: [] };
    }
    const c = r.asFloat;
    if (c.gen === (r.gen ?? 0)) return c;
    const parts = writtenSince(r, c); if (!parts.length) return c;
    before();
    depthCopyPipe ??= device.createRenderPipeline({ layout: 'auto', vertex: { module: depthCopyModule, entryPoint: 'vs' }, fragment: { module: depthCopyModule, entryPoint: 'fs', targets: [{ format: floatOfDepth }] }, primitive: { topology: 'triangle-list' } });
    for (let j = 0; j < parts.length; j += 2) {
      const m = parts[j], layer = parts[j + 1], p = enc.beginRenderPass({ label: 'depth as float', colorAttachments: [{ view: view(c, { format: floatOfDepth, dim: '2d', mip: m, slice: layer }), loadOp: 'clear', clearValue: [0, 0, 0, 0], storeOp: 'store' }] });
      p.setPipeline(depthCopyPipe);
      p.setBindGroup(0, device.createBindGroup({ layout: depthCopyPipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: view(r, { format: r.format, dim: '2d', mip: m, slice: layer, aspect: 'depth-only' }) }] }));
      p.draw(3); p.end(); countCopy('floats', Math.max(1, r.width >> m) * Math.max(1, r.height >> m) * texelBytes(floatOfDepth));
    }
    return c;
  };
  // ---- a float texture compared against as a depth texture ----
  // Direct3D 11 compares (sample_c, gather4_c) against an R32_FLOAT or R16_UNORM texture as against a depth buffer;
  // WebGPU only against a depth format. The translated shader says texture_depth_* for a texture it compares against:
  // one of another format is read through a depth32float copy, made by a render pass that writes its texels as depths
  // (clamped to [0, 1]), again when the texture was written since (r.gen)
  const depthOfFloatModule = device.createShaderModule({ code: `
@group(0) @binding(0) var t: texture_2d<f32>;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn fs(@builtin(position) p: vec4f) -> @builtin(frag_depth) f32 { return textureLoad(t, vec2i(p.xy), 0).r; }` });
  let depthOfFloatPipe = null;
  // the buffer of the copies between textures of two formats (copyThrough), kept; and the most such a copy takes at once.
  // A copy that cannot go in bands (a level of depths, a copy onto a part of itself) may be larger: those share `large`,
  // which goes when no copy used it for 64 presents (largeAt: the present of the last one)
  let across = null, large = null, largeAt = 0; const ACROSS = 16777216;
  const acrossBuffer = (size, old) => {
    const big = size > ACROSS; let b = big ? large : across; if (big) largeAt = presents;
    if (b && b.size >= size) return b;
    if (b) old.push(b);
    b = device.createBuffer({ label: 'between two formats', size: big ? Math.ceil(size / 1048576) * 1048576 : Math.max(262144, 2 ** Math.ceil(Math.log2(size))), usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST });
    if (big) large = b; else across = b;
    return b;
  };
  // The view [off, off + size) of a buffer that a shader reads through a texture (texture: true; dxbc2wgsl.js
  // MAX_STORAGE), or in an image built before as a uniform buffer of `bytes`: a copy, with zeros after the view's end,
  // for a texture then copied into its rows of texels. It is made again when the GPU wrote the buffer since
  // (r.gpuWrites) or bytes of the view were sent (c.old, sent.js). What this segment sends goes before its commands, so
  // a copy made in it has that; a copy of an earlier segment is good when nothing of the view is to be sent.
  // The whole rows of a view go from the buffer straight into the texture, the rest of it through a buffer of one row
  // that is zeros after the view's end. (All of it went through a padded buffer: every byte copied twice.) What WebGPU asks
  // of copyBufferToTexture, and what decides: the offset in the buffer is a multiple of a texel's 16 bytes. A view that
  // begins elsewhere (elements of 72 bytes) still goes through a padded buffer whole. The other rules hold always: a
  // row's bytes are a multiple of 256, whole rows of the view end inside the buffer, and every buffer has COPY_SRC
  const ROW = 16 * ROW_TEXELS, COPIES = 64;   // (COPIES: views kept of a buffer: one whose place moves at each write makes a new one each time)
  const uniformCopy = (r, off, size, bytes, enc, segment, before, temps, texture = false) => {
    if (rec) rec.no = true;
    const all = r.asUniform ??= new Map(), key = `${off}/${size}${texture ? '/t' : ''}`, writes = r.gpuWrites ?? 0;
    let c = all.get(key);
    if (c && c.writes === writes && (c.segment === segment || (!c.old && book.current(r, off, size)))) return c;
    const straight = texture && off % 16 === 0 ? size - size % ROW : 0, rest = size - straight, top = straight / ROW;
    if (!c) {
      if (all.size >= COPIES) { for (const x of all.values()) { if (x.buffer) temps.push(x.buffer); if (x.texels) temps.push(x.texels); } all.clear(); }
      all.set(key, c = { buffer: rest === 0 ? null : device.createBuffer({ size: bytes - straight, usage: (texture ? GPUBufferUsage.COPY_SRC : GPUBufferUsage.UNIFORM) | GPUBufferUsage.COPY_DST }), offset: 0, size: bytes, from: off, end: off + size, old: false });
      if (texture) { c.texels = device.createTexture({ label: 'a buffer in a texture', size: { width: ROW_TEXELS, height: bytes / ROW }, format: 'rgba32uint', usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST }); c.view = c.texels.createView(); }
    }
    before();
    if (straight) enc.copyBufferToTexture({ buffer: r.gpu, offset: off, bytesPerRow: ROW }, { texture: c.texels }, { width: ROW_TEXELS, height: top });
    if (rest) enc.copyBufferToBuffer(r.gpu, off + straight, c.buffer, 0, rest);
    if (texture && rest) enc.copyBufferToTexture({ buffer: c.buffer, bytesPerRow: ROW }, { texture: c.texels, origin: { x: 0, y: top } }, { width: ROW_TEXELS, height: c.texels.height - top });
    c.writes = writes; c.segment = segment; copied.push(c);
    stats.uniformCopies = (stats.uniformCopies ?? 0) + 1; stats.viewBytes.straight += straight; stats.viewBytes.padded += rest;
    return c;
  };
  let copied = [];   // (this segment's copies: they have what its uploads sent)
  const floatAsDepth = (r, enc, before) => {
    if (rec) rec.no ||= 1;
    if (!r.asDepth) {
      r.asDepth = { gpu: device.createTexture({ size: { width: r.gpu.width, height: r.gpu.height, depthOrArrayLayers: r.depth }, label: 'float as depth', format: 'depth32float', mipLevelCount: r.mips, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT }), views: new Map(), format: 'depth32float', gen: -1, parts: [] };
    }
    const c = r.asDepth;
    if (c.gen === (r.gen ?? 0)) return c;
    const parts = writtenSince(r, c); if (!parts.length) return c;
    before();
    for (let j = 0; j < parts.length; j += 2) { const m = parts[j]; drawDepths(enc, r, m, parts[j + 1], c, m, parts[j + 1]); countCopy('depths', Math.max(1, r.gpu.width >> m) * Math.max(1, r.gpu.height >> m) * 4); }
    return c;
  };
  // one level and layer of a float texture into one of a depth32float texture c, of the same size
  const drawDepths = (enc, r, m, layer, c, to, slice) => {
    depthOfFloatPipe ??= device.createRenderPipeline({ layout: 'auto', vertex: { module: depthOfFloatModule, entryPoint: 'vs' }, fragment: { module: depthOfFloatModule, entryPoint: 'fs', targets: [] }, depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'always' }, primitive: { topology: 'triangle-list' } });
    const p = enc.beginRenderPass({ label: 'float as depth', colorAttachments: [], depthStencilAttachment: { view: view(c, { format: 'depth32float', dim: '2d', mip: to, slice }), depthLoadOp: 'clear', depthClearValue: 0, depthStoreOp: 'store' } });
    p.setPipeline(depthOfFloatPipe);
    p.setBindGroup(0, device.createBindGroup({ layout: depthOfFloatPipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: view(r, { format: r.format, dim: '2d', mip: m, slice: layer }) }] }));
    p.draw(3); p.end();
  };
  // ---- a texture read through a view as WebGPU cannot read it ----
  // Direct3D 11 reads a typeless texture's bits in the view's format, whatever another view wrote them as: an
  // R16G16_TYPELESS one as R16G16_UNORM, R16G16_FLOAT, R16G16_UINT, R32_UINT and more. WebGPU's texture has one format,
  // and views in that and its sRGB twin. A view of another format of the same size is read through a texture of its
  // own with the same bits (bitsAs). '' where the texture itself can be read; null: no copy does it either
  const otherBits = (r, dxgi) => {
    const f = FORMATS[dxgi];
    if (!f || f === r.format || SRGB[r.format] === f || FORMATS[r.dxgi] === f || isDepth(r.format)) return '';
    if (isDepth(f) || blockOf(f) !== 1 || blockOf(r.format) !== 1 || texelBytes(f) !== texelBytes(r.format) || (r.samples || 1) > 1 || (/16[us]norm$/.test(f) && !tier1)) return null;
    return f;
  };
  // (the copies are kept with the texture, by what they are, and made again when it was written since: r.gen)
  const countCopy = (what, bytes) => { const c = stats.copies[what]; c.copies++; c.bytes += bytes; };
  const bitsAs = (r, format, enc, before) => {
    if (rec) rec.no ||= 1;
    const copies = r.copies ??= new Map(), key = `bits ${format}`; let c = copies.get(key);
    const at = (m) => ({ width: Math.max(1, r.gpu.width >> m), height: Math.max(1, r.gpu.height >> m), depthOrArrayLayers: r.dim === 3 ? Math.max(1, r.gpu.depthOrArrayLayers >> m) : r.gpu.depthOrArrayLayers }), pitch = (w) => Math.ceil(w * texelBytes(format) / 256) * 256;
    if (!c) {
      const z = at(0);
      copies.set(key, c = { gpu: device.createTexture({ size: z, format, dimension: r.gpu.dimension, mipLevelCount: r.mips, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST }), views: new Map(), format, dim: r.dim, depth: r.depth, mips: r.mips, gen: -1,
        words: device.createBuffer({ size: pitch(z.width) * z.height * z.depthOrArrayLayers, usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST }) });
      once(`bits|${r.dxgi}|${format}`, `gpu: a texture of ${r.format} (DXGI format ${r.dxgi}) read as ${format}: through a copy of its bits`);
    }
    if (c.gen === (r.gen ?? 0)) return c;
    before();
    for (let m = 0; m < r.mips; m++) {
      const z = at(m), b = { buffer: c.words, bytesPerRow: pitch(z.width), rowsPerImage: z.height };
      enc.copyTextureToBuffer({ texture: r.gpu, mipLevel: m }, b, z); enc.copyBufferToTexture(b, { texture: c.gpu, mipLevel: m }, z);
      countCopy('bits', 2 * b.bytesPerRow * z.height * z.depthOrArrayLayers);
    }
    c.gen = r.gen ?? 0;
    return c;
  };
  // Direct3D 11 filters the 16-bit normalized formats; WebGPU binds them only as unfilterable floats. One that a shader
  // reads through a sampler is read through a copy in 32-bit floats, which hold each of its values, 0 and 1 exactly
  // (16-bit ones, rounded, on a device that does not filter 32-bit ones): the filter works on the numbers. None is made
  // on a device that filters them, and says so (filters16: the native host's).
  // Direct3D 11 reads a depth buffer's stencil through an X24_TYPELESS_G8_UINT or X32_TYPELESS_G8X24_UINT view as a
  // Texture2D<uint2>, the stencil in its green. WebGPU's view of the stencil has it in its red: a copy of two bytes, 0
  // and the stencil. Each is made by a render pass
  const numberPipes = new Map(), STENCIL_VIEW = new Set([22, 47]), wideFloat = device.features.has('float32-filterable') ? '32float' : '16float';
  const filterable = (f) => (!device.filters16 && /^(r|rg|rgba)16[us]norm$/.test(f) ? f.replace(/16[us]norm$/, wideFloat) : '');
  const numbersAs = (r, format, enc, before) => {
    if (rec) rec.no ||= 1;
    const stencil = isDepth(r.format), copies = r.copies ??= new Map(); let c = copies.get(format);
    if (!c) copies.set(format, c = { gpu: device.createTexture({ size: { width: r.gpu.width, height: r.gpu.height, depthOrArrayLayers: r.depth }, format, mipLevelCount: r.mips, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.RENDER_ATTACHMENT }), views: new Map(), format, gen: -1 });
    if (c.gen === (r.gen ?? 0)) return c;
    before();
    let pl = numberPipes.get(format);
    if (!pl) {
      const module = device.createShaderModule({ code: `
@group(0) @binding(0) var t: texture_2d<${stencil ? 'u32' : 'f32'}>;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn fs(@builtin(position) p: vec4f) -> @location(0) ${stencil ? 'vec4u { return vec4u(0u, textureLoad(t, vec2i(p.xy), 0).r, 0u, 1u); }' : 'vec4f { return textureLoad(t, vec2i(p.xy), 0); }'}` });
      const layout = device.createPipelineLayout({ bindGroupLayouts: [device.createBindGroupLayout({ entries: [{ binding: 0, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: stencil ? 'uint' : 'unfilterable-float' } }] })] });
      numberPipes.set(format, pl = device.createRenderPipeline({ layout, vertex: { module, entryPoint: 'vs' }, fragment: { module, entryPoint: 'fs', targets: [{ format }] }, primitive: { topology: 'triangle-list' } }));
    }
    for (let layer = 0; layer < r.depth; layer++) for (let m = 0; m < r.mips; m++) {
      const p = enc.beginRenderPass({ label: 'texels as another number', colorAttachments: [{ view: view(c, { format, dim: '2d', mip: m, slice: layer }), loadOp: 'clear', clearValue: [0, 0, 0, 0], storeOp: 'store' }] });
      p.setPipeline(pl);
      p.setBindGroup(0, device.createBindGroup({ layout: pl.getBindGroupLayout(0), entries: [{ binding: 0, resource: view(r, { format: r.format, dim: '2d', mip: m, slice: layer, aspect: stencil ? 'stencil-only' : 'all' }) }] }));
      p.draw(3); p.end();
      countCopy('numbers', Math.max(1, r.gpu.width >> m) * Math.max(1, r.gpu.height >> m) * texelBytes(format));
    }
    c.gen = r.gen ?? 0;
    return c;
  };
  // A level that a draw of Direct3D 12's reads and draws into at once: a copy of it as it is before the draw. Direct3D has no rule for what
  // such a draw reads, and a GPU gives it what is there. WebGPU refuses the two together
  const asItWas = (r, mip, enc, before) => {
    const copies = r.copies ??= new Map(), at = (n) => Math.max(1, n >> mip); let c = copies.get('own');
    if (!c) copies.set('own', c = { gpu: device.createTexture({ label: 'read by a draw into it', size: { width: r.gpu.width, height: r.gpu.height, depthOrArrayLayers: r.depth }, format: r.format, mipLevelCount: r.mips, usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST }), views: new Map(), format: r.format, gen: -1 });
    before(); enc.copyTextureToTexture({ texture: r.gpu, mipLevel: mip }, { texture: c.gpu, mipLevel: mip }, { width: at(r.gpu.width), height: at(r.gpu.height), depthOrArrayLayers: r.depth });
    countCopy('own', at(r.gpu.width) * at(r.gpu.height) * r.depth * texelBytes(r.format)); return c;
  };
  // the copy a shader resource view is read through (null: none is needed, or there is none; the pair is then said)
  let through = null;   // (the first copy, when the one readAs gives is made of it)
  const readAs = (r, dxgi, type, filtered, enc, before) => {
    through = null;
    if ((r.samples || 1) > 1) return null;
    if (isDepth(r.format)) {
      if (!type.includes('<u32>')) return null;
      if (/stencil8/.test(r.format) && STENCIL_VIEW.has(dxgi)) return numbersAs(r, 'rg8uint', enc, before);
    }
    const bits = isDepth(r.format) ? null : otherBits(r, dxgi);
    if (bits === null) { once(`view|${r.dxgi}|${dxgi}`, `gpu: a texture of ${r.format} (DXGI format ${r.dxgi}) has a view of DXGI format ${dxgi} (${FORMATS[dxgi]}): read as ${r.format}, no copy of it is made`); return null; }
    const own = bits ? bitsAs(r, bits, enc, before) : null, wide = filtered && r.dim === 2 && type.includes('<f32>') ? filterable(bits || r.format) : '';
    through = own; return wide ? numbersAs(own ?? r, wide, enc, before) : own;
  };
  // a texture's writes are counted (r.gen): a copy of it in another format (above) is made again after one. A pass
  // counts as a write of each of its targets, and a binding a shader may write it through as one.
  // A write of one level and layer says which (r.parts; r.whole: the last write of all), so that a copy level by level
  // (depthAsFloat) makes only those again: Shadow of the Tomb Raider draws the levels of its small depth buffers one
  // from the other. depth: false for a write of the stencil alone. Every write is counted here, those of the explicit
  // records too: r.gen alone does not say what was written
  // (texels a shader wrote as words, texelsOf, are brought to their texture when it is next used as one: broughtHome, which the
  // list being recorded sets. Every use says so first: a read by syncTitleTexture, a write here)
  // (homeNow: with no list being recorded, what is presented or read back)
  const homeNow = (r) => {
    const l = r.away, enc = device.createCommandEncoder(); r.away = null;
    for (const t of l) { t.texture.texture = r.gpu; enc.copyBufferToTexture(t.rows, t.texture, t.extent); }
    sending.submit([enc.finish()]);
  };
  let broughtHome = homeNow;
  const wroteTexture = (r, mip = -1, layer = 0, depth = true) => {
    if (!r || !r.dim) return;
    if (r.away) broughtHome(r);
    const g = r.gen = (r.gen ?? 0) + 1; if (!depth) return;
    if (mip < 0 || r.dim === 3) r.whole = g; else (r.parts ??= [])[mip + layer * r.mips] = g;
  };
  // the levels and layers of a texture written since its copy c has them: [mip, layer, ...]; they count as copied
  const writtenSince = (r, c) => {
    const out = []; c.gen = r.gen ?? 0;
    for (let layer = 0; layer < r.depth; layer++) for (let m = 0; m < r.mips; m++) {
      const k = m + layer * r.mips, g = Math.max(r.whole ?? 0, r.parts?.[k] ?? 0); if ((c.parts[k] ?? -1) < g) { c.parts[k] = g; out.push(m, layer); }
    }
    return out;
  };
  // a texture's texel as one word: a format of 4 bytes a texel that is no depth; and whether a view of 32-bit elements
  // is one of such a texture in another format
  const wordTexel = (f) => !isDepth(f) && blockOf(f) === 1 && texelBytes(f) === 4;
  const words32 = (r, dxgi) => { const f = FORMATS[dxgi]; return /^r32/.test(f ?? '') && f !== r.format && wordTexel(r.format); };
  // The formats of 4 bytes a texel that WebGPU stores into and does not load from, as words the shader unpacks and packs
  // itself: `words.<format>`. (The small floats are cut from a half's, as Direct3D's conversion rounds them: towards zero)
  const PACKED = {
    rg11b10ufloat: ['vec4<f32>(unpack2x16float(((w & 0x7ffu) << 4u) | ((w & 0x3ff800u) << 9u)), unpack2x16float((w >> 22u) << 5u).x, 1.0)',
      'let c = clamp(v.xyz, vec3<f32>(), vec3<f32>(65024.0)); let a = pack2x16float(c.xy); let b = pack2x16float(vec2<f32>(c.z, 0.0)); let w = ((a & 0xffffu) >> 4u) | ((a >> 20u) << 11u) | ((b >> 5u) << 22u);'],
    rg16float: ['vec4<f32>(unpack2x16float(w), 0.0, 1.0)', 'let w = pack2x16float(v.xy);'],
    rgb10a2unorm: ['vec4<f32>(vec3<f32>(vec3<u32>(w, w >> 10u, w >> 20u) & vec3<u32>(1023u)) / 1023.0, f32(w >> 30u) / 3.0)',
      'let c = vec4<u32>(round(saturate(v) * vec4<f32>(1023.0, 1023.0, 1023.0, 3.0))); let w = c.x | (c.y << 10u) | (c.z << 20u) | (c.w << 30u);'],
  };
  const asWords = (f, was) => (PACKED[f] && !/int$/.test(was) ? `words.${f}` : null);
  // The loads and stores of a storage texture that holds another kind of number (to) than the shader's type (from): the
  // bits. A store's go through a function: WGSL works a constant's out while it compiles, and refuses those of a NaN
  const storageBits = (code, name, to, from) => {
    const as = `_${from}_as_${to}`; let out = '', at = 0, stores = false;
    for (const m of code.matchAll(new RegExp(`\\btexture(Load|Store)\\(${name}, `, 'g'))) {
      let i = m.index + m[0].length, depth = 1, last = i;   // (last: where the call's last argument begins)
      for (; depth; i++) { const c = code[i]; if (c === '(' || c === '[') depth++; else if (c === ')' || c === ']') depth--; else if (c === ',' && depth === 1) last = i + 1; }
      if (m[1] === 'Store') stores = true;
      out += m[1] === 'Load' ? `${code.slice(at, m.index)}bitcast<vec4<${from}>>(${code.slice(m.index, i)})` : `${code.slice(at, last)} ${as}(${code.slice(last, i - 1).trim()}))`;
      at = i;
    }
    out += code.slice(at);
    return stores && !out.includes(`fn ${as}(`) ? `${out}\nfn ${as}(v: vec4<${from}>) -> vec4<${to}> { return bitcast<vec4<${to}>>(v); }\n` : out;
  };
  // A storage texture is declared in a format the translator took from the shader's type (rgba8unorm for a unorm
  // one, rgba16float for a float one, r32float for one it reads too); WebGPU wants the format of the view bound. The
  // shader is made again with the bound views' formats, formats: "0=r8unorm,2=rg16float" (binding=format)
  const storageAs = (sh, formats) => {
    const m = (sh.storage ??= new Map()); let v = m.get(formats);
    if (!v) {
      const to = new Map(formats.split(',').map((x) => x.split('=')));
      // (words: the texels as a buffer of 32-bit words, texelsOf: each load and store of the texture is one of a word)
      const words = [], loaded = new Set();   // (loaded: those of them the shader loads from)
      let code = sh.code.replace(/^@group\(3\) @binding\((\d+)\) var (u\d+): texture_storage_(\w+)<(\w+), (\w+)>;/gm, (x, b, name, dim, was, access) => {
        if (!to.has(b)) return x;
        const [kind, packed] = to.get(b).split('.'); if (kind !== 'words') return `@group(3) @binding(${b}) var ${name}: texture_storage_${dim}<${to.get(b)}, ${access}>;`;
        words.push(+b); if (access === 'read_write') loaded.add(+b);
        const array = dim === '2d_array', n = new RegExp(`\\btexture(?:Load|Store)\\(${name}, vec[23]<u32>\\(`).test(sh.code) ? 'u32' : 'i32', at = { '1d': n, '3d': `vec3<${n}>` }[dim] ?? `vec2<${n}>`, q = { '1d': 'vec3<u32>(u32(p), 0u, 0u)', '3d': 'vec3<u32>(p)' }[dim] ?? `vec3<u32>(vec2<u32>(p), ${array ? 'u32(l)' : '0u'})`;
        const ty = /uint$/.test(was) ? 'u32' : /sint$/.test(was) ? 'i32' : 'f32', args = `p: ${at}${array ? ', l: i32' : ''}`;
        if (packed) return [...texelWords(name, +b, false), `fn ${name}_load(${args}) -> vec4<f32> { let w = ${name}[${name}_at(${q})]; return ${PACKED[packed][0]}; }`,
          `fn ${name}_store(${args}, v: vec4<f32>) { ${PACKED[packed][1]} ${name}[${name}_at(${q})] = w; }`].join('\n');
        return [...texelWords(name, +b, false), `fn ${name}_load(${args}) -> vec4<${ty}> { return vec4<${ty}>(bitcast<${ty}>(${name}[${name}_at(${q})]), 0, 0, 1); }`,
          `fn ${name}_store(${args}, v: vec4<${ty}>) { ${name}[${name}_at(${q})] = bitcast<u32>(v.x); }`].join('\n');
      });
      for (const b of words) code = code.replace(new RegExp(`\\btexture(Load|Store)\\(u${b}, `, 'g'), (x, f) => `u${b}_${f.toLowerCase()}(`).replace(new RegExp(`\\btextureDimensions\\(u${b}\\)`, 'g'), `u${b}_size.xy`);
      // (a view of another kind of number than the shader's type: the store and the load take the bits, as the GPUs of
      // Direct3D do. WebGPU's call wants the texture's own kind)
      const numbers = (f) => (/uint$/.test(f) ? 'u32' : /sint$/.test(f) ? 'i32' : 'f32');
      for (const [, b, was] of sh.code.matchAll(/^@group\(3\) @binding\((\d+)\) var u\d+: texture_storage_\w+<(\w+), \w+>;/gm)) {
        const f = to.get(b); if (f && !f.startsWith('words') && numbers(f) !== numbers(was)) code = storageBits(code, `u${b}`, numbers(f), numbers(was));
      }
      const info = words.length ? { ...sh.info, resources: sh.info.resources.flatMap((b) => (b.group === 3 && words.includes(b.binding) ? [{ ...b, format: undefined, texels: true, loads: loaded.has(b.binding) }, texelSize(b.register)] : [b])) } : sh.info;
      v = formOf(sh, `f=${formats}`, () => code, { code, info, types: typesOf(code) });
      m.set(formats, v);
    }
    return v;
  };
  // A stage of a pipeline: its module, entry point and overrides. A DXBC or DXIL translation's entry point is `main`. A
  // SPIR-V one's is the one the pipeline state's trailer names (its WGSL name, from the JSON's entries), and its
  // overrides are the trailer's specialization constants that the translation kept (@id(n): by "n"; one frozen at build
  // time to another value is said once), and in a vertex shader pisco_ysign.
  // A SPIR-V texel buffer's format is an override of its translation (spirv-prep.js texelBuffers), set from the bound
  // view's. So is a DXBC typed buffer's, with the place of its first element (dxbc2wgsl.js typedView)
  // (slot: the desc's shader field, GPU_PSO_TRAILER's; ysign: -1, or +1 for a negative-height viewport; texels: the
  // texel buffers' formats, "<slot>.<override>=<DXGI format>,...", and a pixel shader's storage textures', no overrides
  // but storageAs()'s: "1.~<binding>=<format>")
  // (a typed buffer's view: the range bound, from a multiple of 256 bytes to a whole word, the bytes in it before the
  // first element and those after the last)
  const typedRange = (d) => {
    const e = elementBytes(d), from = viewFrom(d, e), off = from - from % 256, bytes = d[5] * e, size = bytes && Math.ceil((from + bytes - off) / 4) * 4;
    return { off, size, first: from - off, tail: bytes && off + size - from - bytes };
  };
  // The uniforms beside the buffers bound 'exact' (viewsAnywhere): the words before a view's first in its range, 0 to 63,
  // and those after its last, in one buffer that has them all, written once: which one is a matter of the place bound
  let placesBuffer = null; const placeRows = [];
  const placeRow = (first, pad) => placeRows[first * 64 + pad] ??= (() => {
    if (!placesBuffer) {
      placesBuffer = device.createBuffer({ size: 4096 * 256, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true });
      const w = new Uint32Array(placesBuffer.getMappedRange()); for (let k = 0; k < 4096; k++) { w[k * 64] = k >> 6; w[k * 64 + 1] = k & 63; } placesBuffer.unmap();
    }
    return { buffer: placesBuffer, offset: (first * 64 + pad) * 256, size: 16 };
  })();
  // Where the views of a shader's typed buffers begin (dxbc2wgsl.js PLACES), as its uniform: words, one a buffer
  // (placeOf), at most MAX_PLACES. Each set of them is written once and kept, so it is always the same object to a bind group. A
  // tree by the words finds it, with no key made: a draw of Gothic 1 Remake's asks for up to two. With 16,384 sets
  // (4 MB) it starts again; the groups made keep the buffers they have
  const placeOf = (at) => at.first | (at.tail << 8), PLACE_ROWS = 256, setWords = new Uint32Array(12);
  let placeSets = new Map(), placeSetsN = 0, placeSetsBuffer = null;
  const placeSet = (words) => {
    if (placeSetsN >= 16384) { placeSets = new Map(); placeSetsN = 0; }
    let node = placeSets; for (let j = 0; j < words.length; j++) { let next = node.get(words[j]); if (!next) node.set(words[j], next = new Map()); node = next; }
    if (node.row) return node.row;
    const n = placeSetsN++ % PLACE_ROWS; if (!n) placeSetsBuffer = device.createBuffer({ label: 'where views begin', size: 256 * PLACE_ROWS, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    setWords.fill(0); setWords.set(words); device.queue.writeBuffer(placeSetsBuffer, 256 * n, setWords);
    return (node.row = { buffer: placeSetsBuffer, offset: 256 * n, size: 48 });
  };
  const said = new Set();
  const once = (k, text) => { if (!said.has(k)) { said.add(k); log(text); } };
  // DepthClipEnable off: a triangle nearer than the near plane, or past the far one, is drawn, its depth clamped to the
  // viewport's range (a sun's shadow map: casters between the sun and the map's box). WebGPU's depth-clip-control
  const unclipped = (raster) => {
    if (raster.clip) return false;
    if (device.features.has('depth-clip-control')) return true;
    once('depth clip', 'gpu: a pipeline without depth clipping on a device without depth-clip-control: triangles past the near and far planes are cut'); return false;
  };
  // A vertex element of 32-bit numbers whose kind is not the shader input's (a layout of R32G32B32A32_FLOAT, an input
  // declared uint): Direct3D gives the shader the bits, and so does the format of the shader's kind. WebGPU refuses the
  // pair, and one of smaller numbers stays refused (their conversion to 32 bits is the element's, not the input's)
  const takenAs = (vs, location, format) => {
    const want = { f: 'float32', u: 'uint32', i: 'sint32' }[vs.takes?.get(location)], m = /^(float32|uint32|sint32)(x\d)?$/.exec(format);
    return want && m && m[1] !== want ? want + (m[2] ?? '') : format;
  };
  const viewsOf = (texels, slot) => Object.fromEntries((texels ? texels.split(',') : []).map((kv) => kv.split('=')).filter(([k]) => k.startsWith(`${slot}.`) && k[2] !== '~').map(([k, f]) => [k.slice(2), +f]));   // (the overrides of a stage's typed buffers)
  const named = (sh) => ({ module: sh.name, info: sh.info, digest: sh.digest });   // (programmable's shader, for a key)
  const programmable = (p, sh, slot, stage, ysign = -1, texels = '') => {
    const out = { module: sh.module, entryPoint: 'main' }, constants = viewsOf(texels, slot);
    if (Object.keys(constants).length) out.constants = constants;
    if (!sh.info.spirv) return out;
    const t = p.trailer?.[slot], e = t?.entry ? sh.info.entries?.find((x) => x.name === t.entry && x.stage === stage) : null;
    if (t?.entry && !e) once(`entry|${sh.digest}|${t.entry}`, `gpu: shader ${sh.digest} has no ${stage} entry point "${t.entry}"; using its first`);
    out.entryPoint = e?.wgsl ?? sh.info.entries?.find((x) => x.stage === stage)?.wgsl ?? sh.info.entry ?? 'main';
    for (const [id, bits] of t?.spec || []) {
      const s = sh.info.specs?.find((x) => x.id === id);
      if (s) { constants[String(id)] = specValue(s.type, bits); continue; }
      const f = sh.info.frozen?.find((x) => x.id === id);
      if (f && f.bits !== bits) once(`frozen|${sh.digest}|${id}|${bits}`, `gpu: shader ${sh.digest}: specialization constant ${id} is ${bits >>> 0} here, frozen at ${f.bits} when it was translated`);
    }
    if (stage === 'vertex' && sh.info.ysign) constants[sh.info.ysign] = ysign;
    if (Object.keys(constants).length) out.constants = constants;
    return out;
  };
  // (a compute or pixel shader with the stores of smallStores in it, once for each set of its buffers)
  const storesSmall = (sh, names) => {
    const m = (sh.smalls ??= new Map()), k = names.join(','); let v = m.get(k);
    if (!v) { const code = smallStores(sh.code, sh.info, names); m.set(k, v = formOf(sh, `n=${k}`, () => code, { code, types: typesOf(code) })); }
    return v;
  };
  // a compute pipeline state's WebGPU pipeline, once (and once for each set of storage formats it is bound with): the
  // pipeline (null: none can be made), or a promise of it while it is made, the same one for all who ask (a list's scout
  // and its dispatches). ahead: asked for before its dispatch
  const computing = new Map();
  const computePipeline = (p, formats = '', texels = '', ahead = false) => {
    const key = `c${p.id}|${formats}|${texels}`, known = pipelineCache.get(key); if (known !== undefined) return known;
    let m = computing.get(key);
    if (!m) { if (ahead) stats.compute.ahead++; computing.set(key, m = makeCompute(p, formats, texels).then((pl) => { pipelineCache.set(key, pl); return pl; }).finally(() => computing.delete(key))); }
    return m;
  };
  // the form of a compute shader that its pipeline is made of (null: its WGSL cannot be had again). twelve: Direct3D 12's,
  // placed; smallOf(cs): its buffers with small stores (storesSmall); formats: storageFormatsOf's
  const computeForm = async (cs, twelve, smallOf, formats) => {
    // (each until its WGSL is there: another pipeline of the shader made meanwhile lets it go again)
    if (twelve) { while (unplaced(cs)) if (!(await reload(cs))) return null; cs = placed(cs); }
    // (a typed buffer written through a view of small elements: dxbc2wgsl.js smallStores)
    const small = smallOf(cs);
    if (small.length) { while (!cs.smalls?.has(small.join(',')) && cs.code == null) if (!(await reload(cs))) return null; cs = storesSmall(cs, small); }
    while (formats && !cs.storage?.get(formats) && cs.code == null) if (!(await reload(cs))) return null;
    if (formats) cs = storageAs(cs, formats);
    return cs.ready() || await cs.wait() ? cs : null;
  };
  const makeCompute = async (p, formats, texels) => {
    let cs = p.cs ? await p.cs : null; if (!cs) return null;
    cs = await computeForm(cs, ofDirect3D12(p), (c) => (p.spirv || !texels ? [] : smallWritten(c.info, viewsOf(texels, 0))), formats); if (!cs) return null;
    const desc = { layout: 'auto', compute: programmable(p, named(cs), 0, 'compute', -1, texels) }, key = keyOf(desc), eleven = ofDirect3D11(p.id);
    while (!cs.ready()) if (!(await cs.wait())) return null;   // (let go again meanwhile)
    const e = byKey.get(keyFor(eleven, key)) ?? makeComputeKeyed(key, desc, cs, false, eleven);
    if (e.warm && !e.hit) { e.hit = true; pipeStats.warm.hit++; }
    return e.promise;
  };
  // a compute pipeline asked of the device, as makeKeyed asks for a draw's
  const makeComputeKeyed = (key, desc, cs, warm, eleven) => {
    const e = { promise: null, pl: undefined, warm, hit: false }; byKey.set(keyFor(eleven, key), e);
    pipeStats.made++; pipeStats.compute++;
    const own = cs.info.spirv ? null : ownLayouts.of([cs], true); kept.hold([cs]); desc.compute.module = cs.module; if (own) desc.layout = own.pipeline;
    e.promise = device.createComputePipelineAsync(desc).finally(() => kept.release([cs])).then((pl) => {
      pl.stages = [cs]; pl.visibility = [0]; pl.own = own; pl.key = key; pl.frame = -1;
      return (e.pl = pl);
    }, async (err) => {
      const over = overComputeLimits(device.limits, cs.info.workgroup, await reload(cs) ? cs.code : '');
      pipeStats.failed++; if (warm && err?.reason === 'validation') given.map.delete(key);   // (a record of before this back end: it is not tried at the next start)
      log(`gpu: compute pipeline, shader ${cs.name}: ${over ? `not run, over this device's limits: ${over}` : err.message}`); return (e.pl = null);
    });
    return e;
  };
  const raysPipes = raysPipelines({ g, shader, rootsigs, psos });
  function createPSO(at, n) {
    g.refresh(); if (!warming) warmEleven = ofDirect3D11(g.u32[at / 4]); startWarm();
    const w = g.u32, h = at / 4, id = w[h], rootId = w[h + 1], kind = w[h + 2], ne = w[h + 3];
    const d = at + 16, dv = new DataView(g.buf), r32 = (o) => dv.getUint32(d + o, true), f32 = (o) => dv.getFloat32(d + o, true);
    // (a container where the record has it, not copied: a shader met before is known by its digest, and only a new
    // one's bytes are copied, for its translation here when the image has none. The record's bytes are kept by nothing
    // after: the vertex shader's are read for its root signature at once, R_PSO)
    const blob = (o) => { const off = Number(dv.getBigUint64(d + o, true)), size = Number(dv.getBigUint64(d + o + 8, true)); return off && size ? g.bytes(at + off, size) : null; };
    const stage = (b, digest) => shaders.get(digest) ?? shader(digest, b.slice());
    // a DXIL container is translated; a console one (RDNA2 code) is not: its pipeline draws nothing
    const digestOf = shaderDigest;
    const p = { id, rootId, kind };
    if (kind === 1) { const cs = blob(8); p.cs = cs && stage(cs, p.csDigest = digestOf(cs)); if (isSpirv(cs)) { p.spirv = true; p.trailer = psoTrailer(g, at, n, d + GPU.PSO_TRAILER_COMPUTE); } psos.set(id, p); return; }
    // (a geometry shader is one module with its vertex shader: a strip for each point, triangles passed on or made, or no translation)
    const vs = blob(8), ps = blob(24), gs = isSpirv(vs) ? null : blob(72), joined = (v, g2, digest) => shaders.get(digest) ?? shader(digest, v.slice(), g2.slice());
    if (!gs && !isSpirv(vs) && blob(40) && blob(56) && vs) p.flat = drawnFlat(vs, ps);   // (a domain and a hull shader: whether it is drawn without them)
    p.strip = !!gs && primitiveOf(gs.slice()) === 1;   // (of points. Of others, translated or not: drawn as without one, or as pl.primitives says)
    if (isSpirv(vs)) { p.spirv = true; p.trailer = psoTrailer(g, at, n, d + GPU.PSO_TRAILER_GRAPHICS); }
    p.vsBytes = vs; p.vs = vs && (gs ? joined(vs, gs, p.vsDigest = `${digestOf(vs)}+${digestOf(gs)}`) : stage(vs, p.vsDigest = digestOf(vs))); p.ps = ps && stage(ps, p.psDigest = digestOf(ps));
    p.blend = { a2c: r32(120), independent: r32(124), rt: [] };
    for (let i = 0; i < 8; i++) { const o = 128 + 40 * i; p.blend.rt.push({ enable: r32(o), src: r32(o + 8), dst: r32(o + 12), op: r32(o + 16), srcA: r32(o + 20), dstA: r32(o + 24), opA: r32(o + 28), mask: dv.getUint8(d + o + 36) }); }
    p.sampleMask = r32(448);
    p.raster = { fill: r32(452), cull: r32(456), ccw: r32(460), bias: dv.getInt32(d + 464, true), biasClamp: f32(468), slope: f32(472), clip: r32(476), forced: r32(488) };
    const face = (o) => ({ fail: r32(o), depthFail: r32(o + 4), pass: r32(o + 8), func: r32(o + 12) });
    p.depth = { enable: r32(496), write: r32(500), func: r32(504), stencil: r32(508), readMask: dv.getUint8(d + 512), writeMask: dv.getUint8(d + 513), front: face(516), back: face(532) };
    p.elements = [];
    for (let i = 0; i < ne; i++) {
      const e = at + 16 + 656 + 32 * i;
      p.elements.push({ name: g.str(at + Number(dv.getBigUint64(e, true))), index: dv.getUint32(e + 8, true), format: dv.getUint32(e + 12, true), slot: dv.getUint32(e + 16, true), offset: dv.getUint32(e + 20, true), instance: dv.getUint32(e + 24, true) === 1, step: dv.getUint32(e + 28, true) });
    }
    p.topologyType = r32(572); p.numRT = r32(576); p.rtv = []; for (let i = 0; i < 8; i++) p.rtv.push(r32(580 + 4 * i));
    p.dsv = r32(612); p.samples = r32(616) || 1;
    psos.set(id, p);
  }
  // the stages of a pipeline state that have no translation, by digest ('' when they all have one)
  const missing = async (p) => {
    const out = [];
    for (const [sh, d] of [[p.cs, p.csDigest], [p.vs, p.vsDigest], [p.ps, p.psDigest]]) if (sh && !(await sh)) out.push(d);
    return out.join('+');
  };
  // What a draw's pipeline is keyed by besides its pipeline state, the pass and its index buffer: the topology, the
  // vertex buffers' strides, the depth bias, for SPIR-V the viewport's direction, and without depth clipping the
  // viewport's depths where they are not 0 to 1 (earlyTest). Taken when the draw is met (the
  // records after it go on changing st while its pipeline is made). s: st, or the state a scout keeps (execute)
  const unit = (x) => Math.max(0, Math.min(1, x)), rangeOf = (p, vp) => (p.raster.clip || !vp || (vp[4] <= 0 && vp[5] >= 1) ? '' : `:${unit(vp[4])}:${unit(vp[5])}`);   // (as setViewport is given them)
  const drawKeys = (p, s) => ({ range: rangeOf(p, s.vp), topo: s.topo, strides: p.elements.map((e) => s.vbs[e.slot]?.stride ?? 0), bias: s.bias, ysign: p.spirv && s.vp && s.vp[3] < 0 ? 1 : -1 });
  const keyIn = (p, k, colorFormats, depthFormat, samples, ibFormat, alias, texels) =>
    `${p.id}|${k.topo}|${k.strides.join(',')}|${ibFormat ?? ''}|${colorFormats.join(',')}|${depthFormat}|${samples}|${k.bias ? k.bias.join('/') : ''}${k.range}|${alias}${p.spirv ? `|${k.ysign}|${texels}` : texels ? `|${texels}` : ''}`;
  const sameStrides = (elements, vbs, strides) => { for (let k = 0; k < elements.length; k++) if ((vbs[elements[k].slot]?.stride ?? 0) !== strides[k]) return false; return true; };
  // The formats of a draw with neither a colour target nor a depth buffer, a name of its own in a pipeline's key, and what
  // its pass has in their place: WebGPU has no pass without an attachment. One byte a pixel, never written nor stored
  const BARE = ['none'], BARE_TARGETS = ['r8unorm'];
  // (whether such a draw does anything: its pixel shader, p.shaders[1], writes a buffer or a texture)
  const storesSomething = (p) => (p.stores ??= !!p.shaders[1]?.info.resources.some((r) => r.kind === 'uav' && !r.readonly));
  // (its samples: the rasterizer state's ForcedSampleCount, else the pipeline state's, 1 in Direct3D 11. WebGPU has 1 and
  // 4. Direct3D 11 runs the shader once for a pixel, whichever of its samples are covered; an Apple GPU runs one that
  // writes buffers or textures once for each sample. So a shader that must not run twice has 1: once, dxbc2wgsl.js)
  const bareSamples = (p) => {
    const n = p.raster.forced || p.samples; if (n <= 1) return 1;
    const single = p.spirv || p.shaders[1]?.info.once;
    if (single || n !== 4) once(`forced|${n}|${p.psDigest}`, `gpu: a draw without a render target asks for ${n} samples a pixel (pixel shader ${p.psDigest ?? '-'}): it has ${single ? '1, as its shader must run once a pixel' : 4}`);
    return single ? 1 : 4;
  };
  // Its textures by size and samples, the last few kept: a viewport's size, up to a multiple of 128 (so that a viewport
  // that changes a little makes no new one). The pass begins by clearing it and stores nothing, so a GPU that draws by
  // tiles moves none of it to or from memory. A large one has no memory at all where the device can (a transient
  // attachment); a small one does, as such a pass of very many triangles needs somewhere to put its tiles meanwhile
  const bareTextures = new Map(), BARE_KEPT = 8, BARE_LARGE = 1 << 24;
  const bareTexture = (w, h, n, temps) => {
    const key = `${w}|${h}|${n}`; let t = bareTextures.get(key);
    if (t) { if (bareTextures.size > 1) { bareTextures.delete(key); bareTextures.set(key, t); } return t.view; }
    if (bareTextures.size >= BARE_KEPT) { const [k, old] = bareTextures.entries().next().value; bareTextures.delete(k); temps.push(old.texture); }
    const usage = GPUTextureUsage.RENDER_ATTACHMENT | (w * h * n > BARE_LARGE ? GPUTextureUsage.TRANSIENT_ATTACHMENT ?? 0 : 0);
    const texture = device.createTexture({ label: 'no target', size: { width: w, height: h }, format: BARE_TARGETS[0], sampleCount: n, usage });
    bareTextures.set(key, t = { texture, view: texture.createView() }); return t.view;
  };
  // the pipeline renderPipeline made before for these, without waiting (undefined: not made yet; null: it failed)
  function knownPipeline(p, st, colorFormats, depthFormat, samples, ibFormat, alias = '', texels = '') {
    const ysign = p.spirv && st.vp && st.vp[3] < 0 ? 1 : -1;   // (a SPIR-V pipeline drawn with a negative-height viewport)
    // the pipeline this one's last draw had, when what its key is made of is the same (no key made)
    const m = p.lastPipeline;
    if (m && m.topo === st.topo && m.colorFormats === colorFormats && m.depthFormat === depthFormat && m.samples === samples && m.ibFormat === ibFormat && m.alias === alias && m.texels === texels && m.bias === st.bias && m.range === rangeOf(p, st.vp) && m.ysign === ysign && sameStrides(p.elements, st.vbs, m.strides)) return m.pl;
    const k = drawKeys(p, st);
    const pl = pipelineCache.get(keyIn(p, k, colorFormats, depthFormat, samples, ibFormat, alias, texels));
    if (pl) p.lastPipeline = { topo: st.topo, colorFormats, depthFormat, samples, ibFormat, alias, texels, bias: st.bias, range: k.range, ysign, strides: k.strides, pl };
    return pl;
  }
  // (the fragment stage of a pipeline without a pixel shader, drawn with a target bound: no output, no binding)
  let noOutputStage = null;
  const noOutput = () => (noOutputStage ??= { name: NO_OUTPUT, module: device.createShaderModule({ code: '@fragment fn main() {}' }), info: { resources: [] }, types: {} });
  // Pipelines by their key (pipelines.js), compute's too: made once, for a draw, ahead of the draws of a list, or from the record at
  // the start. key -> { promise, warm (from the record), hit (a draw has used it) }
  const byKey = new Map(), making = new Map();   // (making: knownPipeline's key -> the promise of a pipeline being made)
  const later = new Set();   // (the same keys: of pipelines asked for when their shaders are there, askLater)
  const used = new PipelineRecord();   // (this run's: each pipeline drawn with or dispatched, and the frames it was in)
  // a pipeline asked of the device. desc: its descriptor, each stage's module by name; stages: the shaders. Its entry
  // has the pipeline (pl) once it is made, null if it failed
  // eleven: for Direct3D 11's front end. Its pipelines and Direct3D 12's get a layout of our own where their shaders are
  // DXBC with constant buffers (layouts.js); Vulkan's keep 'auto'. The key says 'auto' for all, as the layout follows from
  // the stages: a record of earlier runs stays good. byKey keeps the two apart, for an app that draws with both
  const ownLayouts = pipelineLayouts(device); stats.layouts = ownLayouts.stats; stats.constantsLine = ownLayouts.line;
  const keyFor = (eleven, key) => (eleven ? `11${key}` : key);
  let warmEleven = false;   // (the warm-up's: whose the first pipeline state is)
  const makeKeyed = (key, desc, stages, warm, eleven) => {
    const e = { promise: null, pl: undefined, warm, hit: false };
    byKey.set(keyFor(eleven, key), e);
    desc.vertex.module = stages[0].module; if (desc.fragment) desc.fragment.module = stages[1].module;
    pipeStats.made++;
    if (!warm) for (const st of stages) if (foreMade.delete(st.digest)) pipeStats.foresight.hit++;
    const own = stages[0].info.spirv ? null : ownLayouts.of(stages); if (own) desc.layout = own.pipeline;
    kept.hold(stages);
    e.promise = device.createRenderPipelineAsync(desc).finally(() => kept.release(stages)).then((pl) => {
      pl.own = own; pl.eleven = eleven; pl.depthWrites = !!desc.depthStencil?.depthWriteEnabled; pl.entry = e;
      // (whether it is tested against a depth, and shows more than that by it: colours, a stencil, what its shaders write)
      pl.tests = !!desc.depthStencil && desc.depthStencil.depthCompare !== 'always' && (!!desc.depthStencil.stencilFront || !!desc.fragment?.targets?.some((t) => t?.writeMask) || stages.some((x) => x.info.resources.some((b) => b.kind === 'uav' && !b.readonly)));
      // (whether it reads the pass's blend constant and its stencil reference: a draw sets those it reads, drawInPass)
      pl.blendsConstant = !!desc.fragment?.targets?.some((t) => t?.blend && [t.blend.color, t.blend.alpha].some((c) => /constant/.test(`${c.srcFactor} ${c.dstFactor}`))); pl.stencils = !!desc.depthStencil?.stencilFront;
      pl.stages = stages; pl.visibility = stages.length > 1 ? [1, 5] : [1]; pl.vertexBuffers = desc.vertex.buffers.length; pl.numbers = stages[0].numbers; pl.points = stages[0].info.points ?? 0;   // (D3D12_SHADER_VISIBILITY: vertex, pixel)
      pl.steps = desc.vertex.buffers.map((b) => (!b.attributes.length ? 0 : b.stepMode === 'instance' ? 2 : 1));   // (a slot's data: none read, a vertex's, an instance's)
      // (the slot of the pass's layer, -1 for a shader that chooses none: no buffer of the app's goes there)
      pl.layerSlot = stages[0].layerAt === undefined ? -1 : desc.vertex.buffers.findIndex((b) => b.attributes.some((a) => a.shaderLocation === stages[0].layerAt)); if (pl.layerSlot >= 0) pl.steps[pl.layerSlot] = 0;
      pl.primitives = stages[0].info.primitives ?? null;   // (a geometry shader that makes triangles: slot 0 is where the draw begins, rowOf)
      pl.key = key; pl.frame = -1; pl.early = stages.some((x) => x.name.includes('|e='));   // (its pass only reads the depth)
      return (e.pl = pl);
    }, (err) => { pipeStats.failed++; if (warm && err?.reason === 'validation') given.map.delete(key); log(`gpu: pipeline (shaders ${stages.map((x) => x.name).join(' ')}): ${err.message}`); return (e.pl = null); });
    return e;
  };
  // whether no pipeline of a pipeline state depends on the views its draw has, but for the textures it reads twice
  // (aliased): a typed buffer's format, or that of a storage texture the pixel shader writes
  const texelFree = (p) => (p.texelFree ??= !p.shaders.some((x) => x && x.info.resources.some((r) => r.texel || (r.kind === 'uav' && r.format))));
  // the formats of the views bound that a pipeline is made for, as programmable() takes them (view-formats.js: asked at
  // each draw, worked out where a view is another): a SPIR-V shader's texel buffers, DXBC's typed buffers with the place
  // of the first element, and a storage texture a pixel shader writes, as storageFormatsOf() for a compute shader's
  const formatAsks = (bp, shaders) => boundFormats.all(shaders.flatMap((sh, slot) => {
    if (!sh) return [];
    const vis = bp ? 0 : [1, 5][slot];   // (the stage asking: Direct3D 11 gives each its own views)
    const written = bp || slot !== 1 || sh.info.spirv ? [] : sh.info.resources.filter((x) => x.kind === 'uav' && x.format).map((b) => ({ kind: 'uav', space: b.space, register: b.register, vis, rests: 'texture', part: (d, r) => {
      if (!r || r.dim === 0) return '';
      const f = viewFormat(r, d[2]), rw = (sh.types[`${b.group}/${b.binding}`] || '').includes('read_write');
      return words32(r, d[2]) ? `1.~${b.binding}=words` : f !== b.format && (rw ? readWritable(f) : storable(f)) ? `1.~${b.binding}=${f}` : rw && asWords(f, b.format) ? `1.~${b.binding}=${asWords(f, b.format)}` : '';
    } }));
    return written.concat(sh.info.resources.filter((x) => x.texel).map((r) => ({ kind: r.kind, space: r.space, register: r.register, vis: r.vis ?? vis, rests: sh.info.spirv || r.place !== undefined ? 'format' : 'range', part: (d) => {
      if (sh.info.spirv) return `${slot}.${r.texel}=${d[2]}`;
      // (the view the translation is made for says nothing: such a pipeline is keyed as one without typed buffers)
      const fault = typedFault(r, d[2], !!bp || slot === 1), at = r.place === undefined ? typedRange(d) : { first: 0, tail: 0 };   // (its place: the uniform's, placeSet)
      if (fault) once(`typed|${sh.digest}|${r.texel}|${d[2]}`, `gpu: shader ${sh.digest}: ${r.texel.replace('_view', '')} is a view of format ${d[2]}, ${fault}`);
      const v = typedView(d[2], at.first, at.tail); return v !== r.texelDefault ? `${slot}.${r.texel}=${v}` : '';
    } })));
  }));
  // A draw's pipeline, its descriptor worked out from the pipeline state, the draw's keys (k: drawKeys) and its
  // shaders: the entry of its key (byKey), made or being made
  // (a promise of it when a shader's WGSL must be had again first, for a form of it not made yet or a module let go)
  function keyed(p, k, colorFormats, depthFormat, samples, ibFormat, alias, texels, vs, ps, ahead) {
    // A pixel shader's bindings move up when the root signature gives the stages parameters of their own (Vulkan's
    // stages share a set's descriptors: never). Always then, not only where the vertex shader's bindings meet its: the
    // same pixel shader is then one module, whichever vertex shader it is drawn with
    const rs = rootsigs.get(p.rootId);
    const shift = !!ps && !p.spirv && !!rs?.params.some((q) => q.vis !== 0) && ps.info.resources.every(ownPlace);
    // (the formats of the storage textures the pixel shader writes, where they are not the ones declared)
    const written = ps && texels.includes('~') ? texels.split(',').filter((x) => x.startsWith('1.~')).map((x) => x.slice(3)).join(',') : '';
    const again = (waits) => Promise.all(waits).then((had) => (had.every(Boolean) ? keyed(p, k, colorFormats, depthFormat, samples, ibFormat, alias, texels, askedVs, asked, ahead) : { promise: Promise.resolve(null), pl: null })), asked = ps, askedVs = vs;
    if (ofDirect3D12(p)) { const waits = [vs, ps].filter(unplaced); if (waits.length) return again(waits.map(reload)); vs = placed(vs); if (ps) ps = placed(ps); }
    // (a typed buffer the pixel shader writes through a view of small elements)
    const small = ps && !p.spirv && texels ? smallWritten(ps.info, viewsOf(texels, 1)) : [];
    if (small.length) { if (ps.code == null && !ps.smalls?.has(small.join(','))) return again([reload(ps)]); ps = storesSmall(ps, small); }
    if (vs.info.primitives) {   // (it reads its vertices itself)
      const how = fetchOf(p, vs, k, ibFormat); if (!how) once(`fetched|${vs.digest}|${k.topo}`, `gpu: shader ${vs.digest} is not drawn from topology ${k.topo}: its geometry shader takes ${['', 'points', 'lines', 'triangles'][vs.info.primitives.vertices]}`);
      if (how && vs.code == null && !vs.fetchForms?.has(how)) return again([reload(vs)]);
      if (!how || !(vs = fetched(vs, how))) return { promise: Promise.resolve(null), pl: null };
    }
    if (takesNumber(vs, ps)) {
      const from = numberFrom(vs); if (ps.code == null && !ps.idForms?.has(from)) return again([reload(ps)]);
      ps = primitiveIdForm(ps, from);
    }
    if (numberFrom(vs) && ps?.info.notes?.includes('SV_PrimitiveID reads 0')) once(`number|${ps.digest}`, `gpu: shader ${ps.digest} reads SV_PrimitiveID as 0, not its geometry shader's: the image has an older translation of it`);
    const cmp = earlyTest(p, ps, depthFormat, samples, k);   // (its depth test before it)
    const bare = colorFormats === BARE, formats = bare ? BARE_TARGETS : colorFormats;   // (a draw without a target: beginBare)
    const kinds = otherKinds(ps, formats, depthFormat), lacks = notFed(vs, ps), read = modesFor(vs, ps);
    // (which constant buffers are read as storage buffers: once for the two shaders, kept with the vertex shader)
    let stored = null;
    if (ps && !p.spirv) { const m = vs.storedWith ??= new Map(), k2 = `${ps.name}|${shift}`; stored = m.get(k2); if (stored === undefined) m.set(k2, stored = ownLayouts.stored([vs, ps], shift)); }
    // (whether it is told the pass's layer: a vertex buffer of the pipeline's must be free for that)
    const layer = !!vs.info.layer && (!!vs.info.primitives || new Set(p.elements.map((e) => e.slot)).size < device.limits.maxVertexBuffers);
    const needs = [];
    // (the first form of a chain is made from the shader's own WGSL, each other from the one before it, which keeps its)
    if (ps && ps.code == null && (written ? !ps.storage?.has(written) || cmp : cmp || (kinds ? !ps.asKinds?.has(kinds) : lacks ? !ps.unfedForms?.has(lacks) : stored?.[1] && !ps.storedForms?.has(stored[1])))) needs.push(reload(ps));
    if (vs.code == null && (read ? !vs.readForms?.has(read) : layer && vs.layered === undefined || stored?.[0] && !(layer && vs.layered) && !vs.storedForms?.has(stored[0]))) needs.push(reload(vs));
    if (needs.length) return again(needs);
    if (ps && alias) ps = aliased(ps, alias);
    if (written) ps = storageAs(ps, written);
    if (cmp) ps = testedFirst(ps, cmp);
    if (kinds) ps = outputsAs(ps, kinds);
    if (lacks) ps = unfed(ps, lacks);
    const givenPs = ps; if (stored?.[1]) ps = storedConstants(ps, stored[1]);
    if (read) vs = givenAs(vs, read);
    const givenVs = vs;
    if (layer && layerForm(vs)) vs = layerForm(vs); else if (vs.info.layer) once(`layers|${vs.digest}`, `gpu: shader ${vs.digest} chooses the target's layer, and all it draws goes to the first: its ${layer ? 'inputs' : 'vertex buffers'} leave no place for the layer`);
    if (stored?.[0]) vs = storedConstants(vs, stored[0]);
    if (shift) ps = shifted(ps);
    // vertex buffers: the input layout matched to the shader's inputs by semantic
    const buffers = [], running = {};
    if (vs.info.primitives) buffers[0] = { arrayStride: 0, stepMode: 'instance', attributes: [0, 1].map((x) => ({ shaderLocation: x, offset: 16 * x, format: 'uint32x4' })) };   // (where the draw begins: rowOf)
    else for (let i = 0; i < p.elements.length; i++) {
      const e = p.elements[i], loc = vs.info.inputs.find((x) => x.semantic.toUpperCase() === e.name.toUpperCase() && x.index === e.index);
      if (!VERTEX_FORMATS[e.format]) once(`vertex|${e.format}`, `gpu: a vertex input of DXGI format ${e.format}, which WebGPU does not have: read as four floats`);
      const format = VERTEX_FORMATS[e.format] || 'float32x4', size = VERTEX_SIZE[format] || 4;
      // (an element that follows the one before it starts at a multiple of its component's size)
      const own = /16/.test(format) ? 2 : /8/.test(format) ? 1 : 4, off = e.offset === 0xFFFFFFFF ? Math.ceil((running[e.slot] ?? 0) / own) * own : e.offset;
      running[e.slot] = off + size;
      if (!loc) continue;
      // a layout may name an input twice (Shadow of the Tomb Raider's: a mesh with neither of two normals gets a default
      // for each); a WebGPU pipeline takes one attribute a location: the first counts
      if (buffers.some((b) => b?.attributes.some((x) => x.shaderLocation === loc.location))) continue;
      buffers[e.slot] ??= { arrayStride: k.strides[i], stepMode: e.instance || vs.info.points ? 'instance' : 'vertex', attributes: [] };
      buffers[e.slot].attributes.push({ shaderLocation: loc.location, offset: off, format: takenAs(vs, loc.location, format) });
    }
    if (vs.layerAt !== undefined) {   // (the pass's layer: the same element for every vertex and instance)
      let slot = 0; while (buffers[slot]) slot++;
      buffers[slot] = { arrayStride: 0, stepMode: 'instance', attributes: [{ shaderLocation: vs.layerAt, offset: 0, format: 'uint32x2' }] };
    }
    for (let i = 0; i < buffers.length; i++) buffers[i] ??= { arrayStride: 0, attributes: [] };
    // A target the pixel shader has no output for is not written (WebGPU wants its write mask 0), nor is any without a
    // pixel shader: the pipeline then has an empty fragment stage, as WebGPU draws a pipeline only in a pass whose
    // targets are its own (Direct3D 11 draws depth alone with a target bound)
    const outs = ps ? (ps.info.outputs && !p.spirv ? new Set(ps.info.outputs.map((o) => o.location)) : null) : new Set();
    const targets = formats.map((f, i) => {
      if (!f) return null;
      if (bare) return { format: f, writeMask: 0 };
      const b = p.blend.independent ? p.blend.rt[i] : p.blend.rt[0];
      const t = { format: f, writeMask: outs && !outs.has(i) ? 0 : b.mask & 0xF };
      if (b.enable && !f.endsWith('uint') && !f.endsWith('sint')) t.blend = { color: { srcFactor: BLEND[b.src] || 'one', dstFactor: BLEND[b.dst] || 'zero', operation: BLEND_OP[b.op] || 'add' }, alpha: { srcFactor: BLEND[b.srcA] || 'one', dstFactor: BLEND[b.dstA] || 'zero', operation: BLEND_OP[b.opA] || 'add' } };
      if (t.blend) for (const c of [t.blend.color, t.blend.alpha]) if (c.operation === 'min' || c.operation === 'max') { c.srcFactor = 'one'; c.dstFactor = 'one'; }
      // a 32-bit float target blends only with float32-blendable (the page asks for it): without, it is written as is
      if (t.blend && /32float$/.test(f) && !device.features.has('float32-blendable')) {
        delete t.blend;
        if (!warned.blend32) { warned.blend32 = true; log(`gpu: blending into ${f} on a device without float32-blendable: written without blending`); }
      }
      return t;
    });
    const topology = vs.info.points ? 'triangle-strip' : vs.info.primitives ? 'triangle-list' : TOPOLOGY[k.topo] || 'triangle-list';
    // (each stage's module by its name: the key is the descriptor as JSON, pipelines.js)
    const desc = {
      layout: 'auto',
      vertex: { ...programmable(p, named(vs), 0, 'vertex', k.ysign, texels), buffers },
      primitive: { topology, cullMode: [null, 'none', 'front', 'back'][p.raster.cull] || 'none', frontFace: p.raster.ccw ? 'ccw' : 'cw', unclippedDepth: unclipped(p.raster) },
      multisample: { count: samples, mask: p.sampleMask >>> 0, alphaToCoverageEnabled: !bare && !!p.blend.a2c && (!outs || outs.has(0)) },
    };
    if (topology.endsWith('strip') && ibFormat) desc.primitive.stripIndexFormat = ibFormat;
    if (ps) desc.fragment = { ...programmable(p, named(ps), 1, 'pixel', -1, texels), targets };
    else if (targets.some(Boolean)) desc.fragment = { module: NO_OUTPUT, entryPoint: 'main', targets };
    if (depthFormat) {
      const face = (f) => ({ compare: COMPARE[f.func] || 'always', failOp: STENCIL_OP[f.fail] || 'keep', depthFailOp: STENCIL_OP[f.depthFail] || 'keep', passOp: STENCIL_OP[f.pass] || 'keep' });
      desc.depthStencil = { format: depthFormat, depthWriteEnabled: !!(p.depth.enable && p.depth.write), depthCompare: p.depth.enable ? COMPARE[p.depth.func] || 'less' : 'always' };
      if (p.depth.stencil && depthFormat.includes('stencil')) Object.assign(desc.depthStencil, { stencilFront: face(p.depth.front), stencilBack: face(p.depth.back), stencilReadMask: p.depth.readMask, stencilWriteMask: p.depth.writeMask });
      // RSSetDepthBiasX overrides the pipeline's own bias; WebGPU's constant bias is an integer
      if (topology.startsWith('triangle')) Object.assign(desc.depthStencil, k.bias ? { depthBias: Math.round(k.bias[0]), depthBiasClamp: k.bias[1], depthBiasSlopeScale: k.bias[2] } : { depthBias: p.raster.bias, depthBiasSlopeScale: p.raster.slope, depthBiasClamp: p.raster.biasClamp });
    }
    const pk = keyOf(desc);
    const eleven = ofDirect3D11(p.id); let e = byKey.get(keyFor(eleven, pk));
    if (e) { if (e.warm && !e.hit) { e.hit = true; pipeStats.warm.hit++; } }
    else {
      const stages = ps ? [vs, ps] : desc.fragment ? [vs, noOutput()] : [vs], gone = stages.filter((x) => x.ready && !x.ready());
      if (gone.length) return again(gone.map((x) => x.wait()));   // (only for a pipeline not made yet: one that is there needs no module)
      e = makeKeyed(pk, desc, stages, false, eleven); if (ahead) pipeStats.scouted++; else pipeStats.asked++;
    }
    if (vs.layerAt !== undefined) {
      const last = (v, q) => { if (stored?.[0]) v = storedConstants(v, stored[0]); if (q && stored?.[1]) q = storedConstants(q, stored[1]); return q ? [v, shift ? shifted(q) : q] : [v]; };
      if (ps && !e.beside) { e.beside = true; besideIt(e, pk, eleven, givenVs, givenPs, last).catch((err) => log(`gpu: several layers a pass (shaders ${vs.name} ${ps.name}): ${err.message}`)); }
      if (clipDistances && depthAlone(desc)) e.strip ??= () => stripIt(e, pk, eleven, givenVs, givenPs, last);
      if (device.views) e.views ??= (n) => viewsIt(e, pk, eleven, givenVs, givenPs, last, n);
    }
    return e;
  }
  // A draw's pipeline, whose shaders are there: the pipeline when it is made (null: none can be), else a promise of it
  function renderPipeline(p, k, colorFormats, depthFormat, samples, ibFormat, alias = '', texels = '', ahead = false) {
    const key = keyIn(p, k, colorFormats, depthFormat, samples, ibFormat, alias, texels);
    const known = pipelineCache.get(key); if (known !== undefined) return known;
    let m = making.get(key); if (m) return m;
    const sh = p.shaders;
    if (!sh[0] || (p.ps && !sh[1])) { pipelineCache.set(key, null); return null; }
    const e = keyed(p, k, colorFormats, depthFormat, samples, ibFormat, alias, texels, sh[0], sh[1], ahead);
    if (!(e instanceof Promise) && e.pl !== undefined) { pipelineCache.set(key, e.pl); return e.pl; }
    m = e instanceof Promise ? e.then((x) => x.promise) : e.promise;
    m = m.then((pl) => { pipelineCache.set(key, pl); making.delete(key); return pl; });
    making.set(key, m);
    return m;
  }
  // The warm-up's compute pipelines, as warmPipeline
  const warmCompute = async (key, eleven) => {
    const desc = JSON.parse(key), [digest, v] = parseName(desc.compute.module), sh = await shaderByDigest(digest); if (!sh) return null;
    const cs = await computeForm(sh, !eleven && !sh.info.spirv, () => (v.small ? v.small.split(',') : []), v.formats); if (!cs) return null;
    if (cs.name !== desc.compute.module) { given.map.delete(key); return undefined; }   // (a name this back end would not make: no dispatch asks for it)
    while (!cs.ready()) if (!(await cs.wait())) return null;
    return byKey.has(keyFor(eleven, key)) ? true : makeComputeKeyed(key, desc, cs, true, eleven).promise;
  };
  // The warm-up: a pipeline of the record, made from its key (null: a shader of it is not in the image)
  // (true: it was there already, asked for by a draw; null: a shader of it is not in the image)
  const warmPipeline = async (key) => {
    const eleven = warmEleven; if (byKey.has(keyFor(eleven, key))) return true;
    if (key.includes('"compute":{')) return warmCompute(key, eleven);
    const stages = [];
    for (const n of stageNames(key)) {
      if (n === NO_OUTPUT) { stages.push(noOutput()); continue; }
      const [digest, v] = parseName(n); let sh = await shaderByDigest(digest); if (!sh) return null;
      const drawn = v.anywhere ? sh.placed : sh;   // (the form whose module there is, or none yet)
      if (!(v.shift ? drawn?.shifted : drawn)?.ready() && !(v.alias && drawn?.aliased?.get(v.alias)?.ready()) && !(await reload(sh))) return null;
      // (Direct3D 12's: drawn in the form that is placed, if it has one. A record from before that form has names no draw
      // asks for: such a pipeline is not made, and goes out of the record)
      if (!eleven && !sh.info.spirv) {
        while (unplaced(sh)) if (!(await reload(sh))) return null;
        if ((placed(sh) !== sh) !== !!v.anywhere) { given.map.delete(key); return undefined; }
        sh = placed(sh);
      }
      // (until it is there: another form of it made meanwhile lets its WGSL go again)
      while ((v.small || v.fetch || v.primitiveId || v.formats || v.early || v.kinds || v.lacks || v.read || v.stored || v.layered || v.views || v.strip !== undefined) && sh.code == null) if (!(await reload(sh))) return null;
      if (v.small) sh = storesSmall(sh, v.small.split(','));
      if (v.fetch) { if (!sh.info.primitives || !(sh = fetched(sh, v.fetch))) return undefined; }
      if (v.primitiveId) sh = primitiveIdForm(sh, v.primitiveId);
      if (v.alias) sh = aliased(sh, v.alias);
      if (v.formats) sh = storageAs(sh, v.formats);
      if (v.early) sh = testedFirst(sh, v.early);
      if (v.kinds) sh = outputsAs(sh, v.kinds);
      if (v.lacks) sh = unfed(sh, v.lacks);
      if (v.read) { if (!sh.modes) return undefined; sh = givenAs(sh, v.read); }
      if (typeof v.layered === 'string') {   // (of a device that has as many attachments)
        const [layers, , targets] = v.layered.split(':').map(Number); if (targets && !(layersAPass({ ...JSON.parse(key), fragment: { targets: JSON.parse(key).fragment.targets.slice(0, targets) } }, device.limits)?.layers >= layers)) { given.map.delete(key); return undefined; }
        if ((!targets && !sh.info.layer) || !(sh = severalForm(sh, v.layered))) return undefined;
      } else if (v.layered) { if (!sh.info.layer || !(sh = layerForm(sh))) return undefined; }
      if (v.views) { if (!(device.views >= v.views)) { given.map.delete(key); return undefined; } if (!sh.info.layer || !(sh = viewsForm(sh, v.views))) return undefined; }
      if (v.strip !== undefined) {
        if (sh.takes && !clipDistances) { given.map.delete(key); return undefined; }
        if ((sh.takes && !sh.info.layer) || !(sh = stripForm(sh, v.strip === '' ? null : +v.strip))) return undefined;
      }
      if (v.stored) sh = storedConstants(sh, v.stored);
      if (v.shift) sh = shifted(sh);
      if (sh.name !== n) return undefined;   // (a name this back end would not make)
      // (a record from before a typed view's place was the uniform's, placeSet: the pipeline draws ask for now)
      const now = withoutPlaces(key, stages.length ? 'fragment' : 'vertex', sh.info.resources); if (now !== key) { given.rename(key, now); return warmPipeline(now); }
      stages.push(sh);
    }
    // (a stage's module may have been let go while the other's WGSL came)
    for (let x; (x = stages.find((y) => y.ready && !y.ready()));) if (!(await x.wait())) return null;
    if (byKey.has(keyFor(eleven, key))) return true;
    return makeKeyed(key, JSON.parse(key), stages, true, eleven).promise;
  };
  // The warm-up: the pipelines of the records given (the page's, from its storage) and of the image's own
  // (shaders/pipelines.txt, a recipe's `[shaders] pipelines`), made in the background from the start, those the app met first first
  const given = new PipelineRecord();
  // (begun at the first pipeline state: an app drawn through the explicit records, Direct3D 9's, never has one)
  let read = null, warming = null;
  const readRecords = () => (read ??= (async () => {
    const shipped = await shippedRecord(fileAt, log);
    for (const t of [...await records, shipped]) given.add(PipelineRecord.parse(t));
  })());
  const startWarm = () => (warming ??= !warm ? Promise.resolve() : readRecords().then(() => given.size && warmUp(given, { make: warmPipeline, stats: pipeStats.warm, log })));
  stats.floatScan = (limit, frames, all) => { (scan ??= makeFloatScan('', { device, log })).ask(limit, frames, all); };
  stats.pipelineRecord = () => new PipelineRecord().add(given).add(used).text(); stats.saveRecord = () => saveRecord(true);
  // This run's record, with the given records' pipelines: handed to savePipelines when it has new pipelines, at most
  // every 30 s (its text, 16,384 pipelines at most, takes the page about 30 ms), every 5 s while they come fast (16 or
  // more new since it was last handed: a run that ends without closing its page keeps them), and when the page asks
  // (settled, and stats.saveRecord when it is closed)
  let savedAt = performance.now();
  const saveRecord = (now = false) => {
    if (!savePipelines || !used.changed || (!now && performance.now() - savedAt < (used.fresh >= 16 ? 5000 : 30000))) return;
    used.changed = false; used.fresh = 0; savedAt = performance.now();
    return Promise.resolve(savePipelines(new PipelineRecord().add(given).add(used).text())).catch((e) => log(`gpu: the pipelines' record was not kept: ${e.message}`));
  };
  // Foresight (pipelines.js): each pixel shader the app makes (GPU_R_SHADER_MADE) compiled once, on a guessed pipeline,
  // in the background: in the order made, FORESIGHT at a time and none while draws have 4 or more pipelines being made,
  // so that a loading screen's frames go on and a draw's own pipeline is not held behind them. Not with foresight false
  // (&foresight=0). A shader a record has a pipeline of is the warm-up's, also one it could not have at the start (the page's
  // store is empty after a change of the translator, and the image has none): lateShader, below, makes its pipelines.
  // One drawn with is passed over. A vertex shader is only counted: Metal compiles it again for other vertex buffers
  // than the guess's (docs/rendering.md)
  const FORESIGHT = 2, fore = pipeStats.foresight, foreQueue = [], foreQueued = new Set(), foreMade = new Set(), foreVertex = new Map();
  let foreBusy = 0, foreT0 = 0, foreSaid = 0, recorded = null, common = null, commonAt = -1;
  // (a recorded pipeline whose shaders the image has no translation of is made when the app has made them, LATE at a time:
  // they are translated then, and a game that makes all of its at its start has its pipelines before its level. Those
  // made before the record was read wait for it: `soon`)
  const LATE = 8, lateLine = []; let late = null, lateBusy = 0, soon = [];
  const lateNext = () => {
    while (lateBusy < LATE && lateLine.length) {
      lateBusy++;
      const { digest, bytes } = lateLine.shift();
      (async () => {
        const sh = await shader(digest, bytes), keys = late.came(digest); if (!sh) return;
        for (const key of keys) { const pl = await warmPipeline(key); if (pl && pl !== true) pipeStats.warm.late++; }
      })().catch((e) => { pipeStats.warm.failed++; once('late', `gpu: warm-up: a pipeline of shader ${digest}: ${e.message}`); }).finally(() => { lateBusy--; lateNext(); });
    }
  };
  const lateShader = (digest, bytes) => {
    if (late) { if (!late.wants(digest)) return false; lateLine.push({ digest, bytes: bytes.slice() }); lateNext(); return true; }
    if (!soon.length) readRecords().then(() => { late = new LateShaders(given); const l = soon; soon = []; for (const x of l) if (late.wants(x.digest)) lateLine.push(x); lateNext(); });
    soon.push({ digest, bytes: bytes.slice() }); return false;
  };
  const shaderMade = (at) => {
    const h = at / 4, stage = g.u32[h], flags = g.u32[h + 1], size = g.u32[h + 2];
    if (stage === 0) fore.vertex++; else if (stage === 1) fore.pixel++;
    if (!warm && (stage !== 1 || !foresight)) return;
    const bytes = g.bytes(at + 12, size), digest = shaderDigest(bytes);
    if (warm && lateShader(digest, bytes)) { if (stage === 1) fore.passed++; return; }
    if (stage !== 1 || !foresight) return;
    if (shaders.has(digest) || foreQueued.has(digest)) { fore.passed++; return; }   // (met before)
    foreQueued.add(digest);
    foreQueue.push({ digest, bytes: bytes.slice(), apart: !!(flags & GPU.SHADER_STAGES_APART) });
    readRecords(); foresee();
  };
  const guess = async ({ digest, bytes, apart }) => {
    await readRecords();
    recorded ??= new Set(Array.from(given.map.keys(), (k) => stageNames(k).map((n) => parseName(n)[0])).flat());
    if (warm && recorded.has(digest)) { fore.passed++; return; }   // (its recorded pipelines are made: lateShader)
    // (a recorded one that is not there yet is looked for as the warm-up would, no draw waiting: translated here, it would
    // be guessed for and made by the warm-up too)
    if (recorded.has(digest) && !lacking.has(digest) && (shaders.has(digest) || await shaderByDigest(digest))) { fore.passed++; return; }
    let sh = await (shaders.get(digest) ?? shader(digest, bytes));
    if (!sh || sh.compiled || sh.shifted?.compiled || sh.aliases || (sh.code == null && !(await reload(sh)))) { fore.passed++; return; }
    const io = pixelIo(sh.code);
    if (apart && sh.info.resources.every(ownPlace)) sh = shifted(sh);
    const n = given.size + used.size;   // (the common state again when the records have grown much, or had none)
    if (commonAt < 0 || (n !== commonAt && (!common || n >= 2 * commonAt))) { common = commonState(new PipelineRecord().add(given).add(used)); commonAt = n; }
    const desc = guessDescriptor(io, common), vs = vertexFor(io);
    let vm = foreVertex.get(vs); if (!vm) foreVertex.set(vs, vm = device.createShaderModule({ code: vs }));
    desc.vertex.module = vm; desc.fragment.module = sh.module;
    fore.asked++; kept.hold([sh]);
    try { await device.createRenderPipelineAsync(desc).finally(() => kept.release([sh])); fore.made++; foreMade.add(digest); }
    catch (e) { fore.failed++; if (fore.failed <= 3) log(`gpu: foresight: a pipeline for pixel shader ${digest}: ${e.message}`); }
  };
  const foresee = () => {
    while (foreBusy < FORESIGHT && foreQueue.length && making.size < 4) {
      foreBusy++; foreT0 ||= performance.now();
      guess(foreQueue.shift()).catch((e) => { fore.failed++; log(`gpu: foresight: ${e.message}`); }).finally(() => {
        foreBusy--; foresee();
        if (foreBusy || foreQueue.length) return;
        fore.ms = performance.now() - foreT0;
        if (fore.made - foreSaid >= 8) { foreSaid = fore.made; log(`gpu: foresight: ${fore.made} pixel shaders compiled ahead in ${(fore.ms / 1000).toFixed(1)} s (${fore.passed} passed over${fore.failed ? `, ${fore.failed} failed` : ''})`); }
      });
    }
  };
  // (nearest: bound where WebGPU takes no filtering one, layouts.js nearestIn. A gather reads the same four texels with
  // either. But a float texture that the shader samples through the same sampler is then read without its filter: a known
  // limit, docs/rendering.md#constants)
  const sampler = (s, nearest = false) => {
    const key = `${nearest ? s.filter & 0x80 : s.filter}|${s.u}|${s.v}|${s.w}|${s.aniso}|${s.compare}`;
    let v = samplerCache.get(key);
    if (!v) {
      // (the host's anisotropy, startBackend's `aniso`: where the app filters linearly both ways and does not compare)
      const f = nearest ? s.filter & 0x80 : s.filter, forced = aniso > 1 && (f & 0x14) === 0x14 && !(f & 0x80), an = (f & 0x55) === 0x55 || forced, lin = (b) => (b ? 'linear' : 'nearest');
      const d = { addressModeU: ADDRESS[s.u] || 'repeat', addressModeV: ADDRESS[s.v] || 'repeat', addressModeW: ADDRESS[s.w] || 'repeat',
        minFilter: lin(an || f & 0x10), magFilter: lin(an || f & 0x4), mipmapFilter: lin(an || f & 0x1) };
      const most = aniso === 1 ? 1 : Math.max(forced ? aniso : 1, (f & 0x55) === 0x55 ? s.aniso || 1 : 1);
      if (most > 1) d.maxAnisotropy = Math.min(16, most);
      if (f & 0x80) d.compare = COMPARE[s.compare] || 'less';
      v = device.createSampler(d); samplerCache.set(key, v);
    }
    return v;
  };

  // ---- one submission ----
  // Guest memory is the truth for buffers with backing (all of the console's): a segment of work uploads the
  // ranges it reads before it runs and reads back the ranges it writes before anything later runs. A segment
  // ends where a memory operation (Write/Fill/Copy/Wait...X) has to see the work before it.
  const formatLists = [];   // (formatsOf's)
  const maxTexture = device.limits.maxTextureDimension2D;   // (asked once: a call into WebGPU)
  const COLOURS = -1, DEPTHS = -2;   // (rtView's and dsView's lists among a texture's views, whose keys are its levels and layers)
  let targetSets = 0;   // (a number for each set of targets of any list: st.own)
  let worded = 0;   // (how many textures have had their texels as words: texelsOf)
  let segment = 0;   // (a number for each segment of any list: useBuffer)
  async function execute(at, n) {
    // (a view of the ring, not a copy: the ring's room is reused only once the record is handled, after execute; no
    // record keeps a view of its words past itself. The copy was 4.6 % of vkdraws' page)
    g.refresh(); const w = g.u32.subarray(at / 4, at / 4 + (n >> 2)), late = g.u32[at / 4 - 1] >= EXECUTE_LATE;   // (late: the app waits for its queries' counts and its GPU_RESOURCE_READ_LATE buffers' bytes by GPU_H_SETTLED)
    const st = { pso: null, root: [null, null], rs: [undefined, undefined], args: [[], []], rts: [], dsv: null, vp: null, sc: null, topo: 4, vbs: [], ib: null, blend: [1, 1, 1, 1], stencil: 0, bias: null, active: new Set(), bare: true, own: ++targetSets };   // (bare: no target is set; own: the number of this set of targets, r.ownAt)
    const clears = new Map(), clearAt = new Map(); // a clear's values and its view, by the key of its target
    cTop = 1; cWords.fill(0, 0, 64);
    // (uniformAt: where in uniformBuffers this segment put a root constants' block; a draw that changed none since the
    // one before reads the same, so its groups can be the same)
    let useR = null, useOff = 0, useSize = 0;   // (useBuffer's last range)
    let passRead = false;   // (whether the pass only reads its depth)
    let enc, uniforms, uniformAt, uploads, written, holding, temps, pass, passKey, passSize, passFormats, passDepth, passSamples, qs, qn, rowsMade;   // (rowsMade: how many of argRow this segment used)
    const begin = () => {
      if (cuts(stats.pieces, stats.presents)) joined.join(false);   // (an app may ask for its first counts in the middle of a frame)
      enc = times.encoder(encoderOf(device, stats.pieces, stats.presents)); uniforms = false; uploads = []; segment++; useR = null; written = new Map(); holding = new Map(); temps = [];
      pass = null; passKey = ''; passSize = null; passFormats = null; passDepth = null; passSamples = 1; qs = null; qn = 0; rowsMade = 0;
    };
    begin();
    // (one pass is open at a time: a render pass, or computePass, which the dispatches that follow each other share.
    // computePl, computeSet: the pipeline and the groups it has)
    let computePass = null, computePl = null; const computeSet = [];
    const endPass = () => { if (pass) { pass.end(); pass = null; passKey = ''; if (passUse.size) passUse.clear(); if (passTex.size) passTex.clear(); if (passTexels.length) passTexels = []; } else if (computePass) { computePass.end(); computePass = null; } };
    // what the segment reads of a buffer in guest memory (offset, bytes; undefined: all of it)
    // (the range asked last is not listed again: a draw after draw asks for the same vertex buffer's)
    // (uploads: the buffers the segment reads; r.uses: the ranges it reads of one, first and past the last byte, whole
    // words, r.useN numbers. Kept from segment to segment and written over: 10,000 bindings a frame ask, an array each
    // was the most garbage the page made)
    const useBuffer = (r, off = 0, size) => {
      if (rec) rec.push(0, r, off, size); if (!r || !r.backing || r.dim !== 0) return;
      const sz = size ?? r.size - off; if (r === useR && off === useOff && sz === useSize) return;
      useR = r; useOff = off; useSize = sz;
      if (r.usedIn !== segment) { r.usedIn = segment; r.useN = 0; uploads.push(r); }
      const a = Math.floor(off / 4) * 4, e = Math.min(Math.ceil(r.size / 4) * 4, Math.ceil((off + sz) / 4) * 4), l = r.uses, n = r.useN; if (e <= a) return;
      if (n && a >= l[n - 2] && a <= l[n - 1]) { if (e > l[n - 1]) l[n - 1] = e; return; }   // (goes on where the last one ended, or is in it)
      l[n] = a; l[n + 1] = e; r.useN = n + 2;
    };
    // A buffer the app cannot read (GPU_RESOURCE_WRITE_ONLY) is not read back: a read back waits for the GPU, and
    // Testing Chambers binds such buffers for writing in most segments of a frame. What the GPU wrote of it is held
    // (r.held, ranges): there the GPU's bytes are the truth and the backing's are old, so an upload leaves them out
    // (Asteroids copies each object's data into such a buffer on the GPU; uploaded over, no ship or rock was drawn),
    // until the app writes them again (GPU_L_BUFFER_HOME, or a memory operation at their address).
    const wrote = (r, off = 0, size) => { if (rec) rec.push(1, r, off, size); if (r) r.gpuWrites = (r.gpuWrites ?? 0) + 1; if (!r || !r.backing || r.dim !== 0) return; r.cmpAt = 0; if (r.flags & WRITE_ONLY) book.gpuWrote(r); const m = r.flags & WRITE_ONLY ? holding : written, l = m.get(r) || []; l.push([off, size ?? r.size - off]); m.set(r, l); };
    // What was uploaded of a buffer whose every write is reported stays current on the GPU (r.sentMap) until a report,
    // and is not sent again (sent.js): a Vulkan buffer in memory the app cannot map (a resource id from GPU_ID_VULKAN,
    // rt/windows-x64/vulkan.c), which changes in guest memory only by the queue's work, memory operations at its
    // address; a Direct3D 11 buffer (GPU_RESOURCE_REPORTED), reported at Unmap and UpdateSubresource. vkQuake's world
    // is copied into such buffers through guest memory once, at load, and was uploaded again in every segment that
    // drew it: 2.5 MB a frame. (Direct3D 12's resources keep the rule above: their bytes are sent each segment that
    // reads them.)
    // A Vulkan buffer the app maps, sent in large ranges: vkQuake binds a 1 MiB storage buffer whole in each draw and
    // changes a few 4 KiB pages of it a frame. A copy of what the GPU has of it (r.shadow, web/gpu/shadow.js: compared
    // there with SIMD) is compared page by page with guest memory, and only the pages that differ are sent (book.changed).
    // The copy is kept equal to the GPU's bytes: once the buffer is first sent in a large range, whatever is sent of it
    // is sent from the copy (the app's thread may store meanwhile: what the GPU gets is what the copy holds), the first
    // time all of it (the GPU may have bytes sent before in smaller ranges), and what its work writes goes into the copy
    // as it is read back. So a page whose guest bytes equal the copy's is on the GPU. A Direct3D 11 buffer the app has
    // written is compared so too (a dynamic one, bound from an offset to its end, is written a few bytes at a time).
    const upload = book.upload, compares = book.compares, stale = book.stale;
    // [off, off + n) of a buffer is the backing's again; keep: with what the GPU wrote of it read back first
    const home = async (r, off, n, keep) => {
      if (holding.has(r)) await flush();   // (the segment's writes are held, or not, before this)
      book.reported(r, off, n);
      if (!r.held?.length) return;
      const [a, e] = word4(r, off, n), parts = keep ? rangesPart(r.held, a, e, true) : [];
      if (parts.length) {
        await flush();   // the work before has written them
        const total = parts.reduce((t, [x, y]) => t + y - x, 0), ce = device.createCommandEncoder();
        const staging = device.createBuffer({ size: total, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        let to = 0; for (const [x, y] of parts) { ce.copyBufferToBuffer(r.gpu, x, staging, to, y - x); to += y - x; }
        sending.submit([ce.finish()]);
        if (await answered(mapped(staging))) {
          stats.readbacks++; const src = new Uint8Array(staging.getMappedRange()); g.refresh(); to = 0;
          for (const [x, y] of parts) { new Uint8Array(g.buf, r.backing + x, y - x).set(src.subarray(to, to + y - x)); to += y - x; }
          staging.unmap(); staging.destroy();
        }
      }
      r.held = rangesWithout(r.held, a, e);
    };
    const homeAt = async (va, n) => { const f = findVA(va); if (f && (f.r.held?.length || f.r.sentMap || holding.has(f.r))) await home(f.r, f.offset, n, 0); };
    // bytes of guest memory no resource holds (an index buffer at an app address): a buffer for this segment
    const guestBuffer = (va, size) => {
      if (rec) rec.no = true;
      const n4 = Math.max(4, Math.ceil(size / 4) * 4), b = device.createBuffer({ size: n4, usage: GPUBufferUsage.INDEX | GPUBufferUsage.VERTEX | GPUBufferUsage.UNIFORM | GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST | GPUBufferUsage.COPY_SRC });
      writeBuf(b, 0, guestBytes(va, n4)); book.count('guest', n4); temps.push(b); return { r: { gpu: b, size: n4 }, offset: 0 };
    };
    // an indirect call's arguments: read by the GPU where they are (uploaded from guest memory first, as any buffer a
    // segment reads; a compute shader's writes before it in the segment land after that upload). A first instance
    // other than 0 needs the device's indirect-first-instance, else WebGPU skips the draw: said once
    const argsBuffer = ([r, off], bytes) => {
      if (!r || r.dim !== 0 || off % 4 || off + bytes > r.size) return false;
      if (!device.features.has('indirect-first-instance') && !warned.firstInstance) { warned.firstInstance = true; log('gpu: indirect draws on a device without indirect-first-instance: one with a first instance is skipped'); }
      useBuffer(r, off, bytes); return true;
    };
    const bufferAt = (va, size) => { const f = findVA(va); if (f) { useBuffer(f.r, f.offset, size); return f; } return isGuest(va) && va ? guestBuffer(va, size) : null; };
    // A target, as rtView and dsView made it before: a level and a layer of a texture in a format, with its attachment for a
    // pass that loads it (load; nothing writes to either). They are kept with the texture's views, and go with them
    const targetKept = (r, which, d, f) => {
      const l = r.views.get(which); if (!l) { r.views.set(which, []); return null; }
      for (let k = 0; k < l.length; k++) { const t = l[k]; if (t.mip === d[4] && t.slice === d[6] && t.f === f) return t; } return null;
    };
    // a target's view: its mip and array slice (a 3D texture's: its depth slice, an attachment's depthSlice)
    const rtView = (d) => {
      if (!d) return null;   // (an empty slot among the targets: Testing Chambers binds targets 0 and 2)
      const r = res.get(d[1]); if (!r || !r.gpu.createView) return null;
      const f = viewFormat(r, d[2]), was = targetKept(r, COLOURS, d, f); if (was) return was;
      const is3 = r.dim === 3, v = view(r, { format: f, dim: is3 ? '3d' : '2d', mip: d[4], slice: is3 ? 0 : d[6] }), depthSlice = is3 ? d[6] : undefined;
      const t = { r, key: `${d[1]}/${d[4]}/${d[6]}/${f}`, v, f, mip: d[4], slice: d[6], depthSlice, load: { view: v, depthSlice, loadOp: 'load', storeOp: 'store' } };
      r.views.get(COLOURS).push(t); return t;
    };
    const dsView = (d) => {
      const r = res.get(d[1]); if (!r) return null;
      const was = targetKept(r, DEPTHS, d, r.format); if (was) return was;
      const v = view(r, { format: r.format, dim: '2d', mip: d[4], slice: d[6] }), t = { r, key: `d${d[1]}/${d[4]}/${d[6]}`, v, f: r.format, mip: d[4], slice: d[6], load: depthAttachment(v, r.format, {}) };
      r.views.get(DEPTHS).push(t); return t;
    };
    // A clear is of every slice its view has (word 7; all ones: to the last one), and each is a target of its own here:
    // how many, and the view's words for the k-th
    const slicesOf = (a) => { const r = res.get(a[1]); return r ? Math.max(1, Math.min(a[7] || 1, (r.dim === 3 ? Math.max(1, r.depth >> a[4]) : r.depth) - a[6])) : 0; };
    const sliceOf = (a, k) => { if (!k) return a; const d = a.slice(0, 8); d[6] += k; return d; };
    // (st.rts and st.dsv are new arrays at each change of targets, and resources do not change inside a segment: the
    // same arrays as the open pass's are its targets)
    let passRts = null, passDsv = null, passLayer = 0;   // (passLayer: which of its targets' layers the open pass draws into)
    let passDesc = null, passDs = null;   // (what the open pass was begun with, and its depth buffer: dsView's)
    const passUse = new Map();   // (useBuffers: what the open pass does with a buffer some draw writes: 1 reads, 2 writes, 3 both)
    const passTex = new Map(); let passTexels = [];   // (the same of the textures some draw writes, their views: cutTextures; and those whose texels it has as words: texelsIn)
    // a depth-stencil target's attachment: ClearDepthStencilView may clear the depth, the stencil or both, and the half
    // it leaves alone is loaded, in a pass with draws and in one that only clears
    const depthAttachment = (v, f, cl) => {
      const at = { view: v, depthLoadOp: cl.depth !== undefined ? 'clear' : 'load', depthClearValue: cl.depth ?? 1, depthStoreOp: 'store' };
      return f.includes('stencil') ? Object.assign(at, { stencilLoadOp: cl.stencil !== undefined ? 'clear' : 'load', stencilClearValue: cl.stencil ?? 0, stencilStoreOp: 'store' }) : at;
    };
    // (the same array for the same formats, so that a pipeline's last draw is known by it in another pass: knownPipeline)
    const formatsOf = (colors) => {
      for (const l of formatLists) { let k = l.length === colors.length ? 0 : -1; while (k >= 0 && k < l.length) k = l[k] === (colors[k]?.f ?? null) ? k + 1 : -1; if (k >= 0) return l; }
      const l = colors.map((c) => c?.f ?? null); formatLists.push(l); return l;
    };
    // (read: whether its depth is only read, for a shader that tests against it, early; null: as the open pass has it.
    // layer: of the bound views' layers, the one to draw into)
    const beginPass = (read = null, layer = 0) => {
      if (st.bare) return beginBare();
      if (pass && read !== null && read !== passRead) endPass();
      if (pass && st.rts === passRts && st.dsv === passDsv && layer === passLayer) return true;
      const colors = layer ? st.rts.map((d) => rtView(d && sliceOf(d, layer))) : st.rts.map(rtView), depth = st.dsv && st.dsv[0] ? dsView(sliceOf(st.dsv, layer)) : null;
      const key = colors.map((c) => c?.key).join(',') + '|' + (depth?.key ?? '');
      if (pass && key === passKey) { passRts = st.rts; passDsv = st.dsv; passLayer = layer; return true; }
      endPass(); passRead = !!read && !!depth; if (passRead && clears.has(depth.key)) flushClears();   // (a depth only read cannot be cleared by the pass)
      const any = colors.find(Boolean) || depth; if (!any) return false;
      pass = enc.beginRenderPass(passDesc = passOf(colors, depth)); passDs = depth; passKey = key; passRts = st.rts; passDsv = st.dsv; passLayer = layer;
      const sz = any.r; passSize = [Math.max(1, sz.width >> any.mip), Math.max(1, sz.height >> any.mip)];
      passFormats = formatsOf(colors); passDepth = depth?.f ?? null; passSamples = any.r.samples || 1;
      return true;
    };
    // The pass of draws with neither a colour target nor a depth buffer. Direct3D runs such a draw, over its viewport, for
    // what its pixel shader writes (docs/spec/shaders.md#a-draw-without-a-target). WebGPU wants an attachment: one that
    // nothing is written to (bareTexture). bare: the size and the samples the draw at hand needs (bareFor). An open pass that
    // is as large goes on: what is outside of a draw's viewport is clipped
    const bare = { w: 1, h: 1, n: 1 };
    const bareFor = (p) => {
      const vp = st.vp, most = device.limits.maxTextureDimension2D; if (!vp) return false;
      const w = Math.min(vp[0] + vp[2], st.sc ? st.sc[2] : Infinity), h = Math.min(Math.max(vp[1], vp[1] + vp[3]), st.sc ? st.sc[3] : Infinity);
      if (w > most || h > most) once('bare|large', `gpu: a draw without a render target over ${w}x${h} pixels: only ${most} each way are drawn`);
      bare.w = Math.max(1, Math.min(most, Math.ceil(w))); bare.h = Math.max(1, Math.min(most, Math.ceil(h))); bare.n = bareSamples(p); return true;
    };
    // (draw says which it is, before the pipeline is looked for: nextBare. The pass begins when the draw has its bindings, not
    // before: a first write of a buffer or a texture ends the pass at hand)
    const nextBare = () => {
      if (pass && passFormats === BARE && passSamples === bare.n && passSize[0] >= bare.w && passSize[1] >= bare.h) return;
      endPass(); passFormats = BARE; passDepth = null; passSamples = bare.n; passRead = false;
    };
    const beginBare = () => {
      nextBare(); if (pass) return true;
      const most = device.limits.maxTextureDimension2D, w = Math.min(most, Math.ceil(bare.w / 128) * 128), h = Math.min(most, Math.ceil(bare.h / 128) * 128);
      const desc = { label: 'no target', colorAttachments: [{ view: bareTexture(w, h, bare.n, temps), loadOp: 'clear', clearValue: [0, 0, 0, 0], storeOp: 'discard' }] }; if (qs) desc.occlusionQuerySet = qs;
      pass = enc.beginRenderPass(desc); stats.bare.passes++; passKey = 'none'; passRts = st.rts; passDsv = st.dsv; passLayer = 0; passSize = [w, h];
      return true;
    };
    // a pass into these targets, with the clears they wait for, which it makes
    const passOf = (colors, depth) => {
      const desc = { colorAttachments: colors.map((c) => c && (clears.has(c.key) ? { view: c.v, depthSlice: c.depthSlice, loadOp: 'clear', clearValue: clears.get(c.key), storeOp: 'store' } : c.load)) };
      if (depth) {
        const cl = clears.get(depth.key), at = desc.depthStencilAttachment = cl || passRead ? depthAttachment(depth.v, depth.f, cl || {}) : depth.load;
        if (passRead) { delete at.depthLoadOp; delete at.depthStoreOp; delete at.depthClearValue; at.depthReadOnly = true; }
      }
      if (qs) desc.occlusionQuerySet = qs;
      for (const c of colors) if (c) { clears.delete(c.key); wroteTexture(c.r, c.mip, c.slice); }
      if (depth) { clears.delete(depth.key); const byDepth = desc.depthStencilAttachment.depthLoadOp === 'clear'; if (byDepth || desc.depthStencilAttachment.stencilLoadOp === 'clear') wroteTexture(depth.r, depth.mip, depth.slice, byDepth); }
      return desc;
    };
    // The open pass, which has the first layer of its targets, goes on as a pass of n layers: what is drawn is kept, and
    // drawn into each layer when the pass ends (LayerPass)
    const drawnWith = (pl) => { if (pl.frame !== presents) { pl.frame = presents; used.use(pl.key, presents); } };   // (this run's record: the frames it was drawn in)
    const openLayers = (n) => {
      const descs = []; for (let k = 1; k < n; k++) descs.push(passOf(st.rts.map((d) => rtView(d && sliceOf(d, k))), st.dsv && st.dsv[0] ? dsView(sliceOf(st.dsv, k)) : null));
      const rts = st.rts, again = () => ({ colorAttachments: rts.map(rtView).map((c) => c && { view: c.v, depthSlice: c.depthSlice, loadOp: 'load', storeOp: 'store' }) });
      const [w, h] = passSize, d = passDs, drawn = bound.pass === pass && !!bound.pl, at = [passDesc, ...descs].map((x) => x.depthStencilAttachment);
      // (each attachment as a view of the pass's layers, a volume's of its slices: volumes.rs)
      const begun = passDesc, colors = st.rts.map(rtView), whole = (c, k, m) => view(c.r, { format: c.f, dim: '2d-array', mip: c.mip, slice: (c.depthSlice ?? c.slice) + k, slices: m });
      const all = (from, k, m) => ({ colorAttachments: from.colorAttachments.map((c, i) => c && { ...c, depthSlice: undefined, view: whole(colors[i], k, m) }), depthStencilAttachment: from.depthStencilAttachment && { ...from.depthStencilAttachment, view: whole(d, k, m) }, ...(qs ? { occlusionQuerySet: qs } : {}) }), may = device.views && layersAtOnce(n) && !colors.some((c) => c?.r.dim === 3 && (!device.volumes || c.mip || c.r.mips > 1));
      pass = new LayerPass(enc, pass, descs, layerRow(n), w * h, again, stats.layers, drawnWith, d && !passFormats.some(Boolean) ? (p) => overStrip(p.enc, temps, p, d, at, w, h, drawn) : null, may ? (p) => allAt(p, begun, descs, all, !drawn) : null);
      pass.setBlendConstant(st.blend); pass.setStencilReference(st.stencil);
    };
    const flushClears = () => {
      for (const [key, cl] of clears) {
        // a clear no draw used: an empty pass that clears it
        const at = clearAt.get(key); if (!at || !res.has(at.r.id)) continue;
        const isD = key.startsWith('d'), f = at.f, v = at.v;
        wroteTexture(at.r, at.mip, at.slice, !isD || cl.depth !== undefined);
        const d = isD ? { colorAttachments: [], depthStencilAttachment: depthAttachment(v, f, cl) }
          : { colorAttachments: [{ view: v, depthSlice: at.depthSlice, loadOp: 'clear', clearValue: cl, storeOp: 'store' }] };
        d.label = 'clear'; enc.beginRenderPass(d).end();
      }
      clears.clear();
    };
    // a clear of parts of a view (t: a slice of it, of rtView or dsView): which 1 the depth, 2 the stencil; value: a
    // colour's four, or the depth and the stencil; rects: left, top, right, bottom each, in the level's pixels
    const clearParts = (t, isD, which, value, rects) => {
      endPass(); flushClears();
      const w = Math.max(1, t.r.width >> t.mip), h = Math.max(1, t.r.height >> t.mip), stencil = isD && t.f.includes('stencil');
      if (isD && !(which & 1) && !stencil) return;
      wroteTexture(t.r, t.mip, t.slice, !isD || !!(which & 1));
      const p = enc.beginRenderPass({ label: 'clear of parts', ...(isD ? { colorAttachments: [], depthStencilAttachment: depthAttachment(t.v, t.f, {}) } : { colorAttachments: [{ view: t.v, depthSlice: t.depthSlice, loadOp: 'load', storeOp: 'store' }] }) });
      p.setPipeline(partPipeline(t.f, t.r.samples || 1, isD, isD ? which : 0, value));
      if (isD) { const z = Math.min(1, Math.max(0, value[0])); p.setViewport(0, 0, w, h, z, z); if (stencil) p.setStencilReference(value[1] & 255); }
      for (let i = 0; i + 4 <= rects.length; i += 4) {
        const x0 = Math.min(w, Math.max(0, rects[i])), y0 = Math.min(h, Math.max(0, rects[i + 1])), x1 = Math.min(w, rects[i + 2]), y1 = Math.min(h, rects[i + 3]);
        if (x1 > x0 && y1 > y0) { p.setScissorRect(x0, y0, x1 - x0, y1 - y0); p.draw(3); }
      }
      p.end();
    };
    // the root arguments of a binding found there
    const fetch = (w, bp, s = st) => {
      if (!w) return null;
      if (w.sampler) return { sampler: w.sampler };
      const a = s.args[bp][w.i];
      if (w.view) return a ? { va: a.va } : null;
      if (w.constants !== undefined) return { constants: a?.block ?? 0, num: w.constants };
      return a ? { desc: descriptor(a.handle + GPU.DESC_BYTES * w.table) } : null;
    };
    // (vis: the stage asking, as D3D12_SHADER_VISIBILITY; a parameter visible to another stage only is not its)
    // (s: the list's state, or the one a scout keeps for a draw ahead)
    const resolve = (bp, kind, space, reg, vis = 0, s = st) => { const rs = s.rs[bp]; return rs ? fetch(locate(rs, kind, space, reg, vis), bp, s) : null; };
    // A binding as a draw before had it is taken again, with what working it out did that a draw must do again (the
    // uploads and read backs it asks for, a title's texture brought up to date), when it was worked out from the same
    // root signature, the same root view or the same descriptor words (wherever the table is: a set with dynamic
    // offsets is copied at each bind), and what it found is still there (resEpoch, r.gone). vkQuake's draws mostly bind the sets the draw before bound.
    const sameSource = (m, w, bp) => {
      if (!w || w.sampler) return true;
      const a = st.args[bp][w.i];
      if (w.view) return (a ? a.va : null) === m.va;
      if (!a || !m.desc) return !a && !m.desc;
      // (g.u32 as execute's words() refreshed it, not again: the getter of the memory's buffer was 8 % of a draw. Grown
      // since, the view still holds the bytes it had, and a word past its end reads undefined: a difference, never a
      // match)
      const u = g.u32, i = g.gp(a.handle + GPU.DESC_BYTES * w.table) / 4, d = m.desc;
      return u[i] === d[0] && u[i + 1] === d[1] && u[i + 2] === d[2] && u[i + 3] === d[3] && u[i + 4] === d[4] && u[i + 5] === d[5] && u[i + 6] === d[6] && u[i + 7] === d[7];
    };
    const sourceOf = (w, bp, rr) => {
      if (!w || w.sampler) return { va: null, desc: null };
      const a = st.args[bp][w.i];
      if (w.view) return { va: a ? a.va : null, desc: null };
      return { va: null, desc: (a && rr?.desc) || null };   // (fetch's own copy, written by nothing)
    };
    // a texture's texels as words, t (texelsOf), or their size (v: 0), had by a draw or dispatch: what of it other words have is
    // brought home first, its own stay where they are
    const wordsHad = (r, t, v) => { if (r.away) for (const o of r.away) if (o !== t && meets(r, o.write, t.write)) { broughtHome(r); break; } clearedFirst(r); if (v !== 0) { if (!texelUse.includes(t)) texelUse.push(t); touch(r, v); } };
    const again = (fx) => { for (let j = 0; j < fx.length; j += 4) { const t = fx[j]; if (t === 0) useBuffer(fx[j + 1], fx[j + 2], fx[j + 3]); else if (t === 1) wrote(fx[j + 1], fx[j + 2], fx[j + 3]); else if (t === 2) syncTitleTexture(fx[j + 1]); else if (t === 3) wroteTexture(fx[j + 1]); else if (t === 4) { const r = fx[j + 1]; clearedFirst(r); if (r.words64) r.wideIn = null; if (fx[j + 2] !== 0) touch(r, fx[j + 2]); } else if (t === 6) { const r = fx[j + 1], u = fx[j + 2]; clearedFirst(r); if (!texelUse.includes(u)) texelUse.push(u); touch(r, fx[j + 3]); } else if (t === 7) wordsHad(fx[j + 1], fx[j + 2], fx[j + 3]); else if (ownLevel(fx[j + 1], fx[j + 2], 1, fx[j + 3]) >= 0) ownRead = `${fx[j + 1].format} ${fx[j + 1].width}x${fx[j + 1].height}, level ${fx[j + 2]}`; } };
    // (one remembered, done again: false when it is of a level that the draw now has as its target, and so is another thing)
    const still = (m) => {
      if (m.segment === segment && m.once && !clears.size) { if (m.r !== null && m.r.away) broughtHome(m.r); if (m.tex !== null) touch(m.tex, m.texAs); return true; }
      const n = texN; m.segment = segment; again(m.fx); if (!ownRead) return true; ownRead = false; texN = n; return false;
    };
    // Of a view of a texture (`mips` levels from `mip`; part: [its first slice, how many], null: all), the lowest level
    // that is one of the draw's targets, -1: none, or a dispatch (drawing: the draw's pipeline). Direct3D 12 allows such
    // a view when the shader does not read that level or slice; WebGPU refuses the list. (ownRead: a view of one level
    // was found to be one.) The depth of a pass that only reads it can be read
    let drawing = null, ownRead = false;
    const ownLevel = (r, mip, mips, part) => {
      let l = -1; if (!drawing) return l;
      const own = (t) => { if (t && t[1] === r.id && t[4] >= mip && t[4] < mip + mips && (!part || (t[6] < part[0] + part[1] && t[6] + (drawing.layerSlot >= 0 ? t[7] || 1 : 1) > part[0])) && (l < 0 || t[4] < l)) l = t[4]; };
      for (const t of st.rts) own(t); if (drawing.depthWrites) own(st.dsv); return l;
    };
    // The textures the last bindGroups bound of which one is a target of the draw, or is written by a draw's shader
    // (texK: which binding, texR: the texture, texV: the view: levels and layers from the first, and how: 1 read, 2
    // written, 3 both; apart: it is read through a copy, so it is no use of it in the pass; words: its texels are, texelsOf;
    // texN of them). WebGPU takes a pass, or a dispatch, as one use of each level and layer, and refuses
    // the whole list for one that is written and read (docs/spec/shaders.md#a-texture-that-is-read-and-written)
    let texN = 0, texAt = 0, texAll = false, ownDepth = false; const texK = [], texR = [], texV = [];
    const touch = (r, v) => { if (texAll || r.ownAt === st.own || r.drawStored) { texK[texN] = texAt; texR[texN] = r; texV[texN++] = v; } };
    // (a level of a volume is one thing, all its slices; so it is in Direct3D 11)
    const meets = (r, u, v) => u.mip < v.mip + v.mips && v.mip < u.mip + u.mips && (r.dim === 3 || (u.slice < v.slice + v.slices && v.slice < u.slice + u.slices));
    const isTarget = (r, v, d) => !!d && d[1] === r.id && d[4] >= v.mip && d[4] < v.mip + v.mips && (r.dim === 3 || (d[6] < v.slice + v.slices && d[6] + (d[7] || 1) > v.slice));
    // (2: the depth buffer, 1: a colour target, 0: none)
    const targetOf = (r, v) => { if (r.ownAt !== st.own) return 0; if (isTarget(r, v, st.dsv)) return 2; for (const d of st.rts) if (isTarget(r, v, d)) return 1; return 0; };
    // Direct3D 11 takes a read view away where a level or layer of it is bound to be written: it reads zeros
    // (by: the register it is written through, null: it is the draw's target)
    const taken = (x, r, v, got, k, by) => {
      gotChanged = true; got[k] = x.none ??= nullResource('srv', x.type, x.b.binding); if (x.said) return; x.said = true;
      once(`taken|${x.stg.digest}|${x.b.register}`, `gpu: shader ${x.stg.digest} reads t${x.b.register} from ${by === null ? "the draw's own target" : `the texture u${by} writes`} (${r.format} ${r.width}x${r.height}x${r.depth}, level ${v.mip}): it reads zeros`);
    };
    // Direct3D 12's rule is by the level: a dispatch makes each from the one above through a view of all. The view (the n-th)
    // then ends above the level that is written (u). false: that is its first
    const endsAbove = (x, r, n, u, got) => {
      const v = texV[n], levels = u.mip - v.mip; if (v.apart) return true;   // (a copy, of before it)
      const k = texK[n], e = viewOf.get(got[k])?.entry; if (levels <= 0 || !e) return false;
      if (levels >= e.mips) return true;   // (it ends above a target's level already)
      if (levels + 1 < e.mips) once(`above|${x.stg.digest}|${x.b.register}`, `gpu: shader ${x.stg.digest} writes level ${u.mip} of the texture it reads as t${x.b.register} (${r.format} ${r.width}x${r.height}): of its view, levels ${v.mip} to ${v.mip + e.mips - 1}, it can read those above`);
      gotChanged = true; got[k] = view(r, { format: e.format, dim: e.dim, mip: v.mip, mips: levels, slice: v.slice, slices: e.slices, aspect: e.aspect, alpha: e.alpha });
      texV[n] = (v.above ??= [])[levels] ??= { mip: v.mip, mips: levels, slice: v.slice, slices: v.slices, how: 1, words: null, apart: false };
      return true;
    };
    // false: the draw or dispatch cannot be made, and `lack` says why
    const settle = (list, got, bp, pl) => {
      for (let i = 0; i < texN; i++) {
        const r = texR[i], v = texV[i], k = texK[i], own = bp === 0 ? targetOf(r, v) : 0;
        if (own && v.how !== 1) { lack = 'a texture written that is a target of the draw'; return false; }
        // (a depth buffer that is only tested against can be read in its pass. Direct3D 12's: ownLevel)
        if (own === 2 && !pl.depthWrites) ownDepth = true;
        else if (own && ofDirect3D11(r.id)) { taken(list[k], r, v, got, k, null); texV[i] = null; }
      }
      if (texAll) for (let i = 1; i < texN; i++) for (let j = 0; j < i && texV[i]; j++) {
        const u = texV[j], v = texV[i], r = texR[i]; if (!u || texR[j] !== r || (u.how === 1 && v.how === 1) || !meets(r, u, v)) continue;
        if (u.how !== 1 && v.how !== 1) { lack = 'two written views of the same level of a texture'; return false; }
        const n = v.how === 1 ? i : j, m = v.how === 1 ? j : i;
        if (!ofDirect3D11(r.id) && endsAbove(list[texK[n]], r, n, texV[m], got)) continue;
        taken(list[texK[n]], r, texV[n], got, texK[n], list[texK[m]].b.register); texV[n] = null;
      }
      return true;
    };
    // a texture about to be read whose clear is still to be made (no draw into it came after the clear): the clear is
    // made now, or the draw reads what was there before it
    const clearedFirst = (r) => { if (clears.size) for (const key of clears.keys()) if (clearAt.get(key)?.r === r) { endPass(); flushClears(); return; } };
    const sameBindings = (was, ks, got) => { for (let j = 0; j < ks.length; j++) if (!sameThing(was[j], got[ks[j]])) return false; return true; };
    // (a block is its own slot: the segment uploads the list's blocks so far, cTop of them, when a draw has one)
    const constantsSlot = (block) => { uniforms = true; return uniformSlot(block); };
    // A pipeline's constant buffers, where its layout is our own (layouts.js; c: bindingsOf's cbs): their group, c.leaf,
    // made once for the buffers they are in, and their places in those, c.off, which the draw sets the group with: no
    // object is made for a draw whose constants are at a new place, and in BioShock Remastered that is nearly each
    // (docs/rendering.md#constants). Direct3D 11's are each in a table, Direct3D 12's there, at a root view's address or
    // root constants. false: the draw can not be made (lack: why)
    let lack = '';
    const constants = (c, layout, bp) => {
      const rs = st.rs[bp]; if (!rs) return false;
      if (c.rs !== rs) { c.at = c.list.map(({ b, vis }) => locate(rs, 'cbv', b.space, b.register, vis)); c.rs = rs; }
      if (c.epoch !== resEpoch) { c.from.fill(null); c.epoch = resEpoch; }
      const u = g.u32, args = st.args[bp]; let same = c.leaf !== null;
      for (let j = 0; j < c.list.length; j++) {
        const w = c.at[j], a = w ? args[w.i] : null; let gpu, off = 0, room;
        if (j === c.asked) { gpu = wideOnes.made(); room = gpu.size; }   // (at its zeros: an indirect dispatch says where its own are)
        else if (w && w.constants !== undefined) { const s = constantsSlot(a?.block ?? 0); gpu = s.buffer; off = s.offset; room = UNIFORM_ROOM; }
        else {
          if (!a) return false;
          let va = a.va, size = c.list[j].need;
          if (w.table !== undefined) { const i = g.gp(a.handle + GPU.DESC_BYTES * w.table) / 4; va = u[i] === GPU.D_CBV ? u64(u[i + 2], u[i + 3]) : 0; size = u[i + 4] || 65536; }
          if (!va) gpu = nullResource('cbv', '').buffer;   // (an empty slot reads zeros)
          else {
            let e = c.from[j]; if (e === null || va < e[0] || va >= e[1] || e[2].gone) e = c.from[j] = vaEntry(va);
            if (e !== null) { gpu = e[2].gpu; room = e[2].room; off = va - e[0]; useBuffer(e[2], off, size); }
            else if (isGuest(va)) gpu = guestBuffer(va, c.list[j].need).r.gpu;   // (memory that is in no resource: a buffer for this draw)
            else return false;
          }
        }
        // WebGPU wants all a shader declares inside the buffer, and the place a multiple of 256: Direct3D 11's front
        // end keeps both (a constant buffer has 64 KiB behind it, GPU_RESOURCE_CBV_TAIL) unless the app binds a buffer
        // made for something else. A draw set otherwise would lose the whole list
        if (off % 256 !== 0 || off + c.list[j].need > (room ?? gpu.size)) { lack = 'its constants run past their buffer'; return false; }
        if (c.bufs[j] !== gpu) { c.bufs[j] = gpu; c.leaf = null; same = false; }   // (no group is of them until one is found: a draw left out below leaves them so)
        c.off[j] = off;
      }
      stats.groups.asked++; stats.layouts.set++;
      if (same) stats.groups.again++;
      else {
        const n = c.bufs.length, hash = groupHash(layout, c.bufs, n);
        c.leaf = groupFound(hash, layout, c.bufs, n);
        if (c.leaf === null) {
          const entries = c.list.map((x, j) => ({ binding: x.b.binding, resource: { buffer: c.bufs[j], offset: 0, size: x.need } }));
          stats.groups.made++; stats.layouts.made++;
          c.leaf = groupKept(hash, layout, c.bufs.slice(), device.createBindGroup({ layout, entries }));
        }
      }
      c.leaf.used = groupFrame; return true;
    };
    // the view of binding b as the uniform buffer of `bytes` its shader reads (uniformCopy); null: it does not fit, and
    // the draw is skipped. The first of a shader's views is said, with its size
    const asUniform = (stg, b, bytes, r, off, size) => {
      const can = device.limits.maxUniformBufferBindingSize, fits = size <= bytes && bytes <= can, k = `uniform ${stg.digest} ${b.register} ${fits}`;
      if (!warned[k]) { warned[k] = true; log(`gpu: shader ${stg.digest} reads t${b.register} as a uniform buffer (it has too many storage buffers): a view of ${size} bytes${fits ? '' : `, more than ${Math.min(bytes, can)}: its draws are skipped`}`); }
      if (!fits) { rec = null; lack = `a view larger than the uniform buffer it is read as (t${b.register}: ${size} bytes)`; return null; }
      return uniformCopy(r, off, size, bytes, enc, stats.segments, () => { endPass(); flushClears(); }, temps);
    };
    // the same through a texture (dxbc2wgsl.js inTexture): as many rows as the view needs
    const asTexture = (stg, b, r, off, size) => {
      const rows = Math.max(1, Math.ceil(size / ROW));
      if (rows > device.limits.maxTextureDimension2D) { rec = null; lack = `a view larger than the texture it is read through (t${b.register}: ${size} bytes)`; return null; }
      once(`texture ${stg.digest} ${b.register}`, `gpu: shader ${stg.digest} reads t${b.register} through a texture (it has too many storage buffers): a view of ${size} bytes`);
      return uniformCopy(r, off, size, rows * ROW, enc, stats.segments, () => { endPass(); flushClears(); }, temps, true).view;
    };
    // A texture's texels in a buffer of words, for a dispatch whose shader takes them so (dxbc2wgsl.js texelWords): one
    // a level and range of layers, kept with the texture. The dispatch copies them there, when the texture was written
    // since (r.gen), and back
    const texelsOf = (r, mip, slice, slices) => {
      if (!r.texelBuffers) worded++; const all = r.texelBuffers ??= new Map(), key = `${mip}/${slice}/${slices}`; let t = all.get(key);
      if (!t) {
        const w = Math.max(1, r.gpu.width >> mip), h = Math.max(1, r.gpu.height >> mip), d = r.dim === 3 ? Math.max(1, r.gpu.depthOrArrayLayers >> mip) : Math.max(1, Math.min(slices || r.depth, r.depth - slice));
        const e = texelBytes(r.format), pitch = Math.ceil(w * e / 256) * 256 / e, last = pitch * h * d * e; if (last + e > device.limits.maxStorageBufferBindingSize) return null;
        const buffer = device.createBuffer({ size: last + e, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST });
        const size = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true }); new Uint32Array(size.getMappedRange()).set([w, h, d, pitch]); size.unmap();
        all.set(key, t = { r, last, gen: -1, words: { buffer }, size: { buffer: size }, texture: { texture: r.gpu, mipLevel: mip, origin: { x: 0, y: 0, z: r.dim === 3 ? 0 : slice } }, rows: { buffer, bytesPerRow: pitch * e, rowsPerImage: h }, texel: e, extent: { width: w, height: h, depthOrArrayLayers: d } });
        // (as the draw's or dispatch's uses of textures have it, touch: written, or loaded from too)
        const use = (how) => ({ mip, mips: 1, slice, slices: r.dim === 3 ? 1 : d, how, words: t, apart: false }); t.write = use(2); t.both = use(3);
        once(`texels|${r.dxgi}|${w}|${h}|${d}`, `gpu: a texture of ${r.format} (DXGI format ${r.dxgi}), ${w}x${h}${d > 1 ? `x${d}` : ''}: its texels are words of a buffer for a shader, copied there and back`);
      }
      return t;
    };
    // which binding a skipped draw lacked, and why: once a shader and register, the first of them
    let lackSaid = 0;
    const lacking = (pl, k, { b, stg }, w, rr, bp) => {
      if (lackSaid >= 60) return;
      const key = `lack|${stg.digest}|${b.kind}|${b.register}`; if (warned[key]) return; warned[key] = true; lackSaid++;
      const d = rr?.desc, r = d && b.kind !== 'cbv' ? res.get(d[1]) : null;
      log(`gpu: shader ${stg.digest} (${stg.info?.stage ?? '?'}): ${b.kind} register ${b.register} space ${b.space}: ` + (!st.rs[bp] ? 'no root signature is set' : !w ? 'the root signature has none' : !rr ? `root argument ${w.i} is not set`
        : d ? `descriptor ${[...d].map((x) => x.toString(16)).join(' ')}${b.kind === 'cbv' ? `, no buffer at that address` : r ? `, resource ${d[1]}: dim ${r.dim}, ${r.format ?? ''} ${r.width ?? ''}x${r.height ?? ''}, ${r.size ?? ''} bytes` : ', no such resource'}` : `address ${(rr.va ?? 0).toString(16)}, no buffer there`));
    };
    // (one whose shader has them as words of 64 bits, words64: nothing to copy, but it is made ready for them outside of a pass)
    const words64Of = (r) => r.words64Use ??= (() => { const t = { r, own: true, gen: 0 }, use = (how) => ({ mip: 0, mips: r.mips, slice: 0, slices: r.depth, how, words: t, apart: false }); t.write = use(2); t.both = use(3); return t; })();
    let texelUse = [];   // (what the last bindGroups took from texelsOf)
    // The texels as words, before a pass whose shaders write them. They stay there: the texture is told (wroteWords), and
    // gets them when it is next used as one (broughtHome). A frame of Unreal's has dozens of passes that write one texture so
    // one after another, its shadows' of 512 MiB too
    const texelsIn = (all) => {
      for (const t of all) {
        if (t.own) { enc.stored([t.r.gpu]); continue; }
        if (t.gen !== (t.r.gen ?? 0)) { t.texture.texture = t.r.gpu; enc.copyTextureToBuffer(t.texture, t.rows, t.extent); countCopy('texels', t.last); }
        enc.clearBuffer(t.words.buffer, t.last, t.texel);   // (what is outside the texture reads as 0)
      }
    };
    const wroteWords = (t) => {
      const r = t.r; if (t.own) { wroteTexture(r); return; }
      const was = r.gen ?? 0, gen = r.gen = r.whole = was + 1; t.gen = gen;
      for (const o of r.texelBuffers.values()) if (o.gen === was && !meets(r, o.write, t.write)) o.gen = gen;   // (another level's are as they were)
      if (!r.away) r.away = [t]; else if (!r.away.includes(t)) r.away.push(t);
    };
    broughtHome = (r) => {
      const l = r.away; r.away = null; endPass();
      for (const t of l) { t.texture.texture = r.gpu; enc.copyBufferToTexture(t.rows, t.texture, t.extent); countCopy('texels', t.last); }
    };
    // A structured or raw buffer's view for a shader of the form viewsAnywhere: its resource, first byte and bytes, and the
    // range bound for it (null: no such view). root: a root view, which has no size: to its buffer's end
    const viewOn = (rr, descKind, how) => {
      const d = rr?.desc; let r, from, bytes, root = false;
      if (d) {
        if (d[0] !== descKind || (d[3] !== 1 && d[3] !== 11)) return null;
        const e = d[6] || 4; r = res.get(d[1]); from = viewFrom(d, e); if (!r || r.dim !== 0 || from >= r.size) return null;
        bytes = Math.min(d[5] * e || r.size - from, r.size - from); useBuffer(r, from, bytes);
      } else {
        const f = rr?.va ? bufferAt(rr.va) : null; if (!f) return null;
        r = f.r; from = f.offset; bytes = (r.size ?? r.gpu.size) - from; root = true;
      }
      const at = rangeFrom(r.gpu.size, from, bytes, how === 'exact'); if (!at) return null;
      return { r, at, bind: { buffer: r.gpu, offset: at.offset, size: at.size, from, bytes, low: from, high: from + bytes, root } };
    };
    // Views of one buffer to be written, beside each other: Direct3D 12 allows it, and the ranges bound for them can
    // overlap (they start at multiples of 256), which WebGPU refuses. The smaller view is then a buffer of its own, its
    // bytes copied there before the dispatch and back after it (aside: what the last bindGroups set aside). false: it
    // cannot be done, and `lack` says why
    let aside = [];
    const setAside = (list, got, bp) => {
      const written = []; for (let k = 0; k < list.length; k++) if (list[k].writes && got[k]?.bytes) written.push(k);
      if (written.length < 2) return true;
      const who = (j, k) => `u${list[j].b.register} and u${list[k].b.register} of shader ${list[k].stg.digest}`;
      // (a root view ends where the next written view of its buffer begins: how far it goes, only the shader knows)
      for (const k of written) {
        const x = got[k]; if (!x.root) continue;
        let end = x.from + x.bytes, next = -1; for (const j of written) { const y = got[j]; if (y.buffer === x.buffer && y.from > x.from && y.from < end) { end = y.from; next = j; } }
        if (next >= 0) { const at = rangeFrom(x.buffer.size, x.from, end - x.from, list[k].anywhere === 'exact'); gotChanged = true; got[k] = { ...x, size: at.size, bytes: end - x.from, high: end }; once(`ends|${who(next, k)}`, `gpu: ${who(next, k)}: root views of one buffer: the one ends where the other begins`); }
      }
      const refused = (j, k, why) => { lack = why; once(`aside|${who(j, k)}`, `gpu: ${who(j, k)}: ${why}`); return false; };
      const meet = (x, y) => x.buffer === y.buffer && x.offset < y.offset + y.size && y.offset < x.offset + x.size;
      for (let m = 1; m < written.length; m++) for (let l = 0; l < m; l++) {
        const j = written[l], k = written[m], x = got[k], y = got[j]; if (!meet(x, y)) continue;
        // (low, high: the view's own bytes. Two that share a 4-byte word and no byte have elements smaller than that, and a
        // shader's store to those writes nothing here: the word copied back is the one that was there)
        if (x.low < y.high && y.low < x.high) return refused(j, k, 'two written views of the same bytes');
        if (bp !== 1) return refused(j, k, 'two written views side by side in one buffer, in a draw');
      }
      for (let m = 1; m < written.length; m++) for (let l = 0; l < m; l++) {
        const j = written[l], k = written[m], x = got[k], y = got[j]; if (!meet(x, y)) continue;
        const n = x.bytes < y.bytes ? k : j, v = got[n], size = 2 ** Math.ceil(Math.log2(Math.max(v.size, 4096))), all = asides[aside.length] ??= new Map();
        let own = all.get(size); if (!own) all.set(size, own = device.createBuffer({ size, usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST }));
        aside.push({ buffer: v.buffer, from: v.from, own, at: v.from - v.offset, bytes: Math.ceil(v.bytes / 4) * 4 });
        gotChanged = true; got[n] = { buffer: own, offset: 0, size: v.size };
        once(`aside|${who(j, k)}`, `gpu: ${who(j, k)} write one buffer side by side: ${v.bytes} bytes copied before the dispatch and back after it`);
      }
      return true;
    };
    // A vertex or index buffer read as a storage buffer: `size` bytes from f, bound from the multiple of 256 below, the bytes
    // between kept for the row of the draw (rems, its last: the indices'). Null, or past its buffer's end: zeros
    const rems = new Uint32Array(17); let drawIb = null;   // (drawIb: the draw's index buffer)
    const fromMultiple = (f, size, n) => {
      const all = f ? f.r.gpu.size - f.offset : 0, rem = all > 0 ? f.offset % 256 : 0; rems[n < 0 ? 16 : n] = rem;
      if (all <= 0) return { buffer: nullResource('srv', 'array').buffer, offset: 0, size: 65536 };
      return { buffer: f.r.gpu, offset: f.offset - rem, size: Math.min(Math.ceil((Math.min(size, all) + rem) / 4) * 4, f.r.gpu.size - f.offset + rem, Math.floor(device.limits.maxStorageBufferBindingSize / 4) * 4) };
    };
    // (a texture a shader writes for the first time is made again on the way, storage.js: the views found before it are
    // then of the old one, and all is looked for once more)
    let remade = false, gotChanged = false, setOff_ = false; const copiesMade = [];   // (gotChanged: a binding is not what its descriptor says, for this draw; setOff_: what it is rests on more than those; copiesMade: from, copy, of the textures read through one)
    // A pipeline's descriptors that it has had before, with all that came of them (descs.js): what each binding is (got), what it
    // has a draw do (items: as memo's), the groups (out), the copies of textures it reads through (copies: from, copy). q: a
    // place for the descriptors of a pipeline with this root signature (rs), tables: the root parameters their tables are in,
    // past: how far each is read; views: those of its root views; stale: a set that is to be worked out again
    const recall = (q, bp) => {
      const args = st.args[bp], w = descs.words(), bytes = g.u32.length * 4; let b = q.bases / 4, seed = 0;
      for (let j = 0; j < q.tables.length; j++, b += 2) {
        const a = args[q.tables[j]]; if (!a || a.handle === undefined) return null;
        const p = g.gp(a.handle); if (p + q.past[j] > bytes) return null; w[b] = p; w[b + 1] = p / 4294967296;
      }
      for (const i of q.views) { const va = args[i]?.va ?? 0; seed = mixed(mixed(seed, va | 0), va / 4294967296 | 0); }
      const id = descs.find(q.at, q.n, seed); stats.bindings.sets++; if (id < 0) return null;
      const set = id >= OLD ? setsOf[1][id - OLD] : setsOf[0][id]; for (let j = 0; j < q.views.length; j++) if (set.vas[j] !== (args[q.views[j]]?.va ?? null)) return null;
      if (set.epoch !== resEpoch || set.age !== groupAge) { q.stale = set; return null; }
      if (set.gone !== goneCount) { for (const m of set.items) if (m?.r?.gone) { q.stale = set; return null; } set.gone = goneCount; }
      for (let j = 0; j < set.copies.length; j += 2) if (set.copies[j + 1].gen !== (set.copies[j].gen ?? 0)) { q.stale = set; return null; }
      if (id >= OLD) keepSet(q, set);
      const plan = set.plan, items = set.items; texN = 0; texAll = plan.writesTextures; ownDepth = false; ownRead = false; rec = null; drawing = bp === 0 ? set.pl : null;
      // (textures that have words may have newer ones than in this segment's last draw of the set)
      if (set.worded !== worded) { set.worded = worded; set.homes = items.filter((m) => m?.r?.texelBuffers && !m.words).map((m) => m.r); } for (const r of set.homes) if (r.away) broughtHome(r);
      if (set.segment !== segment) { set.segment = segment; for (let k = 0; k < items.length; k++) { const m = items[k]; if (m === null) continue; texAt = k; if (m.once && m.segment === segment) { if (m.tex !== null) touch(m.tex, m.texAs); } else { m.segment = segment; again(m.fx); } } }
      else for (const k of set.live) { const m = items[k]; texAt = k; if (m.once) touch(m.tex, m.texAs); else again(m.fx); }
      if (bp === 0 && (ownRead || texN)) {   // (what it is depends on the draw's targets: worked out, when it is not what it was)
        gotChanged = false; const fits = !ownRead && settle(plan.list, set.got, bp, set.pl); if (gotChanged) for (let k = 0; k < items.length; k++) if (items[k] !== null) set.got[k] = items[k].resource; if (!fits || gotChanged) return null;
      }
      plan.got = set.got; plan.shared = true; stats.bindings.again += items.length; stats.bindings.found++; stats.groups.asked += set.out.length / 2; stats.groups.again += set.out.length / 2; return set;
    };
    const keepSet = (q, set) => { if (descs.full()) { descs.turn(); setsOf[1] = setsOf[0]; setsOf[0] = []; } descs.add(q.at, q.n, setsOf[0].length); setsOf[0].push(set); };
    // after all was worked out: the set, for the next time (null: this pipeline's are not to be had so)
    const placeFor = (plan, at) => {
      const { list } = plan, tables = [], past = [], of = [], views = [];
      for (let k = 0; k < list.length; k++) {
        const w = at?.[k], { b, type } = list[k]; if (b.kind === 'places' || b.kind === 'asked') continue; if (!w || w.constants !== undefined || b.pointer !== undefined || type === 'acceleration_structure') return null;
        if (w.sampler) continue; if (w.view) { if (!views.includes(w.i)) views.push(w.i); continue; }
        let t = tables.indexOf(w.i); if (t < 0) { t = tables.length; tables.push(w.i); past.push(0); } const off = GPU.DESC_BYTES * w.table; past[t] = Math.max(past[t], off + 32); of.push([t, off]);
      }
      const room = descs.room(tables.length, of); return room && { ...room, n: of.length, rs: plan.atRs, tables, past, views, stale: null };
    };
    const learn = (pl, plan, at, bp, got, items, out, n) => {
      if (setOff_ || plan.list.length === 0) return; let q = plan.spots.get(at); if (q === undefined) plan.spots.set(at, q = placeFor(plan, at)); if (q === null) return; plan.q = q;
      for (let k = 0; k < items.length; k++) if (items[k] === undefined) return;
      let set = q.stale; q.stale = null;
      if (set === null) {
        const args = st.args[bp]; let seed = 0; const w = descs.words(); let b = q.bases / 4; for (const t of q.tables) { const p = g.gp(args[t].handle); w[b] = p; w[b + 1] = p / 4294967296; b += 2; }
        for (const i of q.views) { const va = args[i]?.va ?? 0; seed = mixed(mixed(seed, va | 0), va / 4294967296 | 0); }
        const id = descs.find(q.at, q.n, seed); if (id >= 0) return;   // (there is one, for other targets, or the root views' numbers met)
        keepSet(q, set = {});
      }
      const live = []; for (let k = 0; k < items.length; k++) { const m = items[k]; if (m !== null && (!m.once || (m.tex !== null && bp === 0))) live.push(k); }
      Object.assign(set, { pl, plan, got: got.slice(), items: items.slice(), out: Object.assign(out.slice(0, n), { cbs: plan.cbs }), vas: q.views.map((i) => st.args[bp][i]?.va ?? null), copies: copiesMade.slice(), live, segment, epoch: resEpoch, age: groupAge, gone: goneCount });
    };
    const bindGroups = (pl, bp) => { for (;;) { remade = false; const l = bindOnce(pl, bp); if (!remade) return l; } };
    // a buffer that a SPIR-V shader has by its address, which is in the push constants (spirv-rays.js): what is there now
    const byAddress = ({ b, writes }, rs, bp) => {
      const w = rs ? locate(rs, 'cbv', b.space, 0, 0) : null, at = (w ? st.args[bp][w.i]?.block ?? 0 : 0) * 64 + b.pointer / 4, va = u64(cWords[at], cWords[at + 1]), f = va ? bufferAt(va) : null;
      if (!f) { lack = 'a buffer by an address where none is'; return null; }
      const past = b.words ? va % 256 : 0, from = f.offset - past;   // (the shader adds those bytes itself)
      if (from < 0 || from % 256 || past % 4) { lack = 'a buffer by an address that is not at a multiple of 256'; return null; }
      if (writes) wrote(f.r, f.offset); return { buffer: f.r.gpu, offset: from, size: Math.floor((f.r.gpu.size - from) / 4) * 4 };
    };
    const outside = () => { endPass(); flushClears(); return enc; };   // (the encoder, with no pass open)
    // n bytes at an address of the app's as words, with what the GPU wrote there (a buffer that is the GPU's only is read
    // back, which waits for all before it: Direct3D 12's instances may be there); null: none
    const wordsAt = async (va, n) => {
      const f = findVA(va), guest = (p) => { g.refresh(); return new Uint32Array(g.copy(p, n).buffer); };
      if (!f) return isGuest(va) && va ? guest(va) : null;
      const known = askedFor(f.r, f.offset, n); if (known) return known;   // (copied there from the app's bytes: copied.js)
      if (f.r.backing) { if (written.has(f.r)) await flushHome(); if (holding.has(f.r) || f.r.held?.length) await home(f.r, f.offset, n, true); return guest(f.r.backing + f.offset); }
      if (f.offset % 4 || f.offset + n > f.r.gpu.size) return null;
      const b = device.createBuffer({ size: n, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST }); useBuffer(f.r, f.offset, n); outside().copyBufferToBuffer(f.r.gpu, f.offset, b, 0, n);
      await flush(); if (!await answered(mapped(b))) return null; const l = new Uint32Array(b.getMappedRange().slice(0)); b.destroy(); return l;
    };
    const raysBy = { encoder: outside, temps: () => temps, place: bufferAt, words: wordsAt };
    const bindOnce = (pl, bp) => {
      if (texelUse.length) texelUse = [];
      if (aside.length) aside = [];
      // (got: what each binding is, out: the groups, their numbers and objects by turns: kept with the plan and written
      // over at its next draw)
      const plan = bindingsOf(pl), list = plan.list;
      const rs = st.rs[bp];
      let at = null;
      if (rs) {
        if (plan.atRs === rs) at = plan.atOf;   // (the root signature the last draw had: its locations, no lookup)
        else { const locs = plan.locs ??= new Map(); at = locs.get(rs); if (!at) { at = list.map(({ b, vis }) => locate(rs, b.kind, b.space, b.register, vis)); locs.set(rs, at); } plan.atRs = rs; plan.atOf = at; }
      }
      const memo = plan.memo ??= []; rec = null; drawing = bp === 0 ? pl : null; ownRead = false; texN = 0; texAll = plan.writesTextures; ownDepth = false;
      lack = 'a binding is missing'; if (plan.cbs && !constants(plan.cbs, plan.layouts[plan.cbs.group], bp)) return null;
      if (plan.q !== null && plan.q.rs === rs && clears.size === 0 && !probe && !scan) {
        const set = recall(plan.q, bp); if (set !== null) return set.out;
        texN = 0; ownRead = false; if (texelUse.length) texelUse = []; lack = 'a binding is missing';
      }
      const got = plan.got === null || plan.shared ? plan.got = new Array(list.length).fill(null) : plan.got, items = plan.items; plan.shared = false; gotChanged = setOff_ = false; copiesMade.length = 0;
      for (let k = 0; k < items.length; k++) items[k] = undefined;   // (not fill: a slow call for each draw in V8: 1.4 ms a frame in Metro Exodus)
      for (let k = 0; k < list.length; k++) {
        const w = at ? at[k] : null, m = memo[k]; texAt = k;
        // root constants: their values' slot (no more to work out, and nothing to keep: they change draw to draw)
        if (w && w.constants !== undefined) {
          got[k] = constantsSlot(st.args[bp][w.i]?.block ?? 0);
          stats.bindings.worked++; continue;
        }
        // (one of a table's descriptor, hk, rests on its words alone, whichever root signature has the table: descTables)
        if (m && m.epoch === resEpoch && !m.r?.gone && (m.rs === rs && m.bp === bp || m.hk >= 0 && w?.table !== undefined) && sameSource(m, w, bp) && still(m)) { got[k] = m.resource; items[k] = m; stats.bindings.again++; continue; }
        // a table's descriptor worked out before, not the last one (draws that take turns among sets, a set with
        // dynamic offsets copied at each bind): found by a hash of its words, then compared word by word
        let hk = -1;
        if (w && w.table !== undefined) {
          const a = st.args[bp][w.i];
          if (a) {
            const u = g.u32, i0 = g.gp(a.handle + GPU.DESC_BYTES * w.table) / 4;   // (as in sameSource: no refresh)
            let h = 0; for (let j = 0; j < 8; j++) h = Math.imul(h ^ u[i0 + j], 0x9E3779B1); hk = h & 0x3FFFFFFF;   // (a small integer: a faster key)
            // (first a slot of an array by the hash's low bits, no hashing of the key: then the Map)
            const t = list[k].table; if (t.epoch !== resEpoch) { t.epoch = resEpoch; if (t.all.size) { t.all.clear(); t.places.fill(null); } }
            const slot = t.places[hk & DESC_PLACES - 1], mm = slot && slot.hk === hk ? slot : t.all.get(hk);
            if (mm && mm.epoch === resEpoch && !mm.r?.gone && sameSource(mm, w, bp) && still(mm)) { if (mm !== slot) t.places[hk & DESC_PLACES - 1] = mm; got[k] = mm.resource; memo[k] = items[k] = mm; stats.bindings.again++; continue; }
          }
        }
        const { b, stg, type, isBuffer, uniform, writes, vis, descKind, dimension, filtered, alone, anywhere } = list[k], kind = b.kind;
        // (after the buffers it is about. No root signature has a place for one (locate), and nothing of it is kept: neither
        // of the ways above, which most bindings take, comes to one, so they do not ask)
        if (kind === 'places') { items[k] = null; continue; }
        if (kind === 'asked') { items[k] = null; got[k] = askedNone ??= { buffer: wideOnes.made(), offset: 0, size: 16 }; continue; }   // (a pipeline with WebGPU's own layout: no dynamic offset, so nothing is folded)
        if (kind === 'depth') {   // (the pass's own depth: early)
          const r = st.dsv && st.dsv[0] ? res.get(st.dsv[1]) : null; if (!r) return null;
          got[k] = view(r, { format: r.format, dim: '2d', mip: st.dsv[4], slice: st.dsv[6], aspect: 'depth-only' }); continue;
        }
        if (kind === 'vertices') { got[k] = fromMultiple(st.vbs[b.register] && vertexPlace(st.vbs[b.register]), st.vbs[b.register]?.size, b.nth); continue; }   // (what a geometry shader that makes triangles reads)
        if (kind === 'indices') { got[k] = fromMultiple(drawIb.at, drawIb.size, -1); continue; }
        if (b.pointer !== undefined) { if (!(got[k] = byAddress(list[k], rs, bp))) return null; continue; }
        if (type === 'acceleration_structure') { const f = fetch(w, bp), d = f?.desc; got[k] = rays.bound(f?.va ?? (d?.[0] === GPU.D_RAYS ? u64(d[2], d[3]) : 0), outside); continue; }   // (its descriptor names an address, and what is there may be built again)
        rec = []; stats.bindings.worked++;
        let rr = fetch(w, bp);
        const src = sourceOf(w, bp, rr);
        // a descriptor of another kind is no view of this one: null (a Direct3D 11 table shorter than the registers the
        // shader reads, before rt/windows/d3d11.c wrote rows up to them, ended in the sampler table)
        if (rr?.desc && rr.desc[0] && rr.desc[0] !== descKind) rr = { desc: new Uint32Array(8) };
        // (nor is a view made of no resource, or of one that is gone: Direct3D 12's descriptors keep their other words)
        else if (rr?.desc && rr.desc[0] && (kind === 'cbv' ? !rr.desc[2] && !rr.desc[3] : kind !== 'sampler' && !res.has(rr.desc[1]))) rr = { desc: new Uint32Array(8) };
        let resource = null;
        if (b.words64) {   // an rg32uint texture's texels, each one word of 64 bits
          const r = rr?.desc && rr.desc[0] ? res.get(rr.desc[1]) : null, d = rr?.desc;
          if (r && r.dim !== 0) {
            if (!r.words64) { lack = `a ${r.format} texture of ${r.width}x${r.height} with atomics of 64 bits`; rec = null; return null; }
            const t = words64Of(r), v = list[k].loads ? t.both : t.write; syncTitleTexture(r); clearedFirst(r); if (!texelUse.includes(t)) texelUse.push(t); touch(r, v); rec.push(6, r, t, v);
            resource = view(r, { format: 'r64uint', dim: dimension, mip: d[4], slice: d[6], slices: dimension === '2d-array' ? Math.min(d[7] || 1, r.depth - d[6]) : 1 });
          } else { resource = nullResource('uav', type, b.binding); rec.no ||= 1; }
        } else if (b.texels || kind === 'uavsize') {   // a texture's texels as a buffer, and its size
          const r = rr?.desc && rr.desc[0] ? res.get(rr.desc[1]) : null;
          if (r && r.dim !== 0) {
            const long = !isDepth(r.format) && blockOf(r.format) === 1 && texelBytes(r.format) === 8, t = !(b.wide ? long : wordTexel(r.format) || (long && kind === 'uavsize')) ? null : texelsOf(r, rr.desc[4], rr.desc[6], rr.desc[7]);
            if (!t) { lack = `a ${r.format} texture of ${r.width}x${r.height} with atomics`; rec = null; return null; }
            const v = kind === 'uav' ? list[k].loads ? t.both : t.write : 0; if (r.app) syncTitleTexture(r); wordsHad(r, t, v); rec.push(7, r, t, v);
            resource = kind === 'uav' ? t.words : t.size;
          } else { resource = nullResource(kind === 'uav' ? 'uav' : 'cbv', 'array', b.binding); rec.no ||= 1; }
        } else if (kind === 'srvfirst' || kind === 'uavfirst') {   // where the view of the buffer beside it starts
          const v = viewOn(rr, descKind, anywhere); resource = placeRow(v ? v.at.first : 0, v ? v.at.pad : 0);
        } else if (anywhere) {
          const v = viewOn(rr, descKind, anywhere); if (v) { resource = v.bind; if (writes) wrote(v.r, v.bind.from, v.bind.bytes); }
        } else if (kind === 'sampler') {
          // (a null sampler is Direct3D 11's default: linear, clamped)
          const s = rr?.sampler ?? (rr?.desc && !rr.desc[0] ? { filter: 0x15, u: 3, v: 3, w: 3 } : rr?.desc ? { filter: rr.desc[1], u: rr.desc[2], v: rr.desc[3], w: rr.desc[4], aniso: rr.desc[5], compare: rr.desc[6] } : { filter: 0x15, u: 1, v: 1, w: 1 });
          resource = sampler(s, list[k].nearest);
        } else if (kind === 'cbv') {
          if (rr?.constants !== undefined) {
            resource = constantsSlot(rr.constants);
          }
          else {
            const va = rr?.va ?? (rr?.desc ? u64(rr.desc[2], rr.desc[3]) : 0), size = rr?.desc ? rr.desc[4] : 65536, f = va && bufferAt(va, size || 65536);
            if (f) resource = { buffer: f.r.gpu, offset: f.offset, size: Math.min(65536, f.r.gpu.size - f.offset) };
          }
        } else if (rr?.desc && rr.desc[0] && !isBuffer && !b.inTexture) {
          const r = res.get(rr.desc[1]);
          if (r && r.dim !== 0) {
            syncTitleTexture(r); if (kind === 'srv') r.sampled = true;   // (by a shader: overStrip)
            const d = rr.desc, f = isDepth(r.format) ? r.format : viewFormat(r, d[2]);
            // (a view that does not fit what the shader declares: WebGPU would refuse the bind group, and with it every
            // command of the list. One it reads is an empty slot, which reads zeros; a draw that writes one is left out)
            const shape = viewShape(r, dimension, type.includes('multisampled'), d[4], d[6], d[7]), mips = Math.min(d[5] === 0xFFFFFFFF || !d[5] ? r.mips - d[4] : d[5], r.mips - d[4]);
            let why = shape.why;
            // (a storage texture whose view's format could not be taken)
            if (kind === 'uav' && !why && type.startsWith('texture_storage') && (!type.includes(`<${f},`) || words32(r, d[2]))) why = `a ${f} texture`;
            if (kind === 'uav' && why) { lack = `${why} written as ${type}`; rec = null; return null; }
            if (kind === 'uav' && r.unstored && type.startsWith('texture_storage')) { endPass(); flushClears(); temps.push(storages.written(r, enc)); resEpoch++; remade = true; }
            const at4 = rec.length + 2; clearedFirst(r); rec.push(4, r, 0, 0);
            // (v: the view, for touch. Layers: the shader's, and Direct3D 11's own, which may have more)
            const v = why ? 0 : { mip: d[4], mips: kind === 'uav' ? 1 : mips, slice: d[6], slices: Math.max(shape.slices, Math.min(d[7] || 1, r.depth - d[6])), how: !writes ? 1 : list[k].loads ? 3 : 2, words: null, apart: false };
            if (writes) { wroteTexture(r); rec.push(3, r, 0, 0); }
            // a depth texture read as a float one, or (r.dim 2) a float one compared against as a depth one: through a
            // copy (a pass of its own: the draw's pass ends, and begins again after it, loading)
            // (a view WebGPU's texture cannot be read through, or not with a filter: readAs)
            // (own: of a colour target of the draw no copy is made: it reads zeros, settle)
            const own = kind === 'srv' && !why && bp === 0 && !isDepth(r.format) && ofDirect3D11(r.id) && targetOf(r, v) === 1;
            const before = () => { endPass(); flushClears(); }, as = kind === 'srv' && !why && !own ? readAs(r, d[2], type, filtered, enc, before) : null;
            let copied = as || kind === 'srv' && !why && !own && (r.samples || 1) <= 1 && !type.startsWith('texture_multisampled') && isDepth(r.format) !== type.startsWith('texture_depth') && (isDepth(r.format) || r.dim === 2);
            // (a depth texture that only loads read, for their first component, is bound as it is: WebGPU takes it for floats that
            // are not filtered. Not when one of the levels is the draw's own depth: a pass that may write it cannot read it
            // too. draw() opened the pass of st.dsv before this, or goes on in it, so no other depth is the open pass's; a
            // dispatch (bp 1) has ended it. It rests on the targets, so nothing of it is kept for the next draw)
            if (copied && !as && alone && isDepth(r.format) && !(bp === 0 && st.dsv?.[0] && st.dsv[1] === r.id && st.dsv[4] >= d[4] && st.dsv[4] < d[4] + mips)) { copied = false; if (bp === 0) rec.no = true; else rec.no ||= 1; }
            const c = copied ? as ?? (isDepth(r.format) ? depthAsFloat : floatAsDepth)(r, enc, before) : r;
            if (copied) { if (as && through && through !== c) copiesMade.push(r, through, through, c); else copiesMade.push(r, c); }
            if (kind === 'srv' && !why && wrongNumbers(type, copied ? c.format : f)) why = `a texture of ${copied ? c.format : f}`;
            if (why) {
              once(`shape|${b.register}|${type}|${d[3]}|${why}`, `gpu: shader ${stg.digest} reads t${b.register} as ${type}, bound to it is ${why}: it reads zeros (${r.format} ${r.width}x${r.height}x${r.depth}, view dimension ${d[3]}, format ${d[2]}, level ${d[4]}, ${d[5]} levels, layer ${d[6]}, ${d[7]} layers)`);
              resource = nullResource(kind, type, b.binding); if (kind === 'uav') rec.no = true;
            } else if (own) {
              taken(list[k], r, v, got, k, null); resource = got[k]; rec.no = true;
            } else {
              if (!copied) { rec[at4] = v; touch(r, v); if (r.words64) r.wideIn = null; } else if (texAll) { v.apart = true; touch(r, v); }
              if (shape.widened) once(`shape|${b.register}|${type}|${d[3]}`, `gpu: shader ${stg.digest} reads t${b.register} as ${type}, the view bound to it has ${d[7]} layer${d[7] > 1 ? 's' : ''} (view dimension ${d[3]}): it reads the texture's ${shape.slices} (${r.format} ${r.width}x${r.height}x${r.depth})`);
              // (a view of several levels, one of them the draw's target: Direct3D 12's rule is by the level, so an app
              // makes each level from the one above through a view of all. WebGPU's is by the view: this one ends above
              // the target's level. It rests on the targets, so nothing of it is kept, for a dispatch neither, whose
              // descriptor a draw may have next)
              let levels = mips, of = c;
              if (kind === 'srv' && !copied && r.flags & 3 && !ofDirect3D11(r.id)) {
                const part = r.dim === 3 || !shape.slices ? null : [d[6], shape.slices], l = ownLevel(r, d[4], mips, part);
                if (mips > 1) { if (bp === 0) rec.no = true; else rec.no ||= 1; } else rec.push(5, r, d[4], part);   // (one level: found again at each draw that has the view)
                if (l === d[4] && f === r.format && !isDepth(r.format) && (r.samples || 1) <= 1 && r.dim === 2) { of = asItWas(r, l, enc, before); levels = 1; v.apart = true; rec.no = true; }
                else if (l === d[4]) ownRead = `t${b.register}, ${r.format} ${r.width}x${r.height}, level ${l}`;
                else if (l > d[4]) { levels = l - d[4]; if (l + 1 < d[4] + mips) once(`own|${stg.digest}|${b.register}`, `gpu: shader ${stg.digest} draws into level ${l} of the texture it reads as t${b.register} (${r.format} ${r.width}x${r.height}): of its view, levels ${d[4]} to ${d[4] + mips - 1}, it can read those above`); }
              }
              resource = view(of, { format: copied ? c.format : f, dim: dimension, mip: d[4], mips: kind === 'uav' ? 1 : levels, slice: d[6], slices: shape.slices, aspect: !copied && isDepth(r.format) ? 'depth-only' : 'all', alpha: kind === 'srv' && !copied && (r.dxgi === 65 || d[2] === 65) });
            }
          } else if (r) { useBuffer(r); if (writes) wrote(r); resource = { buffer: r.gpu }; }
        } else if (rr?.desc && rr.desc[0] && (rr.desc[3] === 1 || rr.desc[3] === 11)) { // a buffer's view in a table: words first element, count, stride (0: 4 bytes); 11: Direct3D 11's BufferEx (images built before d3d11.c sent it as 1)
          // (a typed view's elements, stride 0: a SPIR-V texel buffer's are texels of its format; DXBC's translations
          // read 4-byte words)
          // (one that takes the view's format: its range starts at a multiple of 256 and says where the first element is)
          const at = b.texel && !stg.info.spirv ? typedRange(rr.desc) : null;
          const r = res.get(rr.desc[1]), e = rr.desc[6] || (stg.info.spirv ? RGB32[rr.desc[2]] ?? (FORMATS[rr.desc[2]] ? texelBytes(FORMATS[rr.desc[2]]) : 4) : 4), off = at ? at.off : viewFrom(rr.desc, e), size = at ? at.size : rr.desc[5] * e;
          if (r && r.dim === 0 && (off % 256 === 0 || uniform || b.inTexture) && off < r.size) {
            useBuffer(r, off, size || undefined); if (writes) wrote(r, off, size || undefined);
            resource = { buffer: r.gpu, offset: off, size: Math.ceil(Math.min(size || r.size - off, r.size - off) / 4) * 4 }; if (at) resource.place = placeOf(at);
            if (uniform && !(resource = asUniform(stg, b, uniform, r, off, resource.size))) return null;
            if (b.inTexture && !(resource = asTexture(stg, b, r, off, resource.size))) return null;
            if (at && writes && size) { const skip = at.first - at.first % 4; resource.from = off + skip; resource.bytes = resource.size - skip; resource.low = off + at.first; resource.high = off + resource.size - at.tail; }   // (for setAside: whole words, and the view's own bytes)
          }
        } else if (rr?.va) { const f = bufferAt(rr.va); if (f) { if (writes) wrote(f.r); resource = { buffer: f.r.gpu, offset: f.offset }; if (uniform && !(resource = asUniform(stg, b, uniform, f.r, f.offset, Math.min(uniform, f.r.gpu.size - f.offset)))) return null; if (b.inTexture && !(resource = asTexture(stg, b, f.r, f.offset, f.r.gpu.size - f.offset))) return null; } }
        // a null view (a slot Direct3D 11 left empty, a null descriptor) reads zeros: a texture or buffer of zeros
        // (a null view to be written is the register's own: not kept by its descriptor's words, which others have too)
        if (!resource && kind !== 'sampler' && rr && (rr.desc ? !rr.desc[0] : !rr.va)) { resource = nullResource(kind, isBuffer ? 'array' : type, b.binding); if (kind === 'uav') rec.no ||= 1; }
        // a buffer's view where the shader reads a texture, or the other way round: what an empty slot reads
        if (resource && (kind === 'srv' || kind === 'uav') && isBuffer !== !!resource.buffer) {
          resource = nullResource(kind, isBuffer ? 'array' : type, b.binding); if (kind === 'uav') rec.no ||= 1;
        }
        if (!resource) lacking(pl, k, list[k], w, rr, bp);
        got[k] = resource;
        const fx = rec; rec = null;
        // (all that is done again is of one resource. With nothing to do again, words that name something found none of it)
        if (!fx.length && !fx.no && kind !== 'sampler' && (src.va || src.desc?.[0])) lacked = true;
        const it = { epoch: resEpoch, rs, bp, va: src.va, desc: src.desc, resource, fx, hk, r: fx.length ? fx[1] : null, segment, once: true, tex: null, texAs: null, words: false };   // (words: it has the texture's words: they are not brought home for it)
        // (once: what is done again is so for the segment, but that the draw or dispatch has the texture: no writes, no level looked for among the targets)
        for (let j = 0; j < fx.length; j += 4) { const t = fx[j]; if (t === 7) { it.once = false; it.words = true; } else if (t === 1 || t === 3 || t === 5 || t === 6 || (t === 2 && fx[j + 1].app) || (t === 4 && (it.tex !== null || fx[j + 1].words64))) it.once = false; else if (t === 4 && fx[j + 2] !== 0) { it.tex = fx[j + 1]; it.texAs = fx[j + 2]; } }
        if (fx.no === true) setOff_ = true; items[k] = it; memo[k] = fx.no || w?.constants !== undefined ? null : it;
        if (memo[k] && hk >= 0) { const t = list[k].table; if (t.epoch === resEpoch) { if (t.all.size >= DESC_PLACES) t.all.clear(); t.all.set(hk, memo[k]); t.places[hk & DESC_PLACES - 1] = memo[k]; } }
      }
      for (let p = 0; p < plan.places.length; p++) {
        const x = plan.places[p];
        let same = x.row !== null; for (let j = 0; j < x.of.length; j++) { const v = got[x.of[j]]?.place ?? 0; if (x.words[j] !== v) { x.words[j] = v; same = false; } }
        got[x.at] = same ? x.row : (x.row = placeSet(x.words));
      }
      if (texN && !settle(list, got, bp, pl)) return null;
      // (a texture read from the level and slice the draw is into: the draw is left out, or the whole list would be)
      if (ownRead) { lack = 'a texture read from the level the draw is into'; once(`own|${pl.name}`, `gpu: shaders ${list.length ? [...new Set(list.map((x) => x.stg.digest))].join(' and ') : '?'}: ${lack} (${ownRead}): not drawn`); return null; }
      // (a buffer bound to be written is not bound to be read at the same time: Direct3D 11 takes the read view away, which
      // then reads zeros, and WebGPU refuses the two together)
      if (plan.writesBuffers && !pl.stages[0].info.spirv) for (let k = 0; k < list.length; k++) {
        const buf = list[k].b.kind === 'srv' || list[k].b.kind === 'vertices' || list[k].b.kind === 'indices' ? got[k]?.buffer : null; if (!buf) continue;
        for (let j = 0; j < list.length; j++) if (list[j].writes && got[j]?.buffer === buf) {
          once(`both|${list[k].stg.digest}|${list[k].b.binding}`, `gpu: shader ${list[k].stg.digest} reads ${list[k].b.kind === 'srv' ? `t${list[k].b.register}` : `its ${list[k].b.kind}`} from the buffer u${list[j].b.register} writes: it reads zeros`);
          gotChanged = true; got[k] = nullResource('srv', 'array'); break;
        }
      }
      if (plan.writesTwo && !setAside(list, got, bp)) return null;
      // (the key: the layout's id, then each binding's number and objects; a buffer's with its offset and size)
      const out = plan.out ??= [], last = plan.last ??= []; let outN = 0;
      for (let gi = 0; gi < plan.groups.length; gi++) {
        const [i, ks] = plan.groups[gi];
        const layout = plan.layouts[i] ??= pl.getBindGroupLayout(i);
        // the group this pipeline's last draw had, when its bindings are the same objects (a buffer's: the same buffer,
        // offset and size): no key made
        const was = last[gi]?.age === groupAge ? last[gi] : undefined;
        if (was && sameBindings(was.got, ks, got)) { stats.groups.asked++; stats.groups.again++; out[outN++] = i; out[outN++] = was.bg; continue; }
        // a group whose only change from the last draw's is its root constants' slot: the groups of those other
        // bindings, by slot (no key made)
        let slotAt = -1;
        if (was) for (let j = 0; j < ks.length; j++) { const x = got[ks[j]]; if (x?.slot) { if (slotAt >= 0 || was.got[j]?.slot !== true) { slotAt = -2; break; } slotAt = j; } else if (x !== was.got[j]) { slotAt = -2; break; } }
        const bySlot = slotAt >= 0 ? (was.bySlot ??= []) : null;
        if (bySlot) {
          const bg = bySlot[got[ks[slotAt]].n];
          // (only the slot differs from the last draw's: that entry written, no object made)
          if (bg) { stats.groups.asked++; stats.groups.again++; was.got[slotAt] = got[ks[slotAt]]; was.bg = bg; out[outN++] = i; out[outN++] = bg; continue; }
        }
        for (let j = 0; j < ks.length; j++) if (!got[ks[j]]) return null;
        const hash = groupHash(layout, got, ks.length, ks);
        stats.groups.asked++;
        let leaf = groupFound(hash, layout, got, ks.length, ks);
        if (!leaf) {
          const entries = ks.map((k) => ({ binding: list[k].b.binding, resource: got[k] }));
          let made; try { made = checked.make({ layout, entries }, () => whoOf(pl, i, entries, ks, list)); } catch (e) { log(`gpu: bind group ${i}: ${e.message}`); return null; }
          stats.groups.made++;
          leaf = groupKept(hash, layout, ks.map((k) => got[k]), made);
        }
        leaf.used = groupFrame; const bg = leaf.bg;
        if (bySlot) bySlot[got[ks[slotAt]].n] = bg;
        if (was) { for (let j = 0; j < ks.length; j++) was.got[j] = got[ks[j]]; was.bg = bg; if (!bySlot) was.bySlot = undefined; } else last[gi] = { got: ks.map((k) => got[k]), bg, bySlot: undefined, age: groupAge };
        out[outN++] = i; out[outN++] = bg;
      }
      out.cbs = plan.cbs; if (!gotChanged && descs !== null) learn(pl, plan, at, bp, got, items, out, outN);
      if (probe || scan) { out.groups = []; plan.cbs?.list.forEach((x, j) => (out.groups[x.b.group] ??= new Map()).set(x.b.binding, { buffer: plan.cbs.bufs[j], offset: plan.cbs.off[j], size: x.need })); list.forEach(({ b }, k) => (out.groups[b.group] ??= new Map()).set(b.binding, got[k])); }
      return out;
    };
    // a pixel shader with more sampled textures than the stage may have: the registers bound to the same view as an
    // earlier one, as aliased() takes them ('' when it fits)
    const maxTextures = device.limits.maxSampledTexturesPerShaderStage;
    const samplersAs = (ps, s) => {
      const all = ps.samplers ??= ps.info.resources.filter((b) => b.kind === 'sampler'), most = device.limits.maxSamplersPerShaderStage; if (all.length <= most) return '';
      const first = new Map(), alias = [];
      for (const b of all) {
        const rr = resolve(0, 'sampler', b.space, b.register, 5, s), d = rr?.sampler ?? (rr?.desc?.[0] ? { filter: rr.desc[1], u: rr.desc[2], v: rr.desc[3], w: rr.desc[4], aniso: rr.desc[5], compare: rr.desc[6] } : null); if (!d) continue;
        const k = `${ps.types[`${b.group}/${b.binding}`]}|${d.filter}|${d.u}|${d.v}|${d.w}|${d.filter & 0x40 ? d.aniso : ''}|${d.compare ?? ''}|${d.minLod ?? ''}`;
        if (first.has(k)) alias.push(`s${b.binding}=s${first.get(k)}`); else first.set(k, b.binding);
      }
      if (all.length - alias.length > most && !ps.tooMany) { ps.tooMany = true; log(`gpu: shader ${ps.digest}: ${all.length - alias.length} different samplers bound, more than the stage's ${most}`); }
      return alias.join(',');
    };
    const sharedViewsOf = (ps, s = st) => {
      if (!ps) return '';
      if (!ps.aliases) return '';
      const tex = ps.sampled ??= sampledTextures(ps), others = samplersAs(ps, s); if (tex.length <= maxTextures) return others;
      const first = new Map(), alias = [];
      for (const b of tex) {
        const d = resolve(0, 'srv', b.space, b.register, 5, s)?.desc; if (!d) continue;
        // (null views of a type all read the same texture of zeros)
        const k = `${ps.types[`${b.group}/${b.binding}`]}|` + (d[0] ? `${d[1]}|${d[2]}|${d[4]}|${d[5]}|${d[6]}|${d[7]}` : 'null');
        if (first.has(k)) alias.push(`${b.register}=${first.get(k)}`); else first.set(k, b.register);
      }
      if (tex.length - alias.length > maxTextures && !ps.tooMany) { ps.tooMany = true; log(`gpu: shader ${ps.digest}: ${tex.length - alias.length} different textures bound, more than the stage's ${maxTextures}`); }
      return alias.concat(others || []).join(',');
    };
    // a compute shader's storage textures whose bound view has another format than the one declared, as storageAs()
    // takes them ('' when they all agree, or the device cannot have a storage texture of the view's format)
    const storageFormatsOf = (cs, s = st) => {
      if (!cs) return '';
      // (which texture and format each view had at the shader's last dispatch: the answer is the same then)
      const own = cs.storages ??= { list: cs.info.resources.filter((b) => b.kind === 'uav' && b.format), rs: null, at: null, was: [], epoch: -1, said: '' }, rs = s.rs[1], n = own.list.length; if (!n) return '';
      if (rs && own.rs !== rs) { own.rs = rs; own.at = own.list.map((b) => locate(rs, 'uav', b.space, b.register, 0)); own.epoch = -1; }
      if (rs) {
        const u = g.u32; let same = own.epoch === resEpoch;
        for (let j = 0; j < n; j++) {
          const w = own.at[j], a = w?.table !== undefined ? s.args[1][w.i] : null, i = a ? g.gp(a.handle + GPU.DESC_BYTES * w.table) / 4 : -1, d0 = i < 0 ? 0 : u[i], d1 = i < 0 ? 0 : u[i + 1], d2 = i < 0 ? 0 : u[i + 2];
          if (own.was[3 * j] !== d0 || own.was[3 * j + 1] !== d1 || own.was[3 * j + 2] !== d2) { same = false; own.was[3 * j] = d0; own.was[3 * j + 1] = d1; own.was[3 * j + 2] = d2; }
        }
        if (same) return own.said; own.epoch = resEpoch;
      }
      const out = [];
      for (const b of own.list) {
        const d = resolve(1, 'uav', b.space, b.register, 0, s)?.desc; if (!d || d[0] !== GPU.D_UAV) continue;
        const r = res.get(d[1]); if (!r || r.dim === 0) continue;
        const f = viewFormat(r, d[2]), rw = (cs.types[`${b.group}/${b.binding}`] || '').includes('read_write');
        // (32-bit elements of a texture of another format of 4 bytes, Direct3D 11's R32_UINT view of an R16G16_TYPELESS
        // one: the bits, stored as words)
        if (words32(r, d[2])) out.push(`${b.binding}=words`);
        else if (f !== b.format && (rw ? readWritable(f) : storable(f))) out.push(`${b.binding}=${f}`);
        else if (rw && asWords(f, b.format)) out.push(`${b.binding}=${asWords(f, b.format)}`);
      }
      return own.said = out.join(',');
    };
    // (s: the list's state, or the one a scout keeps for a draw ahead)
    const texelFormatsOf = (bp, shaders, s = st) => boundFormats.of(shaders.asks ??= formatAsks(bp, shaders), s.rs[bp], s.args[bp]);
    // (indirect: [buffer resource, offset]: the arguments are the GPU's, at that offset; args is then unused)
    // What the pass has set (WebGPU keeps it for the pass): a draw sets only what differs from it. vkQuake's frame is
    // about 110 draws, and each set its pipeline, groups, vertex buffers, viewport and scissor again.
    let bound = { pass: null }; const setOff = new Uint32Array(64);   // (setOff: drawWith's)
    const boundOf = () => (bound.pass === pass ? bound : (bound = { pass, pl: null, bg: [], vb: [], ib: null, ibFormat: '', ibOff: 0, ibSize: 0, vp: null, sc: null, blend: null, stencil: null }));
    const same = (a, b) => { if (!a || a.length !== b.length) return false; for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false; return true; };
    const passState = stats.passState ??= { set: 0, kept: 0 };
    const kept = (did) => { if (did) passState.set++; else passState.kept++; return did; };
    const setVertex = (bd, s, buf, off, size) => { const v = bd.vb[s]; if (kept(!(v && v[0] === buf && v[1] === off && v[2] === size))) { pass.setVertexBuffer(s, buf, off, size); if (v) { v[0] = buf; v[1] = off; v[2] = size; } else bd.vb[s] = [buf, off, size]; } };
    // A draw with neither a colour target nor a depth buffer whose pixel shader writes nothing and that no query counts
    // does nothing: it is left out. So is one whose targets are none the back end has. Each pair of shaders is said once,
    // with which of these it is
    const untargeted = (p) => {
      const bound = st.rts.filter((d) => d && d[0]).length + (st.dsv && st.dsv[0] ? 1 : 0), counted = st.active.size > 0, k = `untargeted|${p.vsDigest}|${p.psDigest}|${bound}|${counted}`;
      if (!said.has(k)) {
        said.add(k);
        Promise.resolve(p.ps).then((ps) => log(`gpu: a draw without a render target is left out: shaders ${p.vsDigest ?? '-'} ${p.psDigest ?? '-'}; ${bound ? `${bound} bound that the back end does not have` : 'none bound'}; its pixel shader writes ${!p.ps ? 'nothing (there is none)' : !ps ? 'what is not known (no translation)' : ps.info.resources.filter((r) => r.kind === 'uav').map((r) => `u${r.register}`).join(' ') || 'nothing else'}; ${counted ? 'a query counts it' : 'no query counts it'}`), () => {});
      }
      return skip('no render target');
    };
    // Direct3D 11's viewports are up to 32,767 each way, WebGPU's as large as the device's textures, and from twice that
    // left of the target or above it to twice that right or below. It refuses the whole list for one outside of these
    // (vpSeen: the viewport looked at last, a new array at each change)
    let vpSeen = null, vpFits = true;
    const viewportFits = (vp) => {
      if (!vp) return true;
      const most = maxTexture, w = Math.max(0, vp[2]), h = Math.abs(vp[3]), x = vp[0], y = Math.min(vp[1], vp[1] + vp[3]);
      if (w <= most && x >= -2 * most && x + w <= 2 * most - 1 && h <= most && y >= -2 * most && y + h <= 2 * most - 1) return true;
      once('viewport', `gpu: a viewport of ${vp[2]}x${h} at (${vp[0]}, ${y}): WebGPU has ${most} each way here, so what is drawn with it is left out`); return false;
    };
    // A draw returns nothing when it is done, or a promise when it had to wait (the first draws of a pipeline: its
    // shaders and the pipeline are made). A frame of thousands of draws spent much of the page's time in the awaits.
    const draw = (indexed, args, ibOverride, indirect) => {
      // (inside an occlusion query it counts as one sample seen, as a draw whose pipeline is not made: notReady)
      if (st.asked === PATCHES_OF_3) { st.topo = psos.get(st.pso)?.flat ? 4 : PATCHES_OF_3; if (st.topo === 4) once('flat', 'gpu: patches of 3 points are drawn as triangles, without their hull and domain shaders: WebGPU has no tessellation'); }
      if (isPatches(st.topo)) { if (st.active.size) counts.draw(-1, st.active); return skip('patches: WebGPU has no tessellation'); }
      const p = psos.get(st.pso); if (!p || p.kind !== 0) return skip('no graphics pipeline state');
      if (p.strip && (st.topo !== 1 || indexed || indirect || p.elements.some((e) => e.instance))) { if (st.active.size) counts.draw(-1, st.active); return skip('a geometry shader, not drawn from a plain list of points'); }
      if (indirect && !argsBuffer(indirect, indexed ? 20 : 16)) return skip('an indirect draw without its buffer');
      if (st.vp !== vpSeen) { vpSeen = st.vp; vpFits = viewportFits(st.vp); }
      if (!vpFits) { if (st.active.size) counts.draw(-1, st.active); return skip('a viewport larger than WebGPU has'); }
      if (st.active.size && !qs) { endPass(); qs = device.createQuerySet({ type: 'occlusion', count: 4096 }); temps.push(qs); } // passes need it from their start
      if (st.bare) {   // (no target: drawn for what its pixel shader writes, or for a query)
        if (!p.shaders) return bareWaiting(p, indexed, args, ibOverride, indirect);
        if (!storesSomething(p) && !st.active.size) return untargeted(p);
        if (!bareFor(p)) return skip('no viewport');
        nextBare();
      } else if (!beginPass()) return untargeted(p);
      let ib = null;
      if (indexed) {
        ib = ibOverride ?? st.ib;
        if (ib && ib === st.ib) {   // (its place is found once, as a vertex buffer's in drawWith)
          if (ib.at && ib.epoch === resEpoch) useBuffer(ib.at.r, ib.at.offset, ib.size); else { ib.at = bufferAt(ib.va, ib.size); ib.epoch = ib.at && vaEntry(ib.va) ? resEpoch : -1; }
        }
        if (!ib?.at) return skip('no index buffer');
      }
      const sh = p.shaders;   // (the stages' shaders, once they are made)
      if (sh) {
        const pl = knownPipeline(p, st, passFormats, passDepth, passSamples, ib?.format, sharedViewsOf(sh[1]), texelFree(p) ? '' : texelFormatsOf(0, sh));
        if (pl) return drawWith(p, pl, indexed, args, ib, indirect);
      }
      return drawWaiting(p, indexed, args, ib, indirect);
    };
    // A draw whose pipeline is not made: it is asked for, and so are the pipelines the rest of the list needs (scout);
    // then the ring waits for it, or, past the frame's time for waiting (&pipelines=), the draw is skipped
    // (inside an occlusion query it counts as one sample seen: a query of 0 tells the game that the thing is hidden,
    // and the game itself would leave it out of the frames after)
    const notReady = () => { pipeStats.skipped++; if (st.active.size) { pipeStats.skippedSeen++; counts.draw(-1, st.active); } return skip('its pipeline not made yet'); };
    // (false: its shaders did not come within the frame's time)
    const shadersCome = async (p, from) => {
      const ready = Promise.all([p.vs, p.ps]).then(([vs, ps]) => (p.shaders ??= [vs, ps ?? null]));
      scout(from);
      return budget.waits() && !!(await budget.wait(ready, 'shaders'));
    };
    // (a draw without a target: whether it is made is known by its shaders)
    const bareWaiting = async (p, indexed, args, ibOverride, indirect) => ((await shadersCome(p, cursor)) ? draw(indexed, args, ibOverride, indirect) : notReady());
    const drawWaiting = async (p, indexed, args, ib, indirect) => {
      const k = drawKeys(p, st), from = cursor;
      if (!p.shaders && !(await shadersCome(p, from))) return notReady();
      const sh = p.shaders;
      let pl = renderPipeline(p, k, passFormats, passDepth, passSamples, ib?.format, sharedViewsOf(sh[1]), texelFree(p) ? '' : texelFormatsOf(0, sh));
      if (pl instanceof Promise) {
        scout(from);
        if (!budget.waits() || !(await budget.wait(pl))) return notReady();
        pl = await pl;
      }
      if (!pl) return skip('no pipeline', await missing(p));
      return drawWith(p, pl, indexed, args, ib, indirect);
    };
    // The scout: the pipelines the rest of the list's draws will need, asked for at once when a draw meets one not
    // made, so that the ring waits about as long as the slowest of them takes rather than the sum (docs/rendering.md
    // #pipelines). From word `from` on, with a copy of the state a pipeline's key is made of, the root arguments with it:
    // a pipeline may depend on the views its draw has (sharedViewsOf, texelFormatsOf). One whose shaders are not there
    // yet is asked for when they are; if the list is done by then its views may be gone, and it is asked for only where
    // it depends on none. Where the frame has no time to wait (&pipelines=), that is all there is to keep, once a key:
    // the next frames ask for the same.
    // The dispatches after it too, whose pipelines depend on the views bound at the compute bind point (computeAhead): a
    // dispatch works its own out from its own state, so a view the app changes meanwhile costs a pipeline, never a result
    const askAhead = (p, s, k, to, ibf) => { if (p.shaders[0] && (!p.ps || p.shaders[1])) renderPipeline(p, k, to[0], to[1], to[2], ibf, sharedViewsOf(p.shaders[1], s), texelFree(p) ? '' : texelFormatsOf(0, p.shaders, s), true); };
    const viewless = (p) => texelFree(p) && !(p.shaders[1] && p.shaders[1].aliases);
    const askLater = (p, s, k, to, ibf) => {
      const views = budget.waits() ? { rs: s.rs.slice(), args: [s.args[0].slice(), []] } : null, key = views ? null : keyIn(p, k, to[0], to[1], to[2], ibf, '', '');
      if (key !== null) { if (later.has(key)) return; later.add(key); }
      (p.there ??= Promise.all([p.vs, p.ps]).then(([vs, ps]) => { p.shaders ??= [vs, ps ?? null]; }, () => {})).then(() => {
        later.delete(key); if (!p.shaders) return;
        if (views && !done) askAhead(p, views, k, to, ibf); else if (viewless(p)) renderPipeline(p, k, to[0], to[1], to[2], ibf, '', '', true);
      });
    };
    // (a compute pipeline state's shader, once it is there: p.shaders)
    const computeThere = (p) => (p.there ??= Promise.resolve(p.cs).then((cs) => { p.shaders = [cs ?? null]; }));
    const computeAhead = (p, s) => {
      // (one that fails is its dispatch's to say)
      if (p.shaders) { const pl = p.shaders[0] && computePipeline(p, storageFormatsOf(p.shaders[0], s), texelFormatsOf(1, p.shaders, s), true); if (pl instanceof Promise) pl.catch(() => {}); return; }
      const views = { rs: s.rs.slice(), args: [[], s.args[1].slice()] }; computeThere(p).then(() => { if (!done) computeAhead(p, views); }, () => {});
    };
    // The ring waits for a dispatch's shader or pipeline, the rest of the list's asked for with it. Never left out for the
    // time it takes, whatever &pipelines= says: what a dispatch writes, later ones read
    const computeWait = async (kind, promise) => {
      const t0 = performance.now(), c = stats.compute; scout(cursor);
      const got = await (stops ? stops.wait(kind, promise) : promise), t = performance.now() - t0; c.waits++; c.waited += t; if (t > c.longest) c.longest = t;
      return got;
    };
    let scoutedTo = -1, done = false;   // (done: the list is)
    const scout = (from) => {
      if (from <= scoutedTo) return; scoutedTo = w.length;
      const s = { pso: st.pso, topo: st.topo, vbs: st.vbs.slice(), ib: st.ib, bias: st.bias, vp: st.vp, rts: st.rts, dsv: st.dsv, rs: st.rs.slice(), args: st.args.map((l) => l.map((x) => x && { ...x })) };
      const f32 = new Float32Array(w.buffer, w.byteOffset, w.length);
      let targets, rep = replay, n = 0;
      for (let i = from; i < w.length;) {
        const op = w[i] & 0xFFFF, len = w[i] >>> 16, a = i + 1, work = rep <= 0; rep -= 1 + len; i += 1 + len;
        switch (op) {
        case GPU.L_REPLAY: rep = w[a]; break;
        case GPU.L_PSO: s.pso = w[a]; break;
        // (the root arguments: of views, their tables. Never written over, askLater and computeAhead keep them)
        case GPU.L_ROOTSIG: s.rs[w[a]] = rootsigs.get(w[a + 1]); s.args[w[a]] = []; break;
        case L_TABLE: s.args[w[a]][w[a + 1]] = { handle: u64(w[a + 2], w[a + 3]) }; break;
        case GPU.L_DISPATCH: case GPU.L_DISPATCH_INDIRECT: { const p = work && psos.get(s.pso); if (p && p.kind === 1) computeAhead(p, s); break; }
        case GPU.L_TOPOLOGY: s.topo = w[a]; break;
        case GPU.L_VB: for (let k = 0; k < w[a + 1]; k++) { const o = a + 2 + 4 * k; s.vbs[w[a] + k] = w[o + 2] ? { stride: w[o + 3] } : null; } break;
        case GPU.L_IB: s.ib = w[a + 2] ? { format: w[a + 3] === 57 ? 'uint16' : 'uint32' } : null; break;
        case GPU.L_VIEWPORTS: if (w[a]) s.vp = [0, 0, 0, f32[a + 4], f32[a + 5], f32[a + 6]]; break;
        case GPU.L_DEPTH_BIAS: { const b = [f32[a], f32[a + 1], f32[a + 2]]; s.bias = b.some((x) => x !== 0) ? b : null; break; }
        case GPU.L_SET_RTS: {
          const nrt = w[a]; s.rts = []; for (let k = 0; k < nrt; k++) { const d = w.slice(a + 1 + 8 * k, a + 9 + 8 * k); s.rts.push(d[0] ? d : null); }
          const ds = w.slice(a + 1 + 8 * nrt, a + 9 + 8 * nrt); s.dsv = ds[0] ? ds : null; targets = undefined; break;
        }
        case GPU.L_DRAW: case GPU.L_DRAW_INDEXED: case GPU.L_DRAW_INDIRECT: case GPU.L_DRAW_INDEXED_INDIRECT: case GPU.L_DRAW_INDEXED_X: {
          if (!work || isPatches(s.topo)) break;
          const p = psos.get(s.pso); if (!p || p.kind !== 0 || (p.strip && (s.topo !== 1 || op !== GPU.L_DRAW))) break;
          if (targets === undefined) {
            const colors = s.rts.map(rtView), depth = s.dsv && s.dsv[0] ? dsView(s.dsv) : null, any = colors.find(Boolean) || depth;
            targets = any ? [colors.map((c) => c?.f ?? null), depth?.f ?? null, any.r.samples || 1] : null;
          }
          const to = targets ?? (p.shaders && !s.dsv && !s.rts.some(Boolean) && storesSomething(p) ? [BARE, null, bareSamples(p)] : null); if (!to) break;
          const ibf = op === GPU.L_DRAW_INDEXED_X ? (w[a + 2] === 57 ? 'uint16' : 'uint32') : op === GPU.L_DRAW_INDEXED || op === GPU.L_DRAW_INDEXED_INDIRECT ? s.ib?.format : undefined;
          (p.shaders ? askAhead : askLater)(p, s, drawKeys(p, s), to, ibf); n++;
          break;
        }
        }
      }
      return n;
    };
    // Direct3D's SV_VertexID is the index, or counts from 0, and its SV_InstanceID counts from 0, whatever the draw's
    // base vertex, first vertex and first instance (docs/spec/shaders.md#the-number-of-a-vertex-and-of-an-instance).
    // WebGPU's numbers count those. So a draw whose shader reads a number is given to WebGPU without them, and its
    // vertex buffers are bound from where they lead. moved: by how many vertices and instances, for this draw.
    // It stays 0, and the numbers count the first ones, for an indirect draw (only the GPU knows them), for a buffer
    // that would start before its GPU buffer does, and for one that would start past its end where WebGPU then
    // refuses the draw (all but a vertex's buffer of an indexed draw, which reads zeros)
    const moved = [0, 0];
    const vertexPlace = (vb) => {   // (a vertex buffer's place found once for the list, and its slot is told the same;
      // its range is asked for at each draw: it may have been written since, or be the first of a new segment)
      if (vb.epoch === resEpoch && vb.f) { useBuffer(vb.f.r, vb.f.offset, vb.size); return vb.f; }
      const f = bufferAt(vb.va, vb.size); vb.f = f && vaEntry(vb.va) ? f : null; vb.epoch = resEpoch; return f;
    };
    const movedOf = (pl, indexed, args, indirect) => {
      moved[0] = moved[1] = 0;
      if (indirect) { once('numbers|indirect', 'gpu: an indirect draw whose shader reads SV_VertexID or SV_InstanceID: they count the first vertex and instance, which only the GPU knows'); return; }
      const v = pl.points ? 0 : pl.numbers & 1 ? (indexed ? args[3] | 0 : args[2]) : 0, n = pl.numbers & 2 ? (indexed ? args[4] : pl.points ? args[2] : args[3]) : 0;   // (a strip for each point: its number is the instance's)
      if (!v && !n) return;
      for (let s = 0; s < pl.steps.length; s++) {
        const vb = st.vbs[s], by = pl.steps[s] === 1 ? v : pl.steps[s] === 2 ? n : 0; if (!vb || !by) continue;
        const f = vertexPlace(vb), d = by * vb.stride; if (!f || !d) continue;
        if (f.offset + d < 0 || (d > Math.min(vb.size, f.r.gpu.size - f.offset) && !(indexed && pl.steps[s] === 1))) {
          once('numbers|range', `gpu: a draw from vertex ${v}, instance ${n}, whose shader reads SV_VertexID or SV_InstanceID: vertex buffer ${s} cannot start there, and they count the first ones`); return;
        }
      }
      moved[0] = v; moved[1] = n;
    };
    // WebGPU takes a render pass as one use of each buffer: one that a draw's shader writes cannot be read by another
    // draw of the pass, as Direct3D allows. The pass ends there and goes on in a new one. Only buffers that some draw has
    // written are looked at (drawWrites), so a pass open at a buffer's first write ends too: who read it before is not known
    const useBuffers = (pl, indexed, ib, indirect) => {
      const { list, got, cbs, writesBuffers } = pl.bindings;
      if (writesBuffers) for (let k = 0; k < list.length; k++) { const b = list[k].writes ? got[k]?.buffer : null; if (b && !drawWrites.has(b)) { drawWrites.add(b); drawWritten = true; endPass(); } }
      if (!drawWritten) return;
      let n = 0, cut = false;
      const use = (b, how) => { if (!b || !drawWrites.has(b)) return; const was = passUse.get(b); if (was && (was !== how || how === 3)) cut = true; uses[n++] = b; uses[n++] = how; };
      for (let k = 0; k < list.length; k++) use(got[k]?.buffer, list[k].loads ? 3 : list[k].writes ? 2 : 1);
      if (cbs) for (const b of cbs.bufs) use(b, 1);
      for (let s = 0; s < pl.vertexBuffers && s < st.vbs.length && !pl.primitives; s++) { const vb = st.vbs[s]; if (!vb || s === pl.layerSlot) continue; const f = vb.epoch === resEpoch && vb.f ? vb.f : vertexPlace(vb); if (f) use(f.r.gpu, 1); }   // (one bound since the last draw has no place yet)
      if (indexed) use(ib.at.r.gpu, 1);
      if (indirect) use(indirect[0].gpu, 1);
      if (cut) { if (pass) stats.bufferCuts = (stats.bufferCuts || 0) + 1; endPass(); }
      for (let i = 0; i < n; i += 2) passUse.set(uses[i], uses[i + 1]);
      uses.fill(null, 0, n);
    };
    const uses = [];
    // What a draw with a geometry shader that makes triangles is drawn by (docs/spec/shaders.md
    // #a-geometry-shader-that-makes-triangles): how many vertices and instances, or where on the GPU that is said, and the
    // row that says where in its buffers it begins (readingVertices), a vertex buffer of one element. The row is a block of root
    // constants; an indirect draw's is made on the GPU, from the app's arguments, by a dispatch before the pass goes on
    const row = { buffer: null, offset: 0, count: 0, instances: 0, args: null };
    const rowOf = (pl, indexed, args, ib, indirect) => {
      const { calls, vertices } = pl.primitives, b = cBlock(), w = b * 64, slot = constantsSlot(b), first = indexed ? rems[16] / (ib.format === 'uint16' ? 2 : 4) : 0, strip = st.topo === 3 || st.topo === 5;
      cWords.fill(0, w, w + 64); for (let n = 0; n < 16; n++) cWords[w + 4 + (n >> 2)] |= rems[n] << 8 * (n & 3);
      const s = stats.primitives ??= { draws: 0, calls: 0, indirect: 0 }; s.draws++;
      if (!indirect) {
        cWords[w] = first + (indexed ? args[2] : 0); cWords[w + 1] = indexed ? args[3] : args[2]; cWords[w + 2] = indexed ? args[4] : args[3];
        row.buffer = slot.buffer; row.offset = slot.offset; row.args = null; row.count = calls * primitives(st.topo, args[0]); row.instances = args[1]; s.calls += row.count * row.instances; return;
      }
      const [r, at] = indirect, from = at - at % 256, out = argRow(rowsMade++); s.indirect++;
      cWords.set([(at - from) / 4, indexed ? 1 : 0, strip ? 1 : vertices, strip ? vertices - 1 : 0, calls, first], w + 8);
      endPass(); const pipe = argPipe(), cp = enc.beginComputePass({ label: 'arguments' });
      cp.setPipeline(pipe); cp.setBindGroup(0, device.createBindGroup({ layout: pipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: { buffer: r.gpu, offset: from, size: Math.min(512, r.gpu.size - from) } }, { binding: 1, resource: out }, { binding: 2, resource: { buffer: slot.buffer, offset: slot.offset, size: 64 } }] }));
      cp.dispatchWorkgroups(1); cp.end();
      row.buffer = row.args = out.buffer; row.offset = out.offset + 16;
    };
    // The same of the textures (touch), by level and layer: the pass ends before a draw that reads what one of it writes,
    // or writes what one of it reads, and before one that loads what one of it stored. texels: the textures the draw has as
    // words, copied there before its pass
    const cutTextures = (texels) => {
      let cut = false;
      for (const t of texels) { t.r.drawStored = true; if (!passTexels.includes(t)) cut = true; }
      for (let i = 0; i < texN; i++) {
        const r = texR[i], v = texV[i]; if (!v || v.apart) continue;
        if (v.words) { if (v.how === 3 && passTexels.includes(v.words)) cut = true; continue; }
        if (!r.drawStored) { if (v.how === 1) continue; r.drawStored = cut = true; continue; }   // (who read it before is not known)
        for (const t of passTexels) if (t.r === r && meets(r, t.write, v)) cut = true;
        const l = passTex.get(r); if (l) for (const u of l) if ((u.how !== v.how || v.how === 3) && meets(r, u, v)) cut = true;
      }
      if (!cut) return;
      if (!pass) { endPass(); return; }
      stats.textureCuts = (stats.textureCuts || 0) + 1;
      endPass();
    };
    const noteTextures = () => { for (let i = 0; i < texN; i++) { const r = texR[i], v = texV[i]; if (!v || v.apart || v.words || !r.drawStored) continue; const l = passTex.get(r); if (!l) passTex.set(r, [v]); else if (!l.includes(v)) l.push(v); } };
    const drawWith = (p, pl, indexed, args, ib, indirect) => {
      if (pl.primitives && indexed && (st.topo === 3 || st.topo === 5) && (indirect || args[0] > LONGEST_STRIP)) {
        const why = `a geometry shader that makes triangles, not drawn from an indexed strip ${indirect ? 'of an indirect draw' : `of more than ${LONGEST_STRIP} indices`}`;
        once(`strip|${pl.stages[0].digest}|${!!indirect}`, `gpu: shader ${pl.stages[0].digest}: ${why}`); if (st.active.size) counts.draw(-1, st.active); return skip(why);
      }
      drawIb = ib;
      const bgs = bindGroups(pl, 0); if (!bgs) return skip(lack);
      if (checked.any && checked.has(bgs)) return skip('a bind group WebGPU refused');
      // (a pass that only reads its depth goes on until a draw writes it, and ends before this draw's buffers are noted)
      // (reads: a pass that only reads its depth, for a shader that tests against it or a draw that reads it)
      const n = pl.layerSlot >= 0 ? layersBound() : 1, together = n > 1 && layersTogether(pl), reads = pl.early || ownDepth, texels = texelUse;
      const read = reads || (passRead && (together || (p.depth.enable && p.depth.write)) ? false : null);
      if (pass && ((read !== null && read !== passRead) || (pass.layers && !(together && pass.layers === n)))) endPass();
      if (pl.primitives) rowOf(pl, indexed, args, ib, indirect);   // (it may end the pass: before this draw's buffers are noted)
      if (texN || texels.length) cutTextures(texels);
      useBuffers(pl, indexed, ib, indirect);
      if (texN) noteTextures();
      if (texels.length) { if (!pass) { texelsIn(texels); passTexels = texels; } }
      drawnWith(pl);
      if (n > 1 && !together) return drawLayers(p, pl, bgs, indexed, args, ib, indirect, n, reads, texels);
      if (!pass || reads !== passRead) beginPass(read);
      if (texels.length) { passTexels = texels.concat(passTexels.filter((t) => !texels.includes(t))); for (const t of texels) wroteWords(t); }
      if (st.bare) stats.bare.draws++;
      if (together) { if (!pass.layers) openLayers(n); stats.layers.draws++; }
      drawInPass(p, pl, bgs, indexed, args, ib, indirect, 0, n);
    };
    // How many layers the targets bound have (a view's last word; a volume's are its depth at the view's level): the
    // fewest of theirs, as Direct3D wants them alike
    const layersBound = () => {
      let n = 0; for (const d of st.rts) if (d) { const k = slicesOf(d); if (k && (!n || k < n)) n = k; }
      if (st.dsv && st.dsv[0]) { const k = slicesOf(st.dsv); if (k && (!n || k < n)) n = k; }
      return n;
    };
    // A draw whose vertex shader chooses the layer (docs/spec/shaders.md#a-layer-of-the-target) is made once for each layer
    // of the views bound, in a pass into that layer, in which the shader leaves out what is another layer's. Draws one
    // after another into the same views share those passes (openLayers), if their order in a layer is all that matters:
    // none that writes a buffer or a texture, is counted by a query, reads the depth it is tested against, or is looked at
    const layersTogether = (pl) => !pl.early && !ownDepth && !st.active.size && !pl.bindings.list.some((x) => x.writes) && !scan?.active(presents) && !probe?.active(presents);
    // The others: passes of their own for each such draw. The last pass ends
    // with it: a layer other than the first is no draw's after it but another such draw's, which begins with the first
    const drawLayers = (p, pl, bgs, indexed, args, ib, indirect, n, reads, texels) => {
      stats.layers.draws++; stats.layers.passes += n;
      for (let k = 0; k < n; k++) {
        if (k && pl.early) {   // (what it tests against is the layer's own depth: a group for each)
          const all = st.dsv; st.dsv = sliceOf(all, k); const own = bindGroups(pl, 0); st.dsv = all; if (!own) { endPass(); return skip(lack); } bgs = own;
        }
        beginPass(!!reads, k); if (texels.length && !passTexels.length) passTexels = texels; for (const t of texels) wroteWords(t);   // (the pass that was open has these, and may have more)
        drawInPass(p, pl, bgs, indexed, args, ib, indirect, k, n);
      }
      endPass();
    };
    // the draw itself, into the open pass, which has the layer-th of the n layers of its targets (or all: openLayers)
    const drawInPass = (p, pl, bgs, indexed, args, ib, indirect, layer, n) => {
      const bd = boundOf();
      if (kept(bd.pl !== pl)) { pass.setPipeline(pl); bd.pl = pl; }
      if (pl.blendsConstant && bd.blend !== st.blend) { pass.setBlendConstant(st.blend); bd.blend = st.blend; }
      if (pl.stencils && bd.stencil !== st.stencil) { pass.setStencilReference(st.stencil); bd.stencil = st.stencil; }
      // (an indexed loop: for-of with a destructured pair was 1.9 % of vkdraws' page)
      const c = bgs.cbs;
      if (c) {   // (their group is set again when it, or a place in it, is not the one the pass has: setOff)
        const n = c.list.length, off = c.off, bg = c.leaf.bg; let moved = bd.bg[c.group] !== bg;
        for (let j = 0; j < n; j++) if (setOff[j] !== off[j]) { setOff[j] = off[j]; moved = true; }
        if (kept(moved)) { pass.setBindGroup(c.group, bg, off, 0, n); bd.bg[c.group] = bg; }
      }
      for (let j = 0; j < bgs.length; j += 2) { const i = bgs[j], bg = bgs[j + 1]; if (kept(bd.bg[i] !== bg)) { pass.setBindGroup(i, bg); bd.bg[i] = bg; } }
      // (a slot of the pipeline's nothing is bound to reads zeros: Direct3D 11's rule; one the shader reads nothing
      // from, below one it does, is still a slot WebGPU wants set)
      let vbSet = 0;   // (a bit a slot)
      if (pl.numbers) movedOf(pl, indexed, args, indirect); else moved[0] = moved[1] = 0;
      // (a slot past the pipeline's is not set: a buffer left there, as Direct3D 11's records leave one the app took away,
      // would count as read, and this draw may write it)
      if (pl.layerSlot >= 0) { setVertex(bd, pl.layerSlot, layerRow(n), 8 * layer, 8); vbSet = 1 << pl.layerSlot; }
      if (pl.primitives) { setVertex(bd, 0, row.buffer, row.offset, 32); vbSet |= 1; }
      else for (let s = 0; s < pl.vertexBuffers && s < st.vbs.length; s++) {
        const vb = st.vbs[s]; if (!vb || s === pl.layerSlot) continue;
        const f = vertexPlace(vb); if (!f) continue;
        const size = Math.min(vb.size, (f.r.room ?? f.r.gpu.size) - f.offset), step = pl.steps[s], d = step ? moved[step - 1] * vb.stride : 0;
        if (d > size) continue;   // (past its end: zeros, below)
        setVertex(bd, s, f.r.gpu, f.offset + d, size - d); vbSet |= 1 << s;
      }
      for (let s = 0; s < pl.vertexBuffers; s++) if (!(vbSet & 1 << s)) setVertex(bd, s, nullResource('vertex', '').buffer, 0, undefined);
      // (the viewport and scissor worked out again only when the records gave new ones: st.vp and st.sc are new arrays
      // at each, and the pass's size is the same for its draws. vkdraws: the viewport's 7 % of the page's samples)
      if (st.vp) {
        const flip = !!(p.spirv && st.vp[3] < 0);   // (Vulkan's flipped viewport: its pipeline does not flip y, renderPipeline)
        if (bd.vpFrom === st.vp && bd.vpFlip === flip) kept(false);
        else {
          let [x, y, ww, hh, mn, mx] = st.vp;
          if (flip) { y += hh; hh = -hh; }
          const v = [x, y, Math.max(0, ww), Math.max(0, hh), Math.max(0, Math.min(1, mn)), Math.max(0, Math.min(1, mx))];
          if (kept(!same(bd.vp, v))) { pass.setViewport(...v); bd.vp = v; }
          bd.vpFrom = st.vp; bd.vpFlip = flip;
        }
      }
      if (bd.scFrom === st.sc) kept(false);
      else {
        const [pw, ph] = passSize;
        let sc = [0, 0, pw, ph];
        if (st.sc) { const [l, t, r, b] = st.sc, x0 = Math.max(0, Math.min(pw, l)), y0 = Math.max(0, Math.min(ph, t)); sc = [x0, y0, Math.max(0, Math.min(pw, r) - x0), Math.max(0, Math.min(ph, b) - y0)]; }
        if (kept(!same(bd.sc, sc))) { pass.setScissorRect(...sc); bd.sc = sc; }
        bd.scFrom = st.sc;
      }
      stats.draws++;
      if (passDepth && (pl.tests || pl.early || st.active.size)) passDs.r.tested = true;
      if (passDepth) { const byDepth = !!(p.depth.enable && p.depth.write); if (byDepth || (p.depth.stencil && p.depth.writeMask)) for (let k = layer; k < (pass.layers ? n : layer + 1); k++) wroteTexture(res.get(st.dsv[1]), st.dsv[4], st.dsv[6] + k, byDepth); }
      // occlusion queries: each draw inside any gets its own WebGPU query (D3D12 nests them, WebGPU does not)
      const q = st.active.size && qs && qn < 4096 ? qn++ : -1;
      if (q >= 0) { pass.beginOcclusionQuery(q); counts.draw(q, st.active); }
      if (pl.primitives) { if (row.args) pass.drawIndirect(row.args, row.offset - 16); else pass.draw(row.count, row.instances); }   // (its indices are among its bindings)
      else if (indexed) {
        const at = ib.at, gpu = at.r.gpu, size = Math.min(ib.size, (at.r.room ?? gpu.size) - at.offset);
        if (kept(bd.ib !== gpu || bd.ibFormat !== ib.format || bd.ibOff !== at.offset || bd.ibSize !== size)) { pass.setIndexBuffer(gpu, ib.format, at.offset, size); bd.ib = gpu; bd.ibFormat = ib.format; bd.ibOff = at.offset; bd.ibSize = size; }
        if (indirect) pass.drawIndexedIndirect(indirect[0].gpu, indirect[1]); else pass.drawIndexed(args[0], args[1], args[2], (args[3] | 0) - moved[0], args[4] - moved[1]);
      } else if (indirect) pass.drawIndirect(indirect[0].gpu, indirect[1]);
      // (a strip for each point: an instance is a point, and each instance of the app's a draw of its own, whose vertices
      // begin at a multiple of the strip's: in one draw the strips of a point would join)
      else if (pl.points) { for (let k = 0; k < args[1]; k++) pass.draw(pl.points, args[0], k * pl.points, args[2] - moved[1]); const s = stats.strips ??= { draws: 0, calls: 0 }; s.draws++; s.calls += args[1]; }
      else pass.draw(args[0], args[1], args[2] - moved[0], args[3] - moved[1]);
      if (q >= 0) pass.endOcclusionQuery();
      if (scan?.active(presents)) {   // (?floatscan: the draw's float targets, counted after it)
        const d3 = !!passDepth; endPass();
        scan.after(enc, presents, `vs ${pl.stages[0].digest.slice(0, 8)} ps ${pl.stages[1]?.digest?.slice(0, 8) ?? '-'}${d3 ? ' depth' : ''}${p.blend.rt[0].enable ? ` blend ${p.blend.rt[0].src}/${p.blend.rt[0].dst}/${p.blend.rt[0].op}` : ''}`,
          st.rts.map((d) => rtView(d && sliceOf(d, layer))).map((c, k) => c && { name: `rt${k}`, r: c.r, mip: c.mip, slice: c.slice }).filter(Boolean), d3 ? [] : texturesOf(pl.stages[1], bgs, 'srv'),
          indirect ? `indirect #${indirect[0].id}+${indirect[1]}` : `${indexed ? `${args[0]} indices from ${args[2]}, vertices from ${args[3] | 0}` : `${args[0]} vertices from ${args[2]}`}, ${args[1]} times from ${args[indexed ? 4 : 3]}, topology ${st.topo}`);
      }
      if (probe?.active(presents) && !passDepth) {
        // (?passprobe: the draw's targets, the pixel shader's textures and constant buffers, read after it)
        endPass();
        const ps = pl.stages[1], targets = st.rts.map((d) => rtView(d && sliceOf(d, layer))).map((c, k) => c && { name: `rt${k}`, r: c.r, mip: c.mip, slice: c.depthSlice ?? 0 }).filter(Boolean), cbs = [];
        for (const b of ps?.info.resources || []) {
          const x = bgs.groups[b.group]?.get(b.binding); if (!x) continue;
          if (b.kind === 'cbv' && x.buffer) cbs.push({ name: `cb${b.register}`, buffer: x.buffer, offset: x.offset ?? 0, size: x.size });
          else if (b.kind === 'srv' && viewOf.has(x)) { const i = viewOf.get(x); targets.push({ name: `t${b.register}`, r: i.r, mip: i.mip, slice: i.slice }); }
        }
        probe.afterDraw(enc, ps?.digest.slice(0, 8), targets, cbs);
      }
    };
    // the textures of a kind ('srv', 'uav') a stage's bindings are, for the debug aids
    const texturesOf = (stage, bgs, kind) => (stage?.info.resources || []).filter((b) => b.kind === kind && viewOf.has(bgs.groups?.[b.group]?.get(b.binding))).map((b) => { const i = viewOf.get(bgs.groups[b.group].get(b.binding)); return { name: `${kind === 'uav' ? 'u' : 't'}${b.register}`, r: i.r, mip: i.mip, slice: i.slice }; });
    // a dispatch, bound through the compute root signature (bind point 1). It goes into the open compute pass when nothing
    // but dispatches was recorded since that began: WebGPU keeps the order of what the dispatches of a pass write and read
    const FREE = device.orders ? { free: true } : undefined;
    const dispatch = async (a, indirect) => {
      const p = psos.get(st.pso); if (!p || p.kind !== 1) return skip('no compute pipeline state');
      if (indirect && !argsBuffer(indirect, 12)) return skip('an indirect dispatch without its buffer');
      const wroteThen = indirect ? indirect[0].gpuWrites : 0; if (!p.shaders) await computeWait('shaders', computeThere(p));
      if (pass || clears.size) { endPass(); flushClears(); }
      // (descriptors its pipelines have had before: which of its forms they take, and its groups)
      let pl = null, bgs = null;
      if (p.q && p.q.rs === st.rs[1] && !probe && !scan) {
        if (texelUse.length) texelUse = []; if (aside.length) aside = [];
        const set = recall(p.q, 1), c = set?.plan.cbs; if (set !== null) { lack = 'a binding is missing'; if (c && !constants(c, set.plan.layouts[c.group], 1)) return skip(lack); pl = set.pl; bgs = set.out; }
      }
      if (bgs === null) {
        pl = computePipeline(p, storageFormatsOf(p.shaders[0]), texelFormatsOf(1, p.shaders));
        if (pl instanceof Promise) pl = await computeWait('compute', pl);
        if (!pl) return skip('no compute pipeline', await missing(p));
        bgs = bindGroups(pl, 1); if (!bgs) return skip(lack); p.q = pl.bindings.q;
      }
      drawnWith(pl);
      if (checked.any && checked.has(bgs)) return skip('a bind group WebGPU refused');
      // (they are copied to and fro outside of a pass; a texture's own words of 64 bits are its shaders' for as long as the pass has no other use of it)
      const texels = texelUse, apart = aside; let within = apart.length === 0; for (const t of texels) if (computePass === null || (t.own ? t.r.wideIn : t.passIn) !== computePass) within = false;
      if (!within) { endPass(); texelsIn(texels); }
      for (const x of apart) enc.copyBufferToBuffer(x.buffer, x.from, x.own, x.at, x.bytes);
      if (!computePass) { computePass = enc.beginComputePass(FREE); computePl = null; computeSet.length = 0; stats.compute.passes++; }
      // (the groups it asks for, folded where a browser would leave it out: wide.js)
      let of = indirect && [indirect[0].gpu, indirect[1]]; const asked = bgs.cbs ? bgs.cbs.asked : -1; if (asked >= 0) bgs.cbs.off[asked] = 0;
      if (of && asked >= 0) { const at = wideOnes.args(computePass, of[0], of[1], segment, indirect[0].gpuWrites ?? 0); bgs.cbs.off[asked] = at; of = [wideOnes.made(), at + ARGS]; if (wideOnes.ran()) { computePl = null; computeSet.length = 0; } }
      else if (of && pl.stages[0].info.folds !== undefined && !pl.foldless) { pl.foldless = true; log(`gpu: shader ${pl.stages[0].digest}: an indirect dispatch of more than 65,535 groups a side would be left out (no room for one more uniform buffer)`); }
      const cp = computePass; if (computePl !== pl) cp.setPipeline(computePl = pl);
      if (bgs.cbs) { cp.setBindGroup(bgs.cbs.group, bgs.cbs.leaf.bg, bgs.cbs.off, 0, bgs.cbs.list.length); computeSet[bgs.cbs.group] = null; }
      for (let j = 0; j < bgs.length; j += 2) if (computeSet[bgs[j]] !== bgs[j + 1]) cp.setBindGroup(bgs[j], computeSet[bgs[j]] = bgs[j + 1]);
      if (of) cp.dispatchWorkgroupsIndirect(of[0], of[1]); else cp.dispatchWorkgroups(a[0], a[1], a[2]);
      if (indirect && indirect[0].gpuWrites !== wroteThen) wideOnes.stale(indirect[0].gpu);   // (it writes the buffer its own arguments are in)
      stats.compute.dispatches++; let ends = apart.length > 0 || !!scan?.active(presents); for (const t of texels) { if (t.own) t.r.wideIn = computePass; else t.passIn = computePass; wroteWords(t); }
      if (ends) endPass();
      for (const x of apart) enc.copyBufferToBuffer(x.own, x.at, x.buffer, x.from, x.bytes);
      if (scan?.active(presents)) scan.after(enc, presents, `cs ${pl.stages[0].digest.slice(0, 8)}`, texturesOf(pl.stages[0], bgs, 'uav'), texturesOf(pl.stages[0], bgs, 'srv'));
      if (scan?.active(presents)) scan.whole?.(enc, pl.stages[0].digest, (pl.stages[0].info.resources || []).filter((b) => b.kind !== 'sampler').map((b) => ({ name: `${b.kind}${b.register}`, buffer: bgs.groups?.[b.group]?.get(b.binding), texture: viewOf.get(bgs.groups?.[b.group]?.get(b.binding))?.r })));
    };
    // rays (Direct3D 12's DispatchRays): the compute shader made of their pipeline, with the arguments of the shader tables (rays-pipeline.js)
    const dispatchRays = async (a) => {
      if (!rays) return skip('rays on a device without them');
      const constants = (l) => { const block = cBlock(); cWords.set(l.length > 64 ? l.slice(0, 64) : l, block * 64); return { block }; };
      const x = await raysPipes.dispatch(st.rays, a, { words: wordsAt, bound: { rs: st.rs[1], args: st.args[1] ?? [] }, constants }); if (x.nothing) return; if (x.why) return skip(x.why);
      const was = [st.pso, st.root[1], st.rs[1], st.args[1]]; [st.pso, st.root[1], st.rs[1], st.args[1]] = [x.pso, x.root, x.rs, x.args];
      try { await dispatch(x.groups); } finally { [st.pso, st.root[1], st.rs[1], st.args[1]] = was; }
    };
    const subOf = (r, x) => ({ mip: x % r.mips, layer: Math.floor(x / r.mips) });
    // ---- copies from a texture to a texture (docs/spec/host.md) ----
    const reachesOutside = () => once('copy|outside', 'gpu: a copy between textures that reaches outside of one of them: only what is inside is copied');
    // From level sm of s, the box at (sx, sy, sz) of w x h texels, n slices (layers, or a volume's), to (dx, dy, dz) of
    // level dm of d. The box is in the source's texels, the place in the destination's, and what is copied is counted in
    // blocks: a block of a compressed texture is a texel of one that is not. What lies outside of either texture is left
    // out: WebGPU refuses such a copy, and with it every command of its encoder
    const copyTexels = (s, sm, sx, sy, sz, d, dm, dx, dy, dz, w, h, n) => {
      const sb = blockOf(s.format), db = blockOf(d.format), x = Math.floor(sx / sb), y = Math.floor(sy / sb), tx = Math.floor(dx / db), ty = Math.floor(dy / db);
      const sw = Math.ceil(Math.max(1, s.width >> sm) / sb), sh = Math.ceil(Math.max(1, s.height >> sm) / sb), dw = Math.ceil(Math.max(1, d.width >> dm) / db), dh = Math.ceil(Math.max(1, d.height >> dm) / db);
      const wide = Math.ceil((sx + w) / sb) - x, high = Math.ceil((sy + h) / sb) - y, cols = Math.min(wide, sw - x, dw - tx), rows = Math.min(high, sh - y, dh - ty);
      const deep = Math.min(n, (s.dim === 3 ? Math.max(1, s.depth >> sm) : s.depth) - sz, (d.dim === 3 ? Math.max(1, d.depth >> dm) : d.depth) - dz);
      if (cols < wide || rows < high || deep < n) reachesOutside();
      if (!(cols > 0 && rows > 0 && deep > 0)) return;
      if ((s.samples || 1) !== (d.samples || 1)) return skip('a copy between textures of different sample counts');
      // (WebGPU copies depths and samples by whole levels only, as Direct3D 11 does)
      const whole = isDepth(s.format) || isDepth(d.format) || (s.samples || 1) > 1;
      if (whole && (x || y || tx || ty || cols !== sw || cols !== dw || rows !== sh || rows !== dh)) return skip('a copy of a part of a depth buffer or a multisampled texture');
      if (s === d && sm === dm && x === tx && y === ty && sz === dz) return;
      if (d.tested) s.tested = true;   // (its depths are tested against there: overStrip)
      // (within one level WebGPU copies between different layers only: the same one, or a volume, goes through the buffer)
      // (equal formats here may hold the bits of two of the app's: a target of R16G16B16A16_UNORM that is made in floats,
      // and a texture of floats)
      const alike = (s.format === d.format || SRGB[s.format] === d.format) && (s.dxgi === d.dxgi || isDepth(s.format) || FORMATS[s.dxgi] === FORMATS[d.dxgi] || (plainBytes(s) > 0 && plainBytes(d) > 0));
      if (alike && !(s === d && sm === dm && (s.dim === 3 || (sz < dz + deep && dz < sz + deep))))
        enc.copyTextureToTexture({ texture: s.gpu, mipLevel: sm, origin: { x: x * sb, y: y * sb, z: sz } }, { texture: d.gpu, mipLevel: dm, origin: { x: tx * db, y: ty * db, z: dz } }, { width: cols * sb, height: rows * sb, depthOrArrayLayers: deep });
      else copyThrough(s, sm, x * sb, y * sb, sz, d, dm, tx * db, ty * db, dz, cols, rows, deep, whole, alike);
    };
    // The same where WebGPU has no such copy, between two formats: through a buffer that all of them share, cols x rows
    // blocks a slice, in bands of rows or slices no larger than ACROSS. (The copies of an encoder run in order, so the next
    // may write the buffer again. Not in bands: depths, which WebGPU copies by whole levels, and a copy within one level,
    // whose next band could read what the last one wrote)
    const copyThrough = (s, sm, x, y, sz, d, dm, tx, ty, dz, cols, rows, n, whole, alike) => {
      const bytes = alike ? texelBytes(s.format) : plainBytes(s), sb = blockOf(s.format), db = blockOf(d.format), pitch = Math.ceil(cols * bytes / 256) * 256;
      const no = () => skip(`a copy from a texture of ${s.format} (DXGI format ${s.dxgi}) to one of ${d.format} (${d.dxgi})`);
      if (!bytes || (!alike && bytes !== plainBytes(d)) || (s.samples || 1) > 1) return no();
      if (d.format === 'depth32float') {   // (WebGPU writes these only by drawing, which keeps depths of 0 to 1 and no other bits)
        if (s.dim === 3 || isDepth(s.format) || !(d.gpu.usage & GPUTextureUsage.RENDER_ATTACHMENT)) return no();
        const from = s.format === 'r32float' ? s : bitsAs(s, 'r32float', enc, () => {});
        for (let k = 0; k < n; k++) drawDepths(enc, from, sm, sz + k, d, dm, dz + k);
        countCopy('formats', cols * rows * bytes * n); return;
      }
      const within = s === d && sm === dm, high = whole || within ? rows : Math.max(1, Math.min(rows, Math.floor(ACROSS / pitch)));
      const deep = within ? n : high < rows ? 1 : Math.max(1, Math.min(n, Math.floor(ACROSS / (pitch * rows)))), size = pitch * high * deep;
      if (size > device.limits.maxBufferSize) return no();
      const rowsOf = { buffer: acrossBuffer(size, temps), bytesPerRow: pitch, rowsPerImage: high };
      for (let k = 0; k < n; k += deep) for (let r = 0; r < rows; r += high) {
        const some = Math.min(high, rows - r), slices = Math.min(deep, n - k);
        enc.copyTextureToBuffer({ texture: s.gpu, mipLevel: sm, origin: { x, y: y + r * sb, z: sz + k } }, rowsOf, { width: cols * sb, height: some * sb, depthOrArrayLayers: slices });
        enc.copyBufferToTexture(rowsOf, { texture: d.gpu, mipLevel: dm, origin: { x: tx, y: ty + r * db, z: dz + k } }, { width: cols * db, height: some * db, depthOrArrayLayers: slices });
      }
      countCopy('formats', 2 * pitch * rows * n);
    };
    // ResolveSubresource: a render pass with the multisampled texture as its attachment and the destination as its
    // resolve target (a destination that cannot be one gets the samples through a texture that can)
    const resolveTexture = (a) => {
      const d = res.get(a[0]), s = res.get(a[2]); if (!d || !s || d.dim === 0 || s.dim === 0) return;
      const ds = subOf(d, a[1]), ss = subOf(s, a[3]); wroteTexture(d);
      const w = Math.max(1, s.width >> ss.mip), h = Math.max(1, s.height >> ss.mip);
      syncTitleTexture(s); if ((s.samples || 1) <= 1) return copyTexels(s, ss.mip, 0, 0, ss.layer, d, ds.mip, 0, 0, ds.layer, w, h, 1);
      const f = viewFormat(s, a[4]);
      if (!renderable(f) || isDepth(f)) return skip('a resolve of a format WebGPU does not resolve');
      const direct = (d.gpu.usage & GPUTextureUsage.RENDER_ATTACHMENT) && viewFormat(d, a[4]) === f;
      const to = direct ? d.gpu : device.createTexture({ size: { width: w, height: h }, format: f, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
      const target = direct ? view(d, { format: f, dim: '2d', mip: ds.mip, slice: ds.layer }) : to.createView();
      enc.beginRenderPass({ label: 'resolve', colorAttachments: [{ view: view(s, { format: f, dim: '2d' }), resolveTarget: target, loadOp: 'load', storeOp: 'store' }] }).end();
      if (!direct) { enc.copyTextureToTexture({ texture: to }, { texture: d.gpu, mipLevel: ds.mip, origin: { z: ds.layer } }, { width: w, height: h }); temps.push(to); }
    };
    // GenerateMips: each level from the one above, a 2 x 2 box (mipPipe), for each slice of the view
    const generateMips = (a) => {
      const r = res.get(a[0]); if (!r || r.dim === 0) return;
      const f = viewFormat(r, a[1]);
      if (r.dim === 3 || !renderable(f) || /int$/.test(f) || !(r.gpu.usage & GPUTextureUsage.RENDER_ATTACHMENT)) return skip('GenerateMips of a 3D, integer or unrenderable texture');
      syncTitleTexture(r); wroteTexture(r);
      const pl = mipPipe(f), last = Math.min(r.mips, a[2] + a[3]), slices = Math.min(a[5] || 1, (r.dim === 1 ? r.depth : r.depth) - a[4]);
      for (let layer = a[4]; layer < a[4] + slices; layer++) for (let m = a[2] + 1; m < last; m++) {
        const p = enc.beginRenderPass({ label: 'mip', colorAttachments: [{ view: view(r, { format: f, dim: '2d', mip: m, slice: layer }), loadOp: 'clear', clearValue: [0, 0, 0, 0], storeOp: 'store' }] });
        p.setPipeline(pl); p.setBindGroup(0, device.createBindGroup({ layout: pl.getBindGroupLayout(0), entries: [{ binding: 0, resource: view(r, { format: f, dim: '2d', mip: m - 1, slice: layer }) }] }));
        p.draw(3); p.end();
      }
    };
    // a blit (Vulkan's vkCmdBlitImage): a region of one level and layer drawn scaled into a region of another, the
    // source sampled (nearest or linear) as a float texture; mirrored where a region's x1 < x0 or y1 < y0
    const blitRegion = (a) => {
      const d = res.get(a[0]), s = res.get(a[6]); if (!d || !s || d.dim === 0 || s.dim === 0) return;
      const ds = subOf(d, a[1]), ss = subOf(s, a[7]), dr = Array.from(new Int32Array(a.buffer, a.byteOffset + 8, 4)), sr = Array.from(new Int32Array(a.buffer, a.byteOffset + 32, 4));
      if (!renderable(d.format) || /int$/.test(d.format) || /int$/.test(s.format) || isDepth(s.format) || !(d.gpu.usage & GPUTextureUsage.RENDER_ATTACHMENT)) return skip('a blit of an integer or depth format, or into a texture that cannot be drawn into');
      syncTitleTexture(s); wroteTexture(d);
      const tw = Math.max(1, d.width >> ds.mip), th = Math.max(1, d.height >> ds.mip);
      const x0 = Math.max(0, Math.min(dr[0], dr[2])), y0 = Math.max(0, Math.min(dr[1], dr[3])), x1 = Math.min(tw, Math.max(dr[0], dr[2])), y1 = Math.min(th, Math.max(dr[1], dr[3]));
      if (x1 <= x0 || y1 <= y0) return;
      const u = device.createBuffer({ size: 48, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }); temps.push(u);
      device.queue.writeBuffer(u, 0, new Float32Array([...dr, ...sr, Math.max(1, s.width >> ss.mip), Math.max(1, s.height >> ss.mip), 0, 0]));
      const pl = blitPipe(d.format), p = enc.beginRenderPass({ label: 'copy', colorAttachments: [{ view: view(d, { format: d.format, dim: '2d', mip: ds.mip, slice: ds.layer }), loadOp: 'load', storeOp: 'store' }] });
      p.setPipeline(pl); p.setScissorRect(x0, y0, x1 - x0, y1 - y0);
      p.setBindGroup(0, device.createBindGroup({ layout: pl.getBindGroupLayout(0), entries: [{ binding: 0, resource: view(s, { format: s.format, dim: '2d', mip: ss.mip, slice: ss.layer }) },
        { binding: 1, resource: blitSampler(a[12]) }, { binding: 2, resource: { buffer: u } }] }));
      p.draw(3); p.end();
    };
    // ClearUnorderedAccessView of a buffer (Direct3D 12's; Direct3D 11's are fills of guest memory): its bytes on the
    // GPU, in order with the segment's work. One with guest memory gets them there too, as from any other write
    const clearBufferUAV = (r, a) => {
      const c = bufferClear(a, a.slice(8, 12), a[12] === 1, r.size); if (!c) return skip('a clear of a buffer view whose format is not read here');
      const { off, n, words: w } = c; if (c.edges) skip('the ends of a clear of a buffer view that are not whole words');
      if (!n) return;
      if (w.every((x) => x === 0)) enc.clearBuffer(r.gpu, off, n);
      else {
        let b;
        if (w.every((x) => x === w[0])) b = filled(w[0], n, temps);
        else {   // (as many whole elements as fit in 64 KiB)
          const size = Math.min(n, Math.floor(65536 / (4 * w.length)) * 4 * w.length);
          b = device.createBuffer({ size, usage: GPUBufferUsage.COPY_SRC, mappedAtCreation: true }); temps.push(b);
          const to = new Uint32Array(b.getMappedRange()); for (let i = 0; i < to.length; i++) to[i] = w[i % w.length]; b.unmap();
        }
        for (let k = 0; k < n; k += b.size) enc.copyBufferToBuffer(b, 0, r.gpu, off + k, Math.min(b.size, n - k));
      }
      wrote(r, off, n);
    };
    // ... of a texture: render passes that clear the view's slices (its texture can be rendered to)
    const clearUAV = (a) => {
      const r = res.get(a[1]); if (!r) return;
      if (r.dim === 0) return clearBufferUAV(r, a);
      const f = viewFormat(r, a[2]);
      if (!renderable(f) || !(r.gpu.usage & GPUTextureUsage.RENDER_ATTACHMENT)) return skip('a clear of an unordered access view WebGPU cannot render to');
      syncTitleTexture(r); wroteTexture(r);   // (texels in app memory go up before the clear: sent later, they would undo it)
      const mip = a[4], is3 = r.dim === 3, layers = is3 ? Math.max(1, r.depth >> mip) : r.depth, first = Math.min(a[6], layers - 1), n = Math.min(a[7] || 1, layers - first);
      const value = uavClearValue(f, a.slice(8, 12), a[12] === 1);
      for (let k = first; k < first + n; k++) {
        const v = view(r, { format: f, dim: is3 ? '3d' : '2d', mip, slice: is3 ? 0 : k });
        enc.beginRenderPass({ label: 'clear', colorAttachments: [{ view: v, depthSlice: is3 ? k : undefined, loadOp: 'clear', clearValue: value, storeOp: 'store' }] }).end();
      }
    };
    const location = (p) => ({ id: p[0], type: p[1], sub: p[2], offset: u64(p[3], p[4]), format: p[5], width: p[6], height: p[7], depth: p[8], pitch: p[9] });
    // Copies between a buffer's placed footprint and a texture (box: the source box, of the texture or of the footprint).
    // WebGPU's copies take rows of a multiple of 256 bytes; a footprint's rows may be any (Vulkan's bufferRowLength,
    // Direct3D 11's UpdateSubresource). Other rows go through a buffer of rows of 256: copied one by one on the GPU when
    // the footprint's offset, pitch and rows are multiples of 4 (copyBufferToBuffer's), else through guest memory
    // (writeTexture takes any rows; a read-back is written there row by row), after the work before has run.
    // (the footprint's span: from its offset to the end of its last row's texels; rows: of texel blocks)
    const footprint = (fp, f, box, dep) => {
      const bl = blockOf(f), bpe = texelBytes(f), wdt = box ? box[3] - box[0] : fp.width, hgt = box ? box[4] - box[1] : fp.height;
      const rows = Math.ceil(hgt / bl), perImage = Math.ceil(fp.height / bl), rowBytes = Math.ceil(wdt / bl) * bpe;
      return { bl, wdt, hgt, rows, perImage, rowBytes, span: fp.pitch * (perImage * (dep - 1) + rows - 1) + rowBytes, at: (z, r) => z * perImage * fp.pitch + r * fp.pitch };
    };
    const byRows = (fp, rowBytes) => fp.offset % 4 === 0 && fp.pitch % 4 === 0 && rowBytes % 4 === 0;
    const writeTex = (dst, src, layout, size) => {
      if (writeShared) { try { device.queue.writeTexture(dst, src, layout, size); return; } catch (e) { writeShared = false; } }
      device.queue.writeTexture(dst, src.slice(), layout, size);
    };
    async function bufferToTexture(s, sl, d, dl, box, [x, y, z]) {
      const m = subOf(d, dl.sub), dep = box ? box[5] - box[2] : sl.depth, f = footprint(sl, d.format, box, dep);
      const off = sl.offset + (box ? box[2] * f.perImage * sl.pitch + box[1] / f.bl * sl.pitch + box[0] / f.bl * texelBytes(d.format) : 0);
      // block-compressed: the copy covers whole 4x4 blocks (a mip smaller than a block included)
      const dst = { texture: d.gpu, mipLevel: m.mip, origin: { x, y, z: d.dim === 3 ? z : m.layer } }, size = { width: Math.ceil(f.wdt / f.bl) * f.bl, height: Math.ceil(f.hgt / f.bl) * f.bl, depthOrArrayLayers: dep };
      if (sl.pitch % 256 === 0 && off % texelBytes(d.format) === 0) {
        useBuffer(s, off, f.span);
        enc.copyBufferToTexture({ buffer: s.gpu, offset: off, bytesPerRow: sl.pitch, rowsPerImage: f.perImage }, dst, size);
      } else if (byRows({ offset: off, pitch: sl.pitch }, f.rowBytes)) {
        useBuffer(s, off, f.span);
        const ap = Math.ceil(f.rowBytes / 256) * 256, staging = device.createBuffer({ size: ap * f.rows * dep, usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST }); temps.push(staging);
        for (let k = 0; k < dep; k++) for (let r = 0; r < f.rows; r++) enc.copyBufferToBuffer(s.gpu, off + f.at(k, r), staging, (k * f.rows + r) * ap, f.rowBytes);
        enc.copyBufferToTexture({ buffer: staging, bytesPerRow: ap, rowsPerImage: f.rows }, dst, size);
      } else if (s.backing) {
        await flushHome();   // (the buffer's bytes as the work before left them; the texture's earlier use first)
        writeTex(dst, guestBytes(s.backing + off, f.span), { bytesPerRow: sl.pitch, rowsPerImage: f.perImage }, size);
      } else skip('a copy to a texture from rows that are not 4-byte aligned in a buffer only the GPU has');
    }
    async function textureToBuffer(s, sl, d, dl, box) {
      syncTitleTexture(s);
      const m = subOf(s, sl.sub), dep = box ? box[5] - box[2] : dl.depth, f = footprint(dl, s.format, box, dep);
      const src = { texture: s.gpu, mipLevel: m.mip, origin: { x: box ? box[0] : 0, y: box ? box[1] : 0, z: s.dim === 3 ? (box ? box[2] : 0) : m.layer } }, size = { width: f.wdt, height: f.hgt, depthOrArrayLayers: dep };
      // (bytes of the span between the rows are not written: they are the backing's, uploaded first)
      const gaps = f.rowBytes < dl.pitch || f.rows < f.perImage;
      if (dl.pitch % 256 === 0 || byRows(dl, f.rowBytes)) {
        if (gaps) useBuffer(d, dl.offset, f.span);
        if (dl.pitch % 256 === 0) enc.copyTextureToBuffer(src, { buffer: d.gpu, offset: dl.offset, bytesPerRow: dl.pitch, rowsPerImage: f.perImage }, size);
        else {
          const ap = Math.ceil(f.rowBytes / 256) * 256, staging = device.createBuffer({ size: ap * f.rows * dep, usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST }); temps.push(staging);
          enc.copyTextureToBuffer(src, { buffer: staging, bytesPerRow: ap, rowsPerImage: f.rows }, size);
          for (let k = 0; k < dep; k++) for (let r = 0; r < f.rows; r++) enc.copyBufferToBuffer(staging, (k * f.rows + r) * ap, d.gpu, dl.offset + f.at(k, r), f.rowBytes);
        }
        wrote(d, dl.offset, f.span);
      } else if (d.backing) {
        await flushHome();
        const ap = Math.ceil(f.rowBytes / 256) * 256, staging = device.createBuffer({ size: ap * f.rows * dep, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ }), ce = device.createCommandEncoder();
        ce.copyTextureToBuffer(src, { buffer: staging, bytesPerRow: ap, rowsPerImage: f.rows }, size);
        sending.submit([ce.finish()]);
        if (!await answered(mapped(staging))) return;
        stats.readbacks++; const got = new Uint8Array(staging.getMappedRange());
        // (the GPU's copy of these bytes is older now: work that reads them uploads them from the backing)
        for (let k = 0; k < dep; k++) for (let r = 0; r < f.rows; r++) guestBytes(d.backing + dl.offset + f.at(k, r), f.rowBytes).set(got.subarray((k * f.rows + r) * ap, (k * f.rows + r) * ap + f.rowBytes));
        stale(d, dl.offset, f.span);
        staging.unmap(); staging.destroy();
      } else skip('a copy from a texture to rows that are not 4-byte aligned in a buffer only the GPU has');
    }
    // what the segment reads of a buffer, sent
    const sendUses = (r) => {
      if (book.settled(r)) return;
      // (a buffer compared with its copy: ranges less than a page apart merged too, so that many small ones are
      // compared rather than each sent: 4,000 draws reading 32 bytes each at their own offset sent 4,000 a frame)
      const l = r.uses, n = mergeSpans(l, r.useN, compares(r) ? 4096 : 0);
      for (let k = 0; k < n; k += 2) upload(r, l[k], l[k + 1]);
    };
    // GPU_L_MEM_FILL of a buffer where nothing is waited for (fillsInOrder). The work before the fill reads the bytes from
    // before it: what of them the GPU does not have yet is sent now. Then guest memory has the fill, as the app counts on
    // once the list is read (rt/windows/d3d11.c writes the other half of a cleared buffer from there), and the GPU's
    // copy has it at its place among the work. The range is held at once: a use of it later in this segment would else
    // send the fill's bytes ahead of the work before it. (It waited for the GPU and sent the bytes again: a clear of
    // 3.5 MiB a frame in Rise of the Tomb Raider left the GPU idle for up to 12 of the page's 27 ms)
    const fillInOrder = (r, off, a) => {
      endPass(); flushClears();
      const n = u64(a[2], a[3]);
      if (r.usedIn === segment) { sendUses(r); r.useN = 0; useR = null; }
      memFill(g, a);
      if (a[4] === 0) enc.clearBuffer(r.gpu, off, n);
      else { const b = filled(a[4], n, temps); for (let k = 0; k < n; k += b.size) enc.copyBufferToBuffer(b, 0, r.gpu, off + k, Math.min(b.size, n - k)); }
      wrote(r, off, n); r.held = rangesWith(r.held || [], off, off + n);
    };
    // The word the record being run begins at. What is sent while it runs ends before it: flush tells the ring so, in a
    // late list, and the ring tells the app, which then has what the words before asked of guest memory (GPU_H_SETTLED,
    // ring.js mark). Not at the list's end: the tail says that, when the record is read
    let begun = 0;
    const sentSoFar = () => { if (late && begun < w.length) ring.mark(12 + 4 * begun); };
    // The segment so far goes to the GPU. What it wrote of guest memory comes back before this returns, but for two
    // things a late list's app waits for by GPU_H_SETTLED, with which the page reads on: the counts of queries, and where
    // `end` is set (the list's end, a part, a cut after a copy) the bytes of GPU_RESOURCE_READ_LATE buffers. Only
    // Direct3D 11's front end says a list is late. In a list that is not, what comes back only to such buffers (Direct3D
    // 12's of a read back heap) is waited for by a fence: the page reads on, and the signals after the list wait for the
    // bytes (`pending`). Any other list waits here (Vulkan's too), and Direct3D 9 and OpenGL do not come here
    // (explicit.js).
    // Work of a later segment that takes such a buffer's bytes from guest memory waits until they have landed
    const flush = async (end = false) => {
      endPass(); flushClears();
      if (counts.homes) for (const r of uploads) if (r.owed) { stats.owedWaits++; await answered(counts.last); break; }
      if (uniforms) for (let b = 0; b * UNIFORMS < cTop; b++) { const n = Math.min(UNIFORMS, cTop - b * UNIFORMS) * 64; const u = uniformBuffer(b), a = 4 * b * UNIFORMS * 64; if (!sending.write(u, 0, cWords.buffer, a, 4 * n)) device.queue.writeBuffer(u, 0, cWords, a / 4, n); book.count('constants', 4 * n); }
      // each buffer's ranges merged first: they all read guest memory now, so overlaps carry the same bytes (a root
      // CBV has no size and reads 64 KiB from its offset; one draw each into a constant ring made that 48 MB a frame)
      for (const r of uploads) sendUses(r);
      for (const c of copied) c.old = false; copied = [];
      // (what this segment writes of a buffer that is not read back is held from here on)
      for (const [r, list] of holding) for (const [o, s] of list) { const [a, e] = word4(r, o, s); if (e > a) r.held = rangesWith(r.held || [], a, e); }
      // read back: ranges of written buffers, then the occlusion results, into one staging buffer
      const back = []; let total = 0;
      // (each buffer's ranges merged, as for the uploads: a buffer bound for writing in many draws of a segment was
      // read back once for each. Testing Chambers' first frame of its scene asked for a staging buffer of 629 MB,
      // over WebGPU's default limit of 256 MB, and the page stopped)
      for (const [r, list] of written) {
        const end = Math.ceil(r.size / 4) * 4, spans = [];
        for (const [o, s] of list) { const a = Math.floor(o / 4) * 4, e = Math.min(end, Math.ceil((o + s) / 4) * 4); if (e > a) spans.push([a, e]); }
        spans.sort((x, y) => x[0] - y[0]);
        let cur = null;
        const take = () => { back.push([r, cur[0], cur[1] - cur[0], total]); total += cur[1] - cur[0]; };
        for (const sp of spans) { if (cur && sp[0] <= cur[1]) cur[1] = Math.max(cur[1], sp[1]); else { if (cur) take(); cur = sp; } }
        if (cur) take();
      }
      let qAt = -1;
      if (qn) { stats.pieces.counted = stats.presents; const qb = device.createBuffer({ size: 8 * qn, usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC }); enc.resolveQuerySet(qs, 0, qn, qb, 0); temps.push(qb); qAt = total; total += 8 * qn; back.push([{ gpu: qb }, 0, 8 * qn, qAt]); }
      let staging = null, seen = null;
      if (total) { staging = device.createBuffer({ size: total, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ }); for (const [r, a, s, to] of back) enc.copyBufferToBuffer(r.gpu, a, staging, to, s); }
      const timed = times.take(enc);
      const asked = counts.take(), n = qn, homes = back.filter(([r]) => r.backing), owes = end && homes.length > 0 && homes.every(([r]) => r.flags & READ_LATE);
      const fenced = !late && (homes.length || asked.length) && asked.every((o) => o[0] !== 2 || o[6]?.flags & READ_LATE);
      // (reads: the page reads on, and what the GPU gives back lands later. The app waits for the counts of its queries before it
      // draws its next frame, and the page here for all else: those are asked for soon)
      const reads = (late || fenced) && (owes || (!homes.length && asked.length > 0 && (!!staging || !!timed || counts.due > 0)));
      const work = [enc.finish()].flat(); sending.submit(work, qn > 0 || (!!staging && !reads)); if (work.length > 1) { stats.pieces.cut++; stats.pieces.sent += work.length; }
      const clocked = timed && times.read(timed);   // (a promise: the times of this segment's timestamps are known)
      if (timed) { const t = times.room(); if (t) await answered(t); }
      stats.segments++;
      if (probe) await probe.flushed();
      if (scan) await scan.flushed();
      const tmp = temps; if (tmp.length) workDone().then(() => { for (const b of tmp) b.destroy(); });
      if (reads) {
        // nothing but counts to read back, which the app waits for by GPU_H_SETTLED: the page reads on meanwhile. (It
        // waited here: at BioShock Remastered's dock 8.8 of a frame's 22.5 ms, the GPU idle while the page encoded and
        // the page while the GPU drew)
        // The bytes of buffers the same: a game that copied 24 bytes to read held the page up for 13.5 of a frame's 32 ms.
        // A buffer destroyed since is not written (its memory may be another's by now)
        let got = null;
        const s = staging, bytes = s && mapped(s).then((there) => { if (!there) throw new Error('lost'); stats.readbacks++; got = blocks.copy(s.getMappedRange()); s.unmap(); s.destroy(); const seen = qAt < 0 ? null : new BigUint64Array(got.buffer.slice(qAt, qAt + 8 * n)); if (!land) blocks.back(got); return seen; }), read = clocked ? Promise.all([bytes, clocked]).then(([seen]) => seen) : bytes;
        const land = owes && [homes.map(([r]) => r), () => { g.refresh(); for (const [r, a, size, to] of homes) if (res.get(r.id) === r) { const b = got.subarray(to, to + size); new Uint8Array(g.buf, r.backing + a, size).set(b); if (r.shadow) copies.put(r.shadow, a, b); } blocks.back(got); }];
        begin();
        const full = counts.later(asked, read, land); if (fenced) pending = [counts.last];   // (the last of them: they land in order)
        sentSoFar();
        if (full) await answered(full);
        return;
      }
      if ((asked.length && counts.due) || (homes.length && counts.homes)) await answered(counts.last);   // (what was asked first is written first)
      // (a device that is lost gives nothing back: guest memory stays as it is, and the ring is read on)
      if (staging && await answered(mapped(staging))) {
        stats.readbacks++;
        const src = new Uint8Array(staging.getMappedRange()); g.refresh();
        for (const [r, a, s, to] of back) if (r.backing) { new Uint8Array(g.buf, r.backing + a, s).set(src.subarray(to, to + s)); if (r.shadow) copies.put(r.shadow, a, src.subarray(to, to + s)); }
        if (qAt >= 0) seen = new BigUint64Array(src.buffer.slice(qAt, qAt + 8 * n));
        staging.unmap(); staging.destroy();
      }
      if (clocked) await answered(clocked);
      if (asked.length) counts.write(asked, seen);
      begin();
      sentSoFar();
    };
    // ... and everything owed has landed: before the CPU's side of the back end reads or writes guest memory itself
    const flushHome = async () => { await flush(); if (counts.homes) await answered(counts.last); };
    // The same before a query's words are written, filled or copied (rt/d3d12_cmd.h): only what is owed to those places is waited
    // for. (wgpu's renderers time each frame, and copy the times home: the next frame's first query waited until the GPU had
    // done the last one, so that the two never worked at once)
    const homeOf = (query, ...places) => (query && !late ? flush().then(() => (counts.homes && counts.owes(places) ? answered(counts.last) : undefined)) : flushHome());
    // Between two sets of targets, in a list whose app waits for its counts by GPU_H_SETTLED: the draws so far are sent
    // once they are PART_DRAWS, so that the GPU begins while the page encodes the rest (of 300 draws, more frames came
    // late to the screen; of 500, fewer frames a second); and while counts are owed the thread is let go each PART_MS,
    // so that they are written when they come and not after the list (docs/bioshock.md#the-frame-rate-at-the-dock).
    // Nothing to do, as in a list of few draws: nothing is waited for. Nor is a part sent while the segment has written
    // something whose bytes the page would wait for here: a part would wait for the GPU in the middle of the list, the
    // list waits once at its end. What it wrote only to buffers the app reads late (GPU_RESOURCE_READ_LATE) lands as the
    // counts do, with the part and no wait. (No part was sent then either, unless the list was cut at that copy: Gothic
    // 1 Remake copies 1,796 bytes twice near the start of a frame's list of 108,000 words, too close to a copy before
    // for a cut, and the frame from there on went to the GPU at once, when the page had encoded all of it.)
    // One wait such a part can add: work later in the list that takes that buffer's bytes from guest memory (a copy out
    // of it) waits in flush until they have landed, as it did after a cut (stats.owedWaits counts those waits)
    let sentAt = stats.draws;
    const letGoNow = () => counts.due && performance.now() - letGo >= PART_MS, rest = async () => { await turn(); letGo = performance.now(); stats.turns++; };
    const landsLate = () => { for (const r of written.keys()) if (!(r.flags & READ_LATE)) return false; return counts.due < counts.atMost - 1; };
    const partNow = () => stats.draws - sentAt >= PART_DRAWS && (!written.size || landsLate());
    const between = () => ((late && partNow()) || letGoNow() ? sendPart() : null);
    const sendPart = async () => {
      if (late && partNow()) { await flush(true); sentAt = stats.draws; stats.parts++; }
      if (letGoNow()) await rest();
    };
    // The list copied into a buffer the app reads (GPU_RESOURCE_READ_LATE): the work up to the copy is sent on its own at
    // the next draw or dispatch, so that the bytes come when the GPU is past the copy and not after the whole list. Rise
    // of the Tomb Raider copies 24 bytes early in a frame and waits for them early in the next. It costs a submit: only
    // where CUT_WORDS of the list are still to come, and as many lie between two (so a list of many small copies has at
    // most one, and one more for each CUT_WORDS). A copy at the end of a list comes with the list, as before
    let copiedHome = false, cutAt = -CUT_WORDS;
    const cut = async (i) => {
      copiedHome = false;
      if (!written.size || w.length - i < CUT_WORDS || i - cutAt < CUT_WORDS || counts.due >= counts.atMost - 1) return;
      for (const r of written.keys()) if (!(r.flags & READ_LATE)) return;   // (the page would wait for its bytes here)
      cutAt = i; begun = i; await flush(true); sentAt = stats.draws; stats.cuts++;
    };
    const drawArgs = [0, 0, 0, 0, 0];   // (a draw's: written over by the next, which begins when it is done)
    let replay = 0; // words still to replay as state only (KickoffX ran them)
    let cursor = 0; // (the word after the record being run: where a scout starts)
    const w32 = new Int32Array(w.buffer, w.byteOffset, w.length), f32 = new Float32Array(w.buffer, w.byteOffset, w.length);   // (the words as signed and as floats)
    for (let i = 0; i < w.length;) { // the list's words (the queue id is not part of them)
      const op = w[i] & 0xFFFF, len = w[i] >>> 16;
      if (copiedHome && replay <= 0 && WORK.has(op)) await cut(i);
      if (op === L_CONSTANTS) {   // (bind point, parameter, first word, count, words: the most frequent record, no view made)
        const o = i + 1, args = st.args[w[o]], was = args[w[o + 1]]?.block ?? 0, b = cBlock(), to = b * 64 + w[o + 2], n = Math.min(w[o + 3], 64 - w[o + 2]);
        if (w[o + 2] + n > cMax) cMax = w[o + 2] + n;
        // (the words it does not set from the block before, by a loop: copyWithin's cost to start was 4 % of vkdraws' page)
        const cw = cWords, f = b * 64, fw = was * 64, first = w[o + 2];
        for (let k = 0, e = Math.min(first, cMax); k < e; k++) cw[f + k] = cw[fw + k];
        for (let k = first + n; k < cMax; k++) cw[f + k] = cw[fw + k];
        for (let k = 0; k < n; k++) cw[to + k] = w[o + 4 + k];
        args[w[o + 1]] = { block: b }; replay -= 1 + len; i += 1 + len; continue;
      }
      // (vkQuake, a frame: 367 tables, mostly the handle each had; 58 blend factors and stencil references, as a pipeline
      // is bound, the same values but once: kept as they are, no view made)
      if (op === L_TABLE) {
        const args = st.args[w[i + 1]], cur = args[w[i + 2]], h = u64(w[i + 3], w[i + 4]);
        if (cur?.handle === undefined) args[w[i + 2]] = { handle: h }; else cur.handle = h;   // (written over: nothing keeps it)
        replay -= 1 + len; i += 1 + len; continue;
      }
      if (op === L_BLEND_FACTOR) {
        const b = st.blend;
        if (f32[i + 1] !== b[0] || f32[i + 2] !== b[1] || f32[i + 3] !== b[2] || f32[i + 4] !== b[3]) { st.blend = [f32[i + 1], f32[i + 2], f32[i + 3], f32[i + 4]]; }
        replay -= 1 + len; i += 1 + len; continue;
      }
      if (op === L_STENCIL_REF) { st.stencil = w[i + 1]; replay -= 1 + len; i += 1 + len; continue; }
      if (op === L_SCISSORS) { if (w[i + 1]) st.sc = [w32[i + 2], w32[i + 3], w32[i + 4], w32[i + 5]]; replay -= 1 + len; i += 1 + len; continue; }
      if (op === L_VIEWPORTS) { if (w[i + 1]) st.vp = [f32[i + 2], f32[i + 3], f32[i + 4], f32[i + 5], f32[i + 6], f32[i + 7]]; replay -= 1 + len; i += 1 + len; continue; }
      if (op === L_DRAW || op === L_DRAW_INDEXED) {   // (the next most frequent: no view made either)
        const o = i + 1, work = replay <= 0; replay -= 1 + len; i += 1 + len;
        if (work) { cursor = i; begun = o - 1; drawArgs[0] = w[o]; drawArgs[1] = w[o + 1]; drawArgs[2] = w[o + 2]; if (op === L_DRAW) drawArgs[3] = w[o + 3]; else { drawArgs[3] = w[o + 3] | 0; drawArgs[4] = w[o + 4]; } const d = draw(op !== L_DRAW, drawArgs); if (d) await d; }
        continue;
      }
      // (the other records that only set state, and the reports of writes: no view made)
      let state = true; const o = i + 1;
      switch (op) {
      case GPU.L_PSO: st.pso = w[o]; break;
      case GPU.L_RAYS_PIPELINE: st.rays = w[o]; break;
      case GPU.L_TOPOLOGY: st.topo = st.asked = w[o]; break;
      // (the root signature's object too: no R_ROOTSIG is handled while a list is)
      case GPU.L_ROOTSIG: st.root[w[o]] = w[o + 1]; st.rs[w[o]] = rootsigs.get(w[o + 1]); st.args[w[o]] = []; break;
      case GPU.L_ROOT_VIEW: { const args = st.args[w[o]], cur = args[w[o + 1]], va = u64(w[o + 3], w[o + 4]); if (cur?.va === undefined) args[w[o + 1]] = { va }; else cur.va = va; break; }
      case GPU.L_VB: for (let k = 0; k < w[o + 1]; k++) { const v = o + 2 + 4 * k, s = w[o] + k; st.vbs[s] = vertexSlot(st.vbs[s], u64(w[v], w[v + 1]), w[v + 2], w[v + 3]); } break;
      case GPU.L_IB: {
        const va = u64(w[o], w[o + 1]), size = w[o + 2], format = w[o + 3] === 57 ? 'uint16' : 'uint32', ib = st.ib;
        if (!size) st.ib = null; else if (!ib || ib.va !== va || ib.size !== size || ib.format !== format) st.ib = { va, size, format, at: null, epoch: -1 };
        break;
      }
      case GPU.L_DEPTH_BIAS: {
        const x = f32[o], y = f32[o + 1], z = f32[o + 2], b = st.bias;
        if (x === 0 && y === 0 && z === 0) st.bias = null; else if (!b || b[0] !== x || b[1] !== y || b[2] !== z) st.bias = [x, y, z];
        break;
      }
      case GPU.L_BUFFER_HOME: {   // (of a write with nothing held: no promise, at thousands a frame)
        if (replay > 0) break;
        const r = res.get(w[o]); if (!r) break;
        if (holding.has(r) || r.held?.length) { state = false; break; }
        book.reported(r, u64(w[o + 1], w[o + 2]), u64(w[o + 3], w[o + 4])); break;
      }
      default: state = false;
      }
      if (state) { replay -= 1 + len; i += 1 + len; cursor = i; continue; }
      const a = w.subarray(i + 1, i + 1 + len);
      const work = replay <= 0;
      begun = i; replay -= 1 + len; i += 1 + len; cursor = i;
      switch (op) {
      case GPU.L_REPLAY: replay = a[0]; break;
      case GPU.L_SET_RTS: {
        if (work) { const t = between(); if (t) await t; }
        const nrt = a[0]; st.rts = []; for (let k = 0; k < nrt; k++) { const d = a.slice(1 + 8 * k, 9 + 8 * k); st.rts.push(d[0] ? d : null); }
        const ds = a.slice(1 + 8 * nrt, 9 + 8 * nrt); st.dsv = ds[0] ? ds : null;
        st.own = ++targetSets; st.bare = !st.dsv;
        for (const d of st.rts) if (d) { st.bare = false; const r = res.get(d[1]); if (r) r.ownAt = st.own; }
        if (st.dsv) { const r = res.get(ds[1]); if (r) r.ownAt = st.own; }
        break;
      }
      case GPU.L_QUERY_BEGIN: if (a[1] <= 1) { st.active.add(`${a[0]}/${a[2]}`); counts.begin(a[0], a[2], len >= 4 && a[3] === 1); } break;
      case GPU.L_QUERY_END: st.active.delete(`${a[0]}/${a[2]}`); break;
      default: if (!work) break;
        switch (op) {
        case GPU.L_CLEAR_RTV: if (len >= 16) {   // (parts of it: rectangles after the value)
          const value = Array.from(new Float32Array(a.buffer, a.byteOffset + 32, 4)), rects = new Int32Array(a.buffer, a.byteOffset + 48, len - 12);
          for (let k = 0, n = slicesOf(a); k < n; k++) { const c = rtView(sliceOf(a, k)); if (!c) break; scan?.note(() => `clear of parts #${c.r.id} ${c.f} ${rects.length / 4}`); clearParts(c, false, 0, value, rects); }
          break;
        }
        for (let k = 0, n = slicesOf(a); k < n; k++) { const c = rtView(sliceOf(a, k)); if (!c) break; scan?.note(() => `clear #${c.r.id} ${c.f} ${c.r.gpu.width}x${c.r.gpu.height} m${c.mip} to ${Array.from(new Float32Array(a.buffer, a.byteOffset + 32, 4), (x) => +x.toPrecision(3)).join(' ')}`); if (pass && (pass.layers || passKey.split('|')[0].split(',').includes(c.key))) endPass(); const f = new Float32Array(a.buffer, a.byteOffset + 32, 4); clears.set(c.key, { r: f[0], g: f[1], b: f[2], a: f[3] }); clearAt.set(c.key, c); } break;
        case GPU.L_CLEAR_DSV: if (len >= 15) {
          const value = [new Float32Array(a.buffer, a.byteOffset + 36, 1)[0], a[10]], rects = new Int32Array(a.buffer, a.byteOffset + 44, len - 11);
          for (let k = 0, n = slicesOf(a); k < n; k++) { const d = dsView(sliceOf(a, k)); if (!d) break; clearParts(d, true, a[8] & 3, value, rects); }
          break;
        }
        for (let k = 0, n = slicesOf(a); k < n; k++) { const d = dsView(sliceOf(a, k)); if (!d) break; if (pass && (pass.layers || passKey.endsWith(d.key))) endPass(); const cl = clears.get(d.key) || {}; if (a[8] & 1) cl.depth = new Float32Array(a.buffer, a.byteOffset + 36, 1)[0]; if (a[8] & 2) cl.stencil = a[10]; clears.set(d.key, cl); clearAt.set(d.key, d); } break;
        case GPU.L_RESOLVE: endPass(); flushClears(); resolveTexture(a); break;
        case GPU.L_GENERATE_MIPS: endPass(); flushClears(); generateMips(a); break;
        case GPU.L_CLEAR_UAV: scan?.note(() => `clear #${a[1]}, written by shaders`); endPass(); flushClears(); clearUAV(a); break;
        case GPU.L_BLIT: endPass(); flushClears(); blitRegion(a); break;
        case GPU.L_DRAW: { const w = draw(false, a); if (w) await w; } break;
        case GPU.L_DISPATCH: await dispatch(a); break;
        case GPU.L_DRAW_INDEXED: { const w = draw(true, [a[0], a[1], a[2], a[3] | 0, a[4]]); if (w) await w; } break;
        case GPU.L_DRAW_INDIRECT: { const w = draw(false, null, null, [res.get(a[0]), u64(a[1], a[2])]); if (w) await w; } break;
        case GPU.L_DRAW_INDEXED_INDIRECT: { const w = draw(true, null, null, [res.get(a[0]), u64(a[1], a[2])]); if (w) await w; } break;
        case GPU.L_BARRIER: if (computePass !== null) computePass.wait?.(); break;
        case GPU.L_DISPATCH_INDIRECT: await dispatch(null, [res.get(a[0]), u64(a[1], a[2])]); break;
        case GPU.L_RAYS_BUILD: if (rays) await rays.build(a, raysBy); else skip('an acceleration structure on a device without them'); break;
        case GPU.L_RAYS_COPY: rays?.copy(a); break;
        case GPU.L_RAYS_DISPATCH: await dispatchRays(a); break;
        case GPU.L_PUT: {
          const n = 4 * (a.length - 2), f = bufferAt(u64(a[0], a[1]), n); if (!f || f.offset % 4) { skip('words written to an address in no buffer'); break; }
          const b = device.createBuffer({ size: n, usage: GPUBufferUsage.COPY_SRC, mappedAtCreation: true }); new Uint32Array(b.getMappedRange()).set(a.subarray(2)); b.unmap();
          wrote(f.r, f.offset, n); outside().copyBufferToBuffer(b, 0, f.r.gpu, f.offset, n); temps.push(b); break;
        }
        case GPU.L_DRAW_INDEXED_X: { const format = a[2] === 57 ? 'uint16' : 'uint32', size = a[3] * (format === 'uint16' ? 2 : 4), va = u64(a[0], a[1]); await draw(true, [a[3], 1, 0, 0, 0], { va, size, format, at: bufferAt(va, size) }); break; }
        case GPU.L_COPY_BUFFER: {
          endPass(); flushClears();
          const d = res.get(a[0]), s = res.get(a[3]), n = u64(a[6], a[7]), so = u64(a[4], a[5]), dof = u64(a[1], a[2]); if (!d || !s) break;
          useBuffer(s, so, n); wrote(d, dof, n); if (late && d.flags & READ_LATE) copiedHome = true;
          cameFrom(d, dof, n, () => { if (s === d || !s.backing || written.has(s) || holding.has(s) || s.held?.length || so + n > s.size) return null; g.refresh(); return g.copy(s.backing + so, n); });
          // (a place that is no word's: copy-bytes.js. And the last bytes of a length that is none, unless nothing comes after them)
          if (so % 4 || dof % 4) { copyBytes(enc, s.gpu, so, d.gpu, dof, n, temps); break; }
          const last = n % 4 && dof + n < d.size ? n % 4 : 0, size = last ? n - last : Math.ceil(n / 4) * 4; if (last) copyBytes(enc, s.gpu, so + size, d.gpu, dof + size, last, temps); if (!size) break;
          // (two buffers of Direct3D 11 in one slab of slots, or two parts of one: WebGPU copies within no buffer)
          if (s === d) { if (so !== dof) { const t = acrossBuffer(size, temps); enc.copyBufferToBuffer(s.gpu, so, t, 0, size); enc.copyBufferToBuffer(t, 0, d.gpu, dof, size); } } else enc.copyBufferToBuffer(s.gpu, so, d.gpu, dof, size);
          break;
        }
        case GPU.L_COPY_TEXTURE: {
          endPass(); flushClears();
          const dl = location(a.subarray(0, 10)), sl = location(a.subarray(13, 23)), box = a[23] ? a.subarray(24, 30) : null;
          const d = res.get(dl.id), s = res.get(sl.id); if (!d || !s) break;
          wroteTexture(d);
          scan?.note(() => `copy #${s.id} ${s.gpu.format ?? 'buffer'} part ${sl.sub} to #${d.id} ${d.gpu.format ?? 'buffer'} part ${dl.sub}`);
          if (dl.type === 0 && sl.type === 1) await bufferToTexture(s, sl, d, dl, box, [a[10], a[11], a[12]]); // buffer footprint -> texture
          else if (dl.type === 1 && sl.type === 0) await textureToBuffer(s, sl, d, dl, box); // texture -> buffer footprint
          else if (dl.type === 0 && sl.type === 0) {
            syncTitleTexture(s);
            const ms = subOf(s, sl.sub), md = subOf(d, dl.sub), at = (r, m, z) => (r.dim === 3 ? z : m.layer);
            // (an array's slice is its subresource's; a 3D texture's depth is the box's. Another texture is one slice deep: a
            // box whose front is not before its back is empty there too)
            if (box && s.dim !== 3 && box[5] > box[2] && (box[2] || box[5] > 1)) reachesOutside();
            if (box) copyTexels(s, ms.mip, box[0], box[1], at(s, ms, box[2]), d, md.mip, a[10], a[11], at(d, md, a[12]), box[3] - box[0], box[4] - box[1], s.dim === 3 ? box[5] - box[2] : box[2] === 0 && box[5] > 0 ? 1 : 0);
            else copyTexels(s, ms.mip, 0, 0, at(s, ms, 0), d, md.mip, a[10], a[11], at(d, md, a[12]), Math.max(1, s.width >> ms.mip), Math.max(1, s.height >> ms.mip), s.dim === 3 ? Math.max(1, s.depth >> ms.mip) : 1);
          }
          break;
        }
        case GPU.L_COPY_RESOURCE: {
          endPass(); flushClears();
          const d = res.get(a[0]), s = res.get(a[1]); if (!d || !s) break;
          wroteTexture(d);
          scan?.note(() => `copy #${s.id} ${s.gpu.format ?? 'buffer'} to #${d.id}`);
          if (d.dim === 0) { useBuffer(s); const n4 = Math.min(s.gpu.size, d.gpu.size); enc.copyBufferToBuffer(s.gpu, 0, d.gpu, 0, n4); wrote(d, 0, n4); if (late && d.flags & READ_LATE) copiedHome = true; }
          else if (s.dim) { syncTitleTexture(s); for (let m = 0; m < Math.min(s.mips, d.mips); m++) copyTexels(s, m, 0, 0, 0, d, m, 0, 0, 0, Math.max(1, s.width >> m), Math.max(1, s.height >> m), s.dim === 3 ? Math.max(1, s.depth >> m) : s.depth); }
          break;
        }
        case GPU.L_QUERY_RESOLVE: counts.resolve(a[0], a[1], a[2], a[3], a[4], u64(a[5], a[6])); break;
        // the pass ends: a time is the end of the passes before it. (The first one: from here on the passes are timed, and
        // what the GPU still has to do of those before it is waited for, once)
        case GPU.L_TIMESTAMP: if (times.first()) { await times.start(); await flush(); await workDone(); } endPass(); counts.time(times.mark(), a[0], u64(a[1], a[2])); break;
        case GPU.L_MEM_WRITE: await homeOf(a[6], [u64(a[0], a[1]), a[4]]); memWrite(g, a); await homeAt(u64(a[0], a[1]), a[4]); break;
        case GPU.L_MEM_FILL: { const f = findVA(u64(a[0], a[1])); if (f && fillsInOrder(f.r, f.offset, u64(a[2], a[3]))) { fillInOrder(f.r, f.offset, a); break; } } await homeOf(a[5], [u64(a[0], a[1]), u64(a[2], a[3])]); memFill(g, a); await homeAt(u64(a[0], a[1]), u64(a[2], a[3])); break;
        case GPU.L_MEM_COPY: await homeOf(a[6], [u64(a[0], a[1]), u64(a[4], a[5])], [u64(a[2], a[3]), u64(a[4], a[5])]); memCopy(g, a); await homeAt(u64(a[0], a[1]), u64(a[4], a[5])); break;
        case GPU.L_BUFFER_HOME: await home(res.get(a[0]), u64(a[1], a[2]), u64(a[3], a[4]), a[5]); break;   // (the others: above)
        case GPU.L_MEM_WAIT: await flushHome(); await answered(memWait(g, a, log)); break;
        default: break;
        }
      }
    }
    begun = w.length; await flush(true); done = true;
    if (letGoNow()) await rest();   // (an app of many short lists: Unreal Engine 5's sends 90 a frame, and starts the next frame once the counts of this one are there)
    stats.executes++;
  }
  let pending = []; // (what a fence waits for besides the queue's work: bytes and counts a list's app reads after it)
  // A fence is signalled once the records before it are handled, not when the GPU has run their work: the app's
  // thread then records its next frame while the page handles this one (vkQuake waited in vkWaitForFences for 83 % of
  // its render thread, the page's main thread idle 23 %). What the app can see of the work is in guest memory by then:
  // a segment's read backs, a memory operation's and a copy to guest memory finish inside execute, but for those of a
  // read back heap's buffers, for which the next signal waits (`pending`); the GPU reads no
  // guest memory later (writeBuffer and writeTexture take their bytes when called); a resource destroyed is destroyed
  // when the GPU is done (R_DESTROY). At most 24 such signals wait for their work on the GPU (vkQuake signals about 1 a
  // frame; 2 gave less than half the gain; with three frames in flight, rt/gpu_ring.c, 8 let only 671 of 2,723 be
  // early, and 16 measured 735 frames a second against 24's 746, all early); past that a signal waits for the GPU, so
  // an app pacing itself by its fences cannot queue more. Fences and semaphores are written in the ring's order, all of them: once one waits, those after
  // it wait behind it (vkDeviceWaitIdle's fence must not read as signalled before an earlier fence; a fence the app
  // frees after it must have had its last write).
  // coming: the value each fence will have once its waiting signals are written. A wait in the ring for a value that a
  // record before it signals has nothing to wait for: the ring's order is the GPU's
  const early = new Set(), EARLY = 24, coming = new Map(), signalled = new Map(); let waiting = 0, behind = Promise.resolve();   // (behind: the last write that waits; signalled: each fence's greatest value of a GPU_R_SIGNAL, book.waited)
  // ---- GenerateMips: a texel of a level is the average of the 2 x 2 texels above it (an odd edge repeats its last) ----
  const mipModule = device.createShaderModule({ code: `
@group(0) @binding(0) var t: texture_2d<f32>;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn fs(@builtin(position) p: vec4f) -> @location(0) vec4f {
  let m = vec2i(textureDimensions(t)) - 1; let q = vec2i(p.xy) * 2;
  return (textureLoad(t, min(q, m), 0) + textureLoad(t, min(q + vec2i(1, 0), m), 0) + textureLoad(t, min(q + vec2i(0, 1), m), 0) + textureLoad(t, min(q + vec2i(1, 1), m), 0)) * 0.25;
}` });
  const mipPipes = new Map();
  const mipPipe = (f) => { let p = mipPipes.get(f); if (!p) mipPipes.set(f, p = device.createRenderPipeline({ layout: 'auto', vertex: { module: mipModule, entryPoint: 'vs' }, fragment: { module: mipModule, entryPoint: 'fs', targets: [{ format: f }] }, primitive: { topology: 'triangle-list' } })); return p; };
  // ---- GPU_L_BLIT: each pixel of the destination region reads the source where it falls in the source region ----
  // (b.dst, b.src: x0, y0, x1, y1 in texels; b.size: the source level's size; a full-screen triangle, scissored)
  const blitRegionModule = device.createShaderModule({ code: `
struct B { dst: vec4f, src: vec4f, size: vec2f, pad: vec2f };
@group(0) @binding(0) var t: texture_2d<f32>;
@group(0) @binding(1) var s: sampler;
@group(0) @binding(2) var<uniform> b: B;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn fs(@builtin(position) p: vec4f) -> @location(0) vec4f {
  let u = (p.xy - b.dst.xy) / (b.dst.zw - b.dst.xy);
  return textureSampleLevel(t, s, mix(b.src.xy, b.src.zw, u) / b.size, 0.0);
}` });
  const blitPipes = new Map(), blitSamplers = [];
  const blitPipe = (f) => { let p = blitPipes.get(f); if (!p) blitPipes.set(f, p = device.createRenderPipeline({ layout: 'auto', vertex: { module: blitRegionModule, entryPoint: 'vs' }, fragment: { module: blitRegionModule, entryPoint: 'fs', targets: [{ format: f }] }, primitive: { topology: 'triangle-list' } })); return p; };
  const blitSampler = (linear) => (blitSamplers[linear ? 1 : 0] ??= device.createSampler({ minFilter: linear ? 'linear' : 'nearest', magFilter: linear ? 'linear' : 'nearest' }));
  // ClearUnorderedAccessViewFloat's values as they are; Uint's into an integer format as they are, into a float or
  // normalized one as each channel's bits (Direct3D 11's rule)
  const half = (b) => { const e = (b >> 10) & 31, m = b & 1023, v = e === 0 ? m / 1024 * 2 ** -14 : e === 31 ? (m ? NaN : Infinity) : (1 + m / 1024) * 2 ** (e - 15); return b & 0x8000 ? -v : v; };
  function uavClearValue(f, u, isFloat) {
    const fl = new Float32Array(new Uint32Array(u).buffer), pick = (v) => ({ r: v[0], g: v[1], b: v[2], a: v[3] });
    if (/sint$/.test(f)) return pick(isFloat ? Array.from(fl, Math.trunc) : Array.from(new Int32Array(new Uint32Array(u).buffer)));
    if (/uint$/.test(f)) return pick(isFloat ? Array.from(fl, (x) => Math.max(0, Math.trunc(x))) : Array.from(u));
    if (isFloat) return pick(Array.from(fl));
    if (/32float/.test(f)) return pick(Array.from(fl));
    if (/16float/.test(f)) return pick(Array.from(u, (x) => half(x & 0xFFFF)));
    if (/^rgb10a2/.test(f)) return pick(Array.from(u, (x, i) => (i < 3 ? (x & 1023) / 1023 : (x & 3) / 3)));
    if (/16unorm/.test(f)) return pick(Array.from(u, (x) => (x & 0xFFFF) / 65535));
    return pick(Array.from(u, (x) => (x & 255) / 255));
  }
  // ---- a clear of parts of a target: a triangle over all of it, in each rectangle's scissor ----
  // One pipeline a format, sample count and value (a colour is the shader's constants, a depth the viewport's)
  const partModules = {}, partPipelines = new Map();
  const partPipeline = (format, samples, isD, which, value) => {
    const kind = isD ? '' : format.endsWith('uint') ? 'u32' : format.endsWith('sint') ? 'i32' : 'f32', key = `${format}|${samples}|${which}|${kind ? value : ''}`;
    let p = partPipelines.get(key); if (p) return p;
    const module = partModules[kind] ??= device.createShaderModule({ label: 'clear of parts', code: `@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { return vec4f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 0.0, 1.0); }
${kind && `override r: f32;
override g: f32;
override b: f32;
override a: f32;
@fragment fn fs() -> @location(0) vec4<${kind}> { return vec4<${kind}>(${kind}(r), ${kind}(g), ${kind}(b), ${kind}(a)); }`}` });
    const face = { compare: 'always', passOp: which & 2 ? 'replace' : 'keep' };
    p = device.createRenderPipeline({ label: 'clear of parts', layout: 'auto', vertex: { module, entryPoint: 'vs' }, primitive: { topology: 'triangle-list' }, multisample: { count: samples },
      ...(isD ? { depthStencil: { format, depthWriteEnabled: !!(which & 1), depthCompare: 'always', ...(format.includes('stencil') ? { stencilFront: face, stencilBack: face } : {}) } }
        : { fragment: { module, entryPoint: 'fs', constants: { r: value[0], g: value[1], b: value[2], a: value[3] }, targets: [{ format }] } }) });
    if (partPipelines.size >= 64) partPipelines.clear();
    partPipelines.set(key, p); return p;
  };
  // ---- present: the frame into the canvas (and to onFrame, read back, when someone records) ----
  const blitModule = device.createShaderModule({ code: `
@group(0) @binding(0) var t: texture_2d<f32>;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
@fragment fn fs(@builtin(position) p: vec4f) -> @location(0) vec4f { return vec4f(textureLoad(t, vec2i(p.xy), 0).rgb, 1); }` });
  const blit = device.createRenderPipeline({ layout: 'auto', vertex: { module: blitModule, entryPoint: 'vs' }, fragment: { module: blitModule, entryPoint: 'fs', targets: [{ format: canvasFormat }] }, primitive: { topology: 'triangle-list' } });
  // read-backs are 8-bit RGBA: a back buffer in another format (R10G10B10A2, half floats) is drawn into one first
  const blit8 = device.createRenderPipeline({ layout: 'auto', vertex: { module: blitModule, entryPoint: 'vs' }, fragment: { module: blitModule, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] }, primitive: { topology: 'triangle-list' } });
  // A frame of another size than the canvas (displaySize: the canvas has the display's pixels): each pixel of the
  // canvas is the average of the part of the frame it covers, by area, exactly. A frame drawn larger (a render scale)
  // comes down as a box filter over all its texels; a smaller one goes up with its texels' edges kept sharp (no texel
  // wider than another, as the page's nearest stretch made them). The texels a pixel covers along an axis are taken two
  // at a time, each pair by one bilinear sample placed between the two by their shares: 1 sample when the frame is no
  // larger than the canvas, 2 an axis up to three texels a pixel, 3 up to five. An 8-bit frame holds display-encoded
  // colours: it is read through its sRGB view and written through the canvas's, so the averages are of light and an
  // edge between a bright and a dark texel is not drawn too dark.
  // On a software GPU this pass is what a frame costs most (SwiftShader, a 640x480 frame into 672x504: 9 ms a frame
  // more than the 1:1 blit, 22 ms with the sRGB views), and it is not measured on a real one: the page gives a
  // displaySize only when asked, or with a render scale (main.js).
  // u.size: the frame's size, the canvas's
  // (the samples written out, TX by TY of them: no loop, which a software GPU runs for every pixel)
  const areaModules = new Map();
  const areaModule = (tx, ty) => {
    const key = `${tx}x${ty}`; let m = areaModules.get(key); if (m) return m;
    let body = '';
    for (let x = 0; x < tx; x++) body += `  let x${x} = pair(i0.x + ${2 * x}.0, a.x, b.x);\n`;
    for (let y = 0; y < ty; y++) body += `  let y${y} = pair(i0.y + ${2 * y}.0, a.y, b.y);\n`;
    const taps = [];
    for (let y = 0; y < ty; y++) for (let x = 0; x < tx; x++) taps.push(tx * ty === 1 ? 'textureSampleLevel(t, s, vec2f(x0.x, y0.x) / u.size.xy, 0.0)' : `textureSampleLevel(t, s, vec2f(x${x}.x, y${y}.x) / u.size.xy, 0.0) * (x${x}.y * y${y}.y)`);
    const total = tx * ty === 1 ? '1.0' : `((${Array.from({ length: tx }, (_, x) => `x${x}.y`).join(' + ')}) * (${Array.from({ length: ty }, (_, y) => `y${y}.y`).join(' + ')}))`;
    areaModules.set(key, m = device.createShaderModule({ code: `
struct P { size: vec4f };
@group(0) @binding(0) var t: texture_2d<f32>;
@group(0) @binding(1) var s: sampler;
@group(0) @binding(2) var<uniform> u: P;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u)); return vec4f(p * vec2f(2, -2) + vec2f(-1, 1), 0, 1); }
// the share of texel i in [a, b]
fn share(i: f32, a: f32, b: f32) -> f32 { return clamp(min(i + 1.0, b) - max(i, a), 0.0, 1.0); }
// texels j and j + 1 of [a, b] as one sample: where it is taken (x), and what it weighs (y)
fn pair(j: f32, a: f32, b: f32) -> vec2f { let w0 = share(j, a, b); let w1 = share(j + 1.0, a, b); let w = w0 + w1; return vec2f(j + 0.5 + select(0.0, w1 / w, w > 0.0), w); }
@fragment fn fs(@builtin(position) p: vec4f) -> @location(0) vec4f {
  let r = u.size.xy / u.size.zw;
  let a = (p.xy - vec2f(0.5)) * r; let b = (p.xy + vec2f(0.5)) * r; let i0 = floor(a);
${body}  let sum = ${taps.join('\n    + ')};
  return vec4f(sum.rgb / max(${total}, 0.000001), 1);
}` }));
    return m;
  };
  const areaSampler = device.createSampler({ minFilter: 'linear', magFilter: 'linear', addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge' });
  // (the samples an axis takes: a pixel covers at most floor(r) + 2 texels of it, r texels a pixel)
  const areaTaps = (r) => (r <= 1.0005 ? 1 : Math.min(4, Math.ceil((Math.floor(r) + 2) / 2)));
  const areaPipes = new Map();   // by "<TX>x<TY>/<the canvas's view format>"
  let areaUniform = null, areaKey = '';
  const presentGroups = new WeakMap(), areaGroups = new WeakMap();   // a frame's view -> its bind group (1:1), or its groups by pipeline (by area)
  let capturing = 0, shown = null, aspectOf = '';
  async function present(w) {
    const r = res.get(w[0]);
    shown = r; if (r?.away) broughtHome(r);
    if (r && r.dim !== 0) {
      // (W, H: the frame as it is drawn, r.scale texels a pixel of the app's; cw, ch: the canvas, the frame's own size
      // or, with displaySize, the display's pixels it covers)
      // (a frame whose format no sampler filters, an integer one or 32-bit floats: the canvas has its size, as without displaySize)
      const k = r.scale || 1, W = r.width * k, H = r.height * k, want = displaySize && !/32float|int$/.test(r.format) ? displaySize(W, H) : null, cw = want ? want[0] : W, ch = want ? want[1] : H;
      if (canvas.width !== cw || canvas.height !== ch) { canvas.width = cw; canvas.height = ch; }
      // (the page fits the canvas to the window by the frame's aspect: a phone's portrait frame is as tall as a landscape
      // one, and shown smaller than drawn, so smoothed rather than pixelated when it is the page that stretches it)
      if (aspectOf !== `${W}x${H}`) { aspectOf = `${W}x${H}`; canvas.style?.setProperty('--aspect', String(W / H)); if (canvas.style) canvas.style.imageRendering = !want && H > W ? 'auto' : ''; }
      const enc = device.createCommandEncoder();
      // an sRGB back buffer holds its colours encoded already (its render target views encode): it is read through
      // its plain view, as bytes, for the canvas, which is not sRGB. Read as sRGB it would be decoded to linear
      // values and shown too dark (ezEngine's MeshRenderSample, format 29)
      const raw = r.format.endsWith('-srgb') && SRGB[r.format] ? SRGB[r.format] : r.format, v = view(r, { format: raw, dim: '2d' });
      if (cw === W && ch === H) {
        const pass = enc.beginRenderPass({ colorAttachments: [{ view: ctx.getCurrentTexture().createView(), loadOp: 'clear', clearValue: [0, 0, 0, 1], storeOp: 'store' }] });
        pass.setPipeline(blit);
        pass.setBindGroup(0, presentGroups.get(v) ?? (() => { const bg = device.createBindGroup({ layout: blit.getBindGroupLayout(0), entries: [{ binding: 0, resource: v }] }); presentGroups.set(v, bg); return bg; })());
        pass.draw(3); pass.end();
      } else {
        // (as light: both sRGB views, where the frame's format and the canvas's have one)
        const light = !!(SRGB[raw] && canvasLight), from = light ? view(r, { format: SRGB[raw], dim: '2d' }) : v, to = light ? canvasLight : canvasFormat;
        const tx = areaTaps(W / cw), ty = areaTaps(H / ch), pk = `${tx}x${ty}/${to}`;
        let pl = areaPipes.get(pk);
        if (!pl) { const m = areaModule(tx, ty); areaPipes.set(pk, pl = device.createRenderPipeline({ layout: 'auto', vertex: { module: m, entryPoint: 'vs' }, fragment: { module: m, entryPoint: 'fs', targets: [{ format: to }] }, primitive: { topology: 'triangle-list' } })); }
        areaUniform ??= device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
        const key = `${W}x${H}>${cw}x${ch}`;
        if (key !== areaKey) { areaKey = key; device.queue.writeBuffer(areaUniform, 0, new Float32Array([W, H, cw, ch])); stats.present = { frame: [W, H], canvas: [cw, ch], samples: [tx, ty], light }; }
        let groups = areaGroups.get(from); if (!groups) areaGroups.set(from, groups = new Map());
        let bg = groups.get(pl); if (!bg) groups.set(pl, bg = device.createBindGroup({ layout: pl.getBindGroupLayout(0), entries: [{ binding: 0, resource: from }, { binding: 1, resource: areaSampler }, { binding: 2, resource: { buffer: areaUniform } }] }));
        const pass = enc.beginRenderPass({ colorAttachments: [{ view: ctx.getCurrentTexture().createView(light ? { format: canvasLight } : undefined), loadOp: 'clear', clearValue: [0, 0, 0, 1], storeOp: 'store' }] });
        pass.setPipeline(pl); pass.setBindGroup(0, bg); pass.draw(3); pass.end();
      }
      let rb = null, pitch = 0;
      let rbFormat = r.format;
      if (onFrame && (keepAll || capturing < 3) && !r.format.startsWith('bc')) {
        pitch = Math.ceil(W * 4 / 256) * 256;
        rb = device.createBuffer({ size: pitch * H, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
        let src = r.gpu;
        if (!/^(rgba8|bgra8)unorm/.test(r.format)) {
          src = device.createTexture({ size: { width: W, height: H }, format: 'rgba8unorm', usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
          const p8 = enc.beginRenderPass({ colorAttachments: [{ view: src.createView(), loadOp: 'clear', clearValue: [0, 0, 0, 1], storeOp: 'store' }] });
          p8.setPipeline(blit8); p8.setBindGroup(0, device.createBindGroup({ layout: blit8.getBindGroupLayout(0), entries: [{ binding: 0, resource: view(r, { format: r.format, dim: '2d' }) }] })); p8.draw(3); p8.end();
          rbFormat = 'rgba8unorm'; const t = src; workDone().then(() => t.destroy());
        }
        enc.copyTextureToBuffer({ texture: src }, { buffer: rb, bytesPerRow: pitch }, { width: W, height: H });
      }
      joined.send('present'); sending.submit([enc.finish()]); joined.send('present');   // (alone: what is refused before it does not take the picture along)
      if (rb) {
        capturing++;
        const t = performance.now(), n = presents;
        const read = mapped(rb).then((there) => {
          if (!there) { capturing--; return; }
          const src = new Uint8Array(rb.getMappedRange()), px = new Uint8Array(W * H * 4);
          for (let y = 0; y < H; y++) px.set(src.subarray(y * pitch, y * pitch + W * 4), y * W * 4);
          rb.unmap(); rb.destroy(); capturing--;
          onFrame({ index: n, time: t, width: W, height: H, format: rbFormat, pixels: px });
        }).finally(() => inflight.delete(read));
        inflight.add(read);
      }
    }
    presents++; stats.presents = presents; probe?.present(presents); scan?.present(presents); book.present();
    if (large && presents - largeAt > 64) { large.destroy(); large = null; }
    for (const [k, s] of strips) if (presents - s.at > 64) { strips.delete(k); s.texture.destroy(); s.row.destroy(); }
    // (the time between presents, as the page sees it: how long a frame stalled while its pipelines were made)
    { const t = performance.now(), gap = lastPresent ? t - lastPresent : 0, fg = stats.frameGaps;
      stops?.present(lastPresent || null, t, { pipelines: pipeStats.made - pipeStats.compute, compute: pipeStats.compute, translated: pipeStats.translated, stored: pipeStats.stored, textures: book.stats.sum.textures }); lastPresent = t;
      if (gap > fg.longest) fg.longest = gap; if (gap > 50) fg.over50++; if (gap > 250) fg.over250++; }
    budget.present(); saveRecord(); foresee(); nextStrip();
    if (onPresent && r && r.dim !== 0) onPresent({ index: presents - 1, width: r.width, height: r.height, scale: r.scale || 1 });   // (the page's first-frame and size: the app's own pixels)
    // (the count this frame had, not the page's when the GPU is done: the page is ahead by then, about 6 presents in
    // vkQuake, and rt/gpu_ring.c's three frames in flight were about 7 against the GPU)
    counted(presents);
  }
  // (told: the last present whose end the app hears of, each once: one that failed on a lost device too, or it waits for ever)
  let told = 0;
  const counted = (n) => { told = n; return workDone().then(() => { ring.set(GPU.H_PRESENTS, n); ring.bump(); }); };
  // "shot <name>" (GPU_R_MARK): the frame presented last, read back and handed to onShot (the page saves it)
  async function mark(text) {
    const r = shown, name = text.startsWith('shot ') ? text.slice(5) : null;
    if (!name || !onShot || !r || r.dim === 0) return;
    if (r.away) broughtHome(r);
    // (the frame as it was drawn: with a render scale, that many times the app's size each way)
    const k = r.scale || 1, W = r.width * k, H = r.height * k;
    const pitch = Math.ceil(W * 4 / 256) * 256, rb = device.createBuffer({ size: pitch * H, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ }), enc = device.createCommandEncoder();
    enc.copyTextureToBuffer({ texture: r.gpu }, { buffer: rb, bytesPerRow: pitch }, { width: W, height: H });
    sending.submit([enc.finish()]);
    if (!await answered(mapped(rb))) return;
    const src = new Uint8Array(rb.getMappedRange()), px = new Uint8Array(W * H * 4);
    for (let y = 0; y < H; y++) px.set(src.subarray(y * pitch, y * pitch + W * 4), y * W * 4);
    rb.unmap(); rb.destroy();
    // (Unreal's frames on Direct3D 12 have 10 bits a colour: a picture has 8)
    const ten = r.format === 'rgb10a2unorm'; if (ten) { const w = new Uint32Array(px.buffer); for (let i = 0; i < w.length; i++) { const v = w[i]; w[i] = (v & 1023) >> 2 | (v >> 12 & 255) << 8 | (v >> 22 & 255) << 16 | 0xff000000; } }
    await onShot({ name, index: presents - 1, width: W, height: H, format: ten ? 'rgba8unorm' : r.format, pixels: px });
    scan?.marked?.(name, presents);   // (apart.js: the frame after it)
  }

  // ---- the ring ----
  const record = async (op, at, n) => {
    switch (op) {
    case GPU.R_RESOURCE: createResource(words(g, at, Math.min(n >> 2, 15))); break;
    case GPU.R_DESTROY: { const r = res.get(g.u32[at / 4]); if (r) { res.delete(r.id); r.gone = true; goneCount++; if (++dead >= DEAD_KEPT) { resEpoch++; dead = 0; } book.destroyed(r); if (r.dim === 0 && r.va) { vas.remove(r.va, r); for (const b of rays?.gone(r.va, r.size ?? r.gpu?.size ?? 0) ?? []) sending.end({ gpu: b }); } r.retired = explicit.retire(r); sending.end(r); } break; }   // (retired: explicit.js destroys its own once it is submitted)
    case GPU.R_RAYS_END: for (const b of rays?.end(u64(g.u32[at / 4], g.u32[at / 4 + 1])) ?? []) sending.end({ gpu: b }); break;
    case GPU.R_ROOTSIG: { const id = g.u32[at / 4], len = g.u32[at / 4 + 1]; rootsigs.set(id, parseRootSignature(g.copy(at + 8, len))); break; }
    case GPU.R_PSO: createPSO(at, n); { const p = psos.get(g.u32[at / 4]); if (p && !rootsigs.get(p.rootId) && p.vsBytes && !p.spirv) { p.rootId = -p.id; rootsigs.set(p.rootId, parseRootSignature(p.vsBytes)); } if (p) delete p.vsBytes; } break;
    case GPU.R_EXECUTE: try { await execute(at + 4, n - 4); } finally { broughtHome = homeNow; } break;
    case GPU.R_SUBMIT: book.submit(); break;
    case GPU.R_SHADER_MADE: shaderMade(at); break;
    case GPU.R_RAYS_PIPELINE: raysPipes.make(at); break;
    case GPU.R_SIGNAL: {
      const fence = g.addr(g.u32[at / 4], g.u32[at / 4 + 3]), v = BigInt(g.u32[at / 4 + 1]) | BigInt(g.u32[at / 4 + 2]) << 32n, wait = pending; pending = []; if (!(signalled.get(fence) >= v)) signalled.set(fence, v);
      const done = workDone(), set = () => { g.refresh(); g.dv.setBigUint64(fence + GPU.FENCE_VALUE, v, true); ring.bump(); };
      if (!wait.length && !waiting && early.size < EARLY) { set(); const d = done.then(() => early.delete(d)); early.add(d); stats.earlySignals = (stats.earlySignals || 0) + 1; }
      else { waiting++; coming.set(fence, v); behind = Promise.all([behind, done, ...wait]).then(() => { set(); waiting--; if (coming.get(fence) === v) coming.delete(fence); }); }
      break;
    }
    case GPU.R_WAIT: { const fence = g.addr(g.u32[at / 4], g.u32[at / 4 + 3]), v = BigInt(g.u32[at / 4 + 1]) | BigInt(g.u32[at / 4 + 2]) << 32n; if (!(signalled.get(fence) >= v)) book.waited(); while (g.u64(fence + GPU.FENCE_VALUE) < v && !(coming.get(fence) >= v)) await answered(ring.waitEpoch()); break; }
    case GPU.R_PRESENT: { const n = presents + 1; try { explicit.flush(); nextGroups(); const many = stats.segments - segmentsThen > MANY_LISTS; sending.stats.after = many ? 0 : AFTER; joined.join(many && !cuts(stats.pieces, presents + 1)); if (!device.queue.writeBuffers) counts.atMost = many && device.answersDue || GPU.ANSWERS_DUE; segmentsThen = stats.segments; times.presented(); await present(words(g, at, 4)); } catch (e) { if (told < n && await gone()) counted(presents = n); throw e; } break; }
    case GPU.R_MARK: explicit.flush(); await mark(new TextDecoder().decode(g.copy(at, n)).replace(/\0+$/, '')); break;
    default: break;
    }
  };
  // (an explicit record, a draw above all, goes straight to explicit.js: it gives a promise only when it must finish
  // before the next, so a draw costs no promise)
  if (before) log('gpu: the draws and the ring\'s reader as before (SW_GPU_DRAWS=before)');
  const handle = (op, at, n) => (isExplicit(op) ? explicit.handle(op, at) : record(op, at, n));
  const handler = before ? async (op, at, n) => { await handle(op, at, n); } : handle;
  ring.run(capture ? capture.wrap(handler) : handler, before);
  return stats;
}
