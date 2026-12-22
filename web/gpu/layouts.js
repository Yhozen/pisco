// SPDX-License-Identifier: GPL-2.0-or-later
// A pipeline layout of our own for a pipeline whose shaders read constant buffers: those at dynamic offsets, so that a
// draw whose constants moved inside their buffer gives their new place with the group it has, and no bind group is made
// (docs/rendering.md#constants). With WebGPU's 'auto' layout, which has no dynamic offsets, a game that writes its
// constants to a new place for each draw needs a bind group for each.
//
// The entries are worked out from the translation's WGSL, as 'auto' does: the same for the same shaders in every run,
// so a pipeline's key (pipelines.js) need not say them. Pure: tests/pipelines.mjs checks it without a GPU.
import { GPU } from './cmd.gen.js';

const DIM = { '1d': '1d', '2d': '2d', '2d_array': '2d-array', '3d': '3d', cube: 'cube', cube_array: 'cube-array' };
const VERTEX = 1, FRAGMENT = 2;   // (GPUShaderStage)

// Whose pipelines get one: those of Direct3D 11's front end, by the pipeline state's id (rt/d3d12_cmd.h). Direct3D 12's
// and Vulkan's keep 'auto' whatever their shaders are
export const ofDirect3D11 = (id) => id >= GPU.ID_D3D11 && id < GPU.ID_VULKAN;

// the bindings of a module's WGSL: by `group/binding`, the type; and of the textures, those read through a sampler
export function sampledIn(code) {
  const at = new Map(), out = new Set();
  for (const m of code.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var\s+(\w+)\s*:\s*texture_/g)) at.set(m[3], `${m[1]}/${m[2]}`);
  if (at.size) for (const m of code.matchAll(/\btexture(?:Sample|Gather)\w*\(\s*(?:\d+u?\s*,\s*)?(\w+)/g)) { const k = at.get(m[1]); if (k) out.add(k); }
  return out;
}

// one binding as a layout's entry, without its stage (null: not one this file makes)
export function entryOf(b, type, sampled) {
  const binding = b.binding;
  if (b.kind === 'cbv') { const m = /^array<vec4<u32>, (\d+)>$/.exec(type); return m && { binding, buffer: { type: 'uniform', hasDynamicOffset: true, minBindingSize: 16 * m[1] } }; }
  if (b.kind === 'sampler') return type === 'sampler' ? { binding, sampler: { type: 'filtering' } } : type === 'sampler_comparison' ? { binding, sampler: { type: 'comparison' } } : null;
  if (b.kind !== 'srv') return null;
  const u = /^array<vec4<u32>, (\d+)>$/.exec(type); if (u) return { binding, buffer: { type: 'uniform', minBindingSize: 16 * u[1] } };   // (dxbc2wgsl.js MAX_STORAGE)
  if (type.startsWith('array<')) return { binding, buffer: { type: 'read-only-storage' } };
  const m = /^texture_(depth_)?(multisampled_)?(1d|2d_array|2d|3d|cube_array|cube)(?:<(\w+)>)?$/.exec(type); if (!m) return null;
  const sampleType = m[1] ? 'depth' : m[4] === 'u32' ? 'uint' : m[4] === 'i32' ? 'sint' : sampled && !m[2] ? 'float' : 'unfilterable-float';
  return { binding, texture: { sampleType, viewDimension: DIM[m[3]], multisampled: !!m[2] } };
}

// The groups of a pipeline of these stages (vertex, then pixel), each a list of entries; null: 'auto' is taken, as the
// shaders read no constant buffer, more than `max` of them (what the device allows at dynamic offsets), or something
// else than constant buffers, textures, buffers read only and samplers
export function groupsOf(stages, max) {
  const groups = []; let constants = 0;
  for (let s = 0; s < stages.length; s++) for (const b of stages[s].info.resources) {
    const key = `${b.group}/${b.binding}`, e = entryOf(b, stages[s].types?.[key] ?? '', !!stages[s].through?.has(key)); if (!e) return null;
    e.visibility = s ? FRAGMENT : VERTEX;
    const list = groups[b.group] ??= [], had = list.find((x) => x.binding === e.binding);
    if (!had) { list.push(e); if (b.kind === 'cbv') constants++; continue; }
    // (both stages read it: the larger size, and filtered when one of them filters)
    had.visibility |= e.visibility;
    if (had.buffer?.hasDynamicOffset && e.buffer?.hasDynamicOffset) had.buffer.minBindingSize = Math.max(had.buffer.minBindingSize, e.buffer.minBindingSize);
    else if (had.texture && e.texture && had.texture.viewDimension === e.texture.viewDimension && /float/.test(had.texture.sampleType) && /float/.test(e.texture.sampleType)) { if (e.texture.sampleType === 'float') had.texture.sampleType = 'float'; }
    else if (JSON.stringify({ ...had, visibility: 0 }) !== JSON.stringify({ ...e, visibility: 0 })) return null;
  }
  if (!constants || constants > max) return null;
  for (const l of groups) if (l) { l.sort((a, b) => a.binding - b.binding); if (l.some((e) => e.buffer?.hasDynamicOffset) && !l.every((e) => e.buffer?.hasDynamicOffset)) return null; }
  return groups;
}

// The device's layouts, each made once: pipelines whose groups have the same entries share them, and so share bind groups
export function pipelineLayouts(device) {
  const groups = new Map(), made = new Map(), max = device.limits.maxDynamicUniformBuffersPerPipelineLayout;
  // (own, auto: pipelines by their layout; groups: the groups' layouts; set: draws with one, made: bind groups made for those)
  const stats = { own: 0, auto: 0, groups: 0, set: 0, made: 0 };
  const group = (entries) => { const k = JSON.stringify(entries); let l = groups.get(k); if (!l) { groups.set(k, l = device.createBindGroupLayout({ entries })); stats.groups++; } return l; };
  const of = (stages) => {
    const g = groupsOf(stages, max); if (!g) { stats.auto++; return null; }
    stats.own++;
    const k = JSON.stringify(g); let l = made.get(k);
    if (!l) {
      const ls = Array.from(g, (e) => group(e ?? []));
      made.set(k, l = { groups: ls, sizes: new Map(g.flatMap((e, i) => (e ?? []).filter((x) => x.buffer?.hasDynamicOffset).map((x) => [`${i}/${x.binding}`, x.buffer.minBindingSize]))), pipeline: device.createPipelineLayout({ bindGroupLayouts: ls }) });
    }
    return l;
  };
  // the page's line at the end ('': no pipeline asked for one)
  const line = () => (stats.own + stats.auto ? `gpu constants: ${stats.own} pipelines with a layout of their own, at most ${max} constant buffers each, ${stats.auto} with WebGPU's; ${stats.made} bind groups of constants made for ${stats.set} draws` : '');
  return { of, stats, line };
}
