// SPDX-License-Identifier: GPL-2.0-or-later
// SPIR-V modules (Vulkan's shaders) as the GPU back ends (backend.js in the page, null.js in Node) and
// tools/shader-prep.mjs see them: what one is, its digest, and where one found inside any file ends.
// A module has no digest of its own (its bytes 4 to 20 are its version, generator, bound and schema), so its digest is
// the first 16 bytes of the SHA-256 of the module's bytes, in hex (32 characters, as long as a DXBC container's). The
// build names a module's translation by it (shaders/<digest>.wgsl and .json), and a back end looks it up the same way
// from the bytes a pipeline state record carries (rt/d3d12_cmd.h, GPU_R_PSO). Synchronous (web/sha256.mjs): a record
// is read without waiting for crypto.subtle.
import { sha256 } from '../sha256.mjs';
import { GPU } from './cmd.gen.js';

export const SPIRV_MAGIC = 0x07230203;
const word = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
const hex = (b) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');
// a Uint8Array that starts with a SPIR-V module (little-endian, as Vulkan takes them)
export const isSpirv = (b) => !!b && b.length >= 20 && word(b, 0) === SPIRV_MAGIC;
export const spirvDigest = (b) => sha256(b).slice(0, 32);
// any shader blob's digest: a SPIR-V module's as above, a DXBC container's its own (bytes 4 to 20)
export const shaderDigest = (b) => (isSpirv(b) ? spirvDigest(b) : hex(b.subarray(4, 20)));

// OpEntryPoint's execution models, by the names the translations' JSON and the census use
export const MODELS = { 0: 'vertex', 1: 'tess-control', 2: 'tess-evaluation', 3: 'geometry', 4: 'fragment', 5: 'compute', 6: 'kernel',
  5267: 'task', 5268: 'mesh', 5313: 'ray', 5314: 'ray', 5315: 'ray', 5316: 'ray', 5317: 'ray', 5318: 'ray', 5364: 'task', 5365: 'mesh' };

// A module that starts at byte `at` of `b` (a Uint8Array): its end and its entry points' models, or null when the bytes
// there are not one. SPIR-V says no size, so the header is checked (version 1.0 to 1.6, bound below 2^22, schema 0;
// the first instruction an OpCapability) and the instructions are walked: the module ends after its last
// OpFunctionEnd (with the non-semantic OpExtInst that may follow it). The walk stops at a word count of 0, at an
// instruction past the bytes, or at the next module's magic.
export function spirvEnd(b, at = 0) {
  if (at + 20 > b.length || word(b, at) !== SPIRV_MAGIC) return null;
  const version = word(b, at + 4);
  if (version < 0x10000 || version > 0x10600 || (version & 0xFF0000FF) || word(b, at + 12) >= 1 << 22 || word(b, at + 16) !== 0) return null;
  if ((word(b, at + 20) & 0xFFFF) !== 17) return null;
  let o = at + 20, end = -1; const models = [];
  while (o + 4 <= b.length) {
    const w = word(b, o), n = w >>> 16, op = w & 0xFFFF;
    if (!n || w === SPIRV_MAGIC || o + 4 * n > b.length) break;
    if (op === 15 && n >= 4) models.push(MODELS[word(b, o + 4)] || 'other');
    if (op === 56) end = o + 4;
    else if (op === 12 && end > 0 && o === end) end = o + 4 * n;
    o += 4 * n;
  }
  return end > 0 && models.length ? { end, models } : null;
}
// every module in `b`: [{at, end, models}]
export function findSpirv(b) {
  const out = [];
  for (let at = 0; at + 20 <= b.length; at++) {
    if (b[at] !== 0x03 || word(b, at) !== SPIRV_MAGIC) continue;   // (at any byte: a pack need not align them)
    const m = spirvEnd(b, at); if (!m) continue;
    out.push({ at, ...m }); at = m.end - 1;
  }
  return out;
}

// A SPIR-V pipeline state's trailer (rt/d3d12_cmd.h, GPU_PSO_SPIRV_MAGIC): at the offset and size the desc's CachedPSO
// field at `field` gives. { <desc shader slot>: { entry (null: the translation's own), spec: [[constant id, bits]] } },
// or null when there is none (a desc's CachedPSO that is not one: Direct3D 12's is the app's pointer)
export function psoTrailer(g, at, n, field) {
  g.refresh();
  const dv = new DataView(g.buf), off = Number(dv.getBigUint64(field, true)), size = Number(dv.getBigUint64(field + 8, true));
  if (!off || size < 8 || off + size > n || off % 4 || dv.getUint32(at + off, true) !== GPU.PSO_SPIRV_MAGIC) return null;
  const count = dv.getUint32(at + off + 4, true), out = {};
  if (8 + count * 4 * GPU.PSO_STAGE_WORDS > size) return null;
  for (let i = 0; i < count; i++) {
    const s = at + off + 8 + 4 * GPU.PSO_STAGE_WORDS * i, r = (k) => dv.getUint32(s + 4 * k, true);
    const name = r(1), specs = r(2), so = r(3), spec = [];
    if (so && so + 8 * specs <= n) for (let k = 0; k < specs; k++) spec.push([dv.getUint32(at + so + 8 * k, true), dv.getUint32(at + so + 8 * k + 4, true)]);
    out[r(0)] = { entry: name && name < n ? g.str(at + name) : null, spec };
  }
  return out;
}
// a specialization constant's bits as the number GPUProgrammableStage.constants takes for an override of this type
const h16 = (b) => { const e = (b >> 10) & 31, m = b & 1023, v = e === 0 ? m * 2 ** -24 : e === 31 ? (m ? NaN : Infinity) : (1024 + m) * 2 ** (e - 25); return b & 0x8000 ? -v : v; };
export function specValue(type, bits) {
  switch (type) {
  case 'f32': return new Float32Array(new Uint32Array([bits]).buffer)[0];
  case 'f16': return h16(bits & 0xFFFF);
  case 'i32': return bits | 0;
  case 'bool': return bits ? 1 : 0;
  default: return bits >>> 0;
  }
}
