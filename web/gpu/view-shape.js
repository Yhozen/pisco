// SPDX-License-Identifier: GPL-2.0-or-later
// Whether a view can serve what a shader declares (docs/spec/shaders.md#a-view-of-another-shape). Direct3D lets a draw
// run whose shader declares a cube where a 2D texture is bound (a slot left as another pass set it) and says only that
// what is read is undefined. WebGPU refuses the view, with it the bind group, and with that the whole command list.
//   t: the texture (dim 1, 2 or 3; width, height, depth: its layers; mips, samples)
//   want: the dimension the shader declares, as WebGPU names it; slice, slices: the view's layers (0: all from slice)
// -> { slices, why: '' }, the layers to view (widened: more than the view has), or { why }, what is wrong
import { GPU } from './cmd.gen.js';
import { elementBytes } from './dxbc2wgsl.js';
const TEXTURE = { '1d': 1, '3d': 3 };
export function viewShape(t, want, multisampled, mip, slice, slices) {
  if (t.dim !== (TEXTURE[want] ?? 2)) return { why: `a ${t.dim}D texture` };
  if ((t.samples > 1) !== multisampled) return { why: t.samples > 1 ? 'a multisampled texture' : 'a texture of one sample' };
  if (mip >= t.mips) return { why: `level ${mip} of ${t.mips}` };
  if (want === '3d') return { slices: 1, why: '' };
  const layers = t.depth - slice; if (layers < 1) return { why: `layer ${slice} of ${t.depth}` };
  if (want === '1d' || want === '2d') return { slices: 1, why: '' };
  const n = Math.min(slices || layers, layers); if (want === '2d-array') return { slices: n, why: '' };
  // a cube: the 6 layers from the first one, also where the view has fewer and the texture has them
  if (layers < 6 || t.width !== t.height) return { why: `a texture of ${t.width}x${t.height} with ${layers} layer${layers > 1 ? 's' : ''}` };
  return { slices: want === 'cube' ? 6 : Math.max(6, n - n % 6), why: '', widened: n < 6 };
}
// a buffer's view, from its descriptor's words (rt/d3d12_cmd.h): the byte its first element is at (e: an element's bytes)
export const viewFrom = (d, e = elementBytes(d)) => d[4] * e + (d[7] >>> GPU.VIEW_REST_SHIFT);
// whether a texture's format gives the numbers a shader's type wants: 'f32' floats, 'u32' and 'i32' integers (a depth
// texture's type has none)
export const numbersOf = (format) => (format.endsWith('uint') || format === 'stencil8' ? 'u32' : format.endsWith('sint') ? 'i32' : 'f32');
export function wrongNumbers(type, format) {
  const w = /<([fui]32)>/.exec(type)?.[1]; return !!w && w !== numbersOf(format);
}
