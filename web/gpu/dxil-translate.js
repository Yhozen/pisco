// SPDX-License-Identifier: GPL-2.0-or-later
// A shader of Direct3D 12's (DXIL) to WGSL and what the back end is told of it, the steps in their order: dxil-spirv, what
// dxil-prep.js does to its SPIR-V, naga, what dxil-prep.js does to its WGSL, and naga again, which must read that. Before a
// run tools/shader-prep.mjs does it with its command line tools. While an app runs the native host does (native-host.mjs), with the
// same tools in its add-on: an app makes shaders nobody has seen before, and a draw or a dispatch without its shader is left out.
//
// tools, each may give a promise:
//   spirv(container, entry)  dxil2spv's { bytes, json }; entry: a shader of a library
//   spirvNow                 the same at once
//   wgsl(bytes)              naga's WGSL of a SPIR-V module
//   check(text)              naga reads it: it throws what is wrong
import { rewriteDxil, finishDxil } from './dxil-prep.js'; import { passedOnDxil } from './dxil-geometry.js';
import { isPacked, unpack } from './rays-state.js'; import { joinPacked } from './rays-join.js';

// (a container with nothing in it: a compute shader made of several has none of its own)
const nothing = () => { const b = new Uint8Array(32), v = new DataView(b.buffer); b.set([0x44, 0x58, 0x42, 0x43]); v.setUint32(24, 32, true); return b; };

// bytes: a container, or a raytracing pipeline (rays-state.js); geometry: the geometry shader's container of a pair, when bytes
// are its vertex shader's
export async function translateDxil(bytes, geometry, tools) {
  const rays = isPacked(bytes), container = rays ? nothing() : bytes;
  // (a geometry shader: one that passes its triangle on, else one that makes triangles, in its vertex shader's module)
  let passed = null, makes = null;
  if (geometry) {
    const g = await tools.spirv(geometry); try { passed = passedOnDxil(g.bytes, geometry); } catch { passed = null; }
    if (!passed) { const r = rewriteDxil(g.bytes, g.json, geometry); makes = finishDxil(await tools.wgsl(r.bytes), r.made); }
  }
  const module = rays ? joinPacked(unpack(bytes), tools.spirvNow) : await tools.spirv(bytes);
  const r = rewriteDxil(module.bytes, module.json, container, passed), done = finishDxil(await tools.wgsl(r.bytes), r.made, makes);
  await tools.check(done.wgsl); return { code: done.wgsl, info: done.info };
}
