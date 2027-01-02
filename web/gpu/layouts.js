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
const VERTEX = 1, FRAGMENT = 2, COMPUTE = 4;   // (GPUShaderStage)

// Whose pipelines get one: those of Direct3D 11's and 12's shaders, DXBC and DXIL. Vulkan's are not asked: they keep 'auto'.
// (a constant buffer is an array of vec4<u32> in the first, of vec4<f32> in the second: dxil-spirv)
const CONSTANTS = /^array<vec4<[uf]32>, (\d+)>$/;
// (Direct3D 11's front end, told by the pipeline state's id: rt/d3d12_cmd.h)
export const ofDirect3D11 = (id) => id >= GPU.ID_D3D11 && id < GPU.ID_VULKAN;

// the textures of a module's WGSL that it reads through a sampler, as `group/binding`, each with those of its samplers
export function sampledIn(code) {
  const at = new Map(), out = new Map();
  for (const m of code.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var\s+(\w+)\s*:\s*(?:texture_|sampler)/g)) at.set(m[3], `${m[1]}/${m[2]}`);
  if (at.size) for (const m of code.matchAll(/\btexture(?:Sample|Gather)\w*\(\s*(?:\d+u?\s*,\s*)?(\w+)\s*,\s*(\w+)/g)) {
    const k = at.get(m[1]), s = at.get(m[2]); if (!k) continue;
    const l = out.get(k) ?? []; if (s && !l.includes(s)) l.push(s); out.set(k, l);
  }
  return out;
}

// the textures of a translation's WGSL, as `group/binding`, of which every textureLoad takes the first component alone
// (dxbc2wgsl.js writes one load a statement: `{ let q1 = ...textureLoad(t0, ...)...; r1.x = q1.x; }`; any other form counts
// as taking all four). A depth texture bound as one of floats has only that component: WebGPU leaves the others open
export function firstOnly(code) {
  const at = new Map(), out = new Set(), more = new Set();
  for (const m of code.matchAll(/@group\((\d+)\) @binding\((\d+)\)\s*var\s+(\w+)\s*:\s*texture_2d(?:_array)?<f32>/g)) at.set(m[3], `${m[1]}/${m[2]}`);
  if (at.size) for (const m of code.matchAll(/^.*\btextureLoad\(.*$/gm)) {
    const line = m[0], loads = Array.from(line.matchAll(/\btextureLoad\(\s*(\w+)/g)), keys = loads.map((x) => at.get(x[1])).filter(Boolean); if (!keys.length) continue;
    let end = loads[0].index + 'textureLoad('.length; for (let deep = 1; deep && end < line.length; end++) deep += line[end] === '(' ? 1 : line[end] === ')' ? -1 : 0;
    const q = /^\s*\{ let (q\d+) = /.exec(line)?.[1], from = /^\)\.([xyzw]{4})\b/.exec(line.slice(end))?.[1] ?? 'xyzw';
    const taken = q ? Array.from(line.slice(end).matchAll(new RegExp(`\\b${q}\\b(?:\\.([xyzw])\\b)?`, 'g')), (x) => x[1]) : [];
    const first = loads.length === 1 && taken.length > 0 && taken.every((c) => c && from['xyzw'.indexOf(c)] === 'x');
    for (const k of keys) (first ? out : more).add(k);
  }
  for (const k of more) out.delete(k);
  return out;
}

// the samplers, as `group/binding`, that some stage uses with a texture WebGPU cannot filter (whole numbers, gathered
// from; a depth texture): WebGPU takes no filtering sampler there, in its own layouts either
export function nearestIn(stages) {
  const out = new Set();
  for (const st of stages) if (st.through) for (const [k, samplers] of st.through) if (!/<f32>$/.test(st.types?.[k] ?? '<f32>')) for (const s of samplers) if (st.types?.[s] === 'sampler') out.add(s);   // (not a comparison one)
  return out;
}

// one binding as a layout's entry, without its stage (null: not one this file makes). stored: a constant buffer the
// shader reads as a storage buffer (storedOf)
export function entryOf(b, type, sampled, stored = false) {
  const binding = b.binding;
  if (b.kind === 'cbv') { const m = CONSTANTS.exec(type); return m && { binding, buffer: { type: stored ? 'read-only-storage' : 'uniform', hasDynamicOffset: true, minBindingSize: 16 * m[1] } }; }
  if (b.kind === 'sampler') return type === 'sampler' ? { binding, sampler: { type: 'filtering' } } : type === 'sampler_comparison' ? { binding, sampler: { type: 'comparison' } } : null;
  if (b.kind === 'vertices' || b.kind === 'indices') return { binding, buffer: { type: 'read-only-storage' } };   // (dxbc2wgsl.js readingVertices)
  if (b.kind === 'srvfirst' || b.kind === 'uavfirst') return { binding, buffer: { type: 'uniform', minBindingSize: 16 } };   // (where a view starts: dxbc2wgsl.js viewsAnywhere)
  if (b.kind === 'asked') return { binding, buffer: { type: 'uniform', hasDynamicOffset: true, minBindingSize: 16 } };   // (the groups an indirect dispatch was asked for: wide.js)
  if (b.kind === 'places') return { binding, buffer: { type: 'uniform', minBindingSize: 16 * /^array<vec4<u32>, (\d+)>$/.exec(type)[1] } };   // (where the views of typed buffers begin: dxbc2wgsl.js PLACES)
  if (b.kind === 'uav' || b.kind === 'uavsize') {
    if (type === 'vec4<u32>') return { binding, buffer: { type: 'uniform', minBindingSize: 16 } };   // (a texture's size: dxbc2wgsl.js texelWords)
    if (type.startsWith('array<')) return { binding, buffer: { type: 'storage' } };
    const t = /^texture_storage_(1d|2d_array|2d|3d)<(\w+), (read|write|read_write|atomic)>$/.exec(type);
    return t && { binding, storageTexture: { access: { read: 'read-only', write: 'write-only', read_write: 'read-write', atomic: 'atomic' }[t[3]], format: t[2], viewDimension: DIM[t[1]] } };
  }
  if (b.kind !== 'srv' && b.kind !== 'depth') return null;   // (depth: the pass's own, backend.js earlyDepth)
  if (type === 'acceleration_structure') return { binding, accelerationStructure: {} };   // (the native host's)
  const u = /^array<vec4<u32>, (\d+)>$/.exec(type); if (u) return { binding, buffer: { type: 'uniform', minBindingSize: 16 * u[1] } };   // (dxbc2wgsl.js MAX_STORAGE)
  if (type.startsWith('array<')) return { binding, buffer: { type: 'read-only-storage' } };
  const m = /^texture_(depth_)?(multisampled_)?(1d|2d_array|2d|3d|cube_array|cube)(?:<(\w+)>)?$/.exec(type); if (!m) return null;
  const sampleType = m[1] ? 'depth' : m[4] === 'u32' ? 'uint' : m[4] === 'i32' ? 'sint' : sampled && !m[2] ? 'float' : 'unfilterable-float';
  return { binding, texture: { sampleType, viewDimension: DIM[m[3]], multisampled: !!m[2] } };
}

// A device allows some uniform buffers at dynamic offsets in a pipeline (max: 10 in Chrome on a Mac), and some storage
// buffers besides (maxStored: 8). Shadow of the Tomb Raider's materials read up to 16 constant buffers. Those over `max`
// are read as storage buffers: which, by stage, as lists of their bindings, '' for none. The largest are taken, then
// those at the lowest binding. Of each stage at most `perStage` storage buffers, its own with them. null: it cannot be so.
// apart: the pixel shader's bindings move up, and none is the vertex shader's
export function storedOf(stages, apart, max, maxStored, perStage) {
  const all = new Map(), room = stages.map((st) => perStage - st.info.resources.filter((b) => b.kind !== 'cbv' && b.kind !== 'places' && /^array</.test(st.types?.[`${b.group}/${b.binding}`] ?? '')).length);
  stages.forEach((st, s) => { for (const b of st.info.resources) if (b.kind === 'cbv') {
    const key = apart ? `${s}/${b.binding}` : `${b.binding}`, n = +CONSTANTS.exec(st.types?.[`${b.group}/${b.binding}`] ?? '')?.[1]; if (!n) return;
    const e = all.get(key); if (e) { e.n = Math.max(e.n, n); e.at.push(s); } else all.set(key, { n, at: [s], binding: b.binding, order: all.size });
  } });
  let over = all.size - max; if (over <= 0 || over > maxStored) return null;
  const lists = stages.map(() => []);
  for (const e of [...all.values()].sort((a, b) => b.n - a.n || a.order - b.order)) {
    if (!over) break; if (e.at.some((s) => room[s] <= 0)) continue;
    for (const s of e.at) { room[s]--; lists[s].push(e.binding); } over--;
  }
  return over ? null : lists.map((l) => l.sort((a, b) => a - b).join(','));
}

// The groups of a pipeline of these stages (vertex, then pixel; or a compute shader alone), each a list of entries;
// null: 'auto' is taken, as the shaders read no constant buffer, more than the device allows at dynamic offsets (max
// uniform and maxStored storage ones), or something else than constant buffers, textures, buffers and samplers (or its
// vertex shader writes)
export function groupsOf(stages, max, maxStored = 0, compute = false) {
  const groups = [], nearest = nearestIn(stages); let constants = 0, stored = 0;
  for (let s = 0; s < stages.length; s++) for (const b of stages[s].info.resources) {
    if (!compute && !s && b.kind.startsWith('uav')) return null;   // (WebGPU lets a vertex shader write nothing)
    const key = `${b.group}/${b.binding}`, asStored = b.kind === 'cbv' && !!stages[s].stored?.has(b.binding), e = entryOf(b, stages[s].types?.[key] ?? '', !!stages[s].through?.has(key), asStored); if (!e) return null;
    e.visibility = compute ? COMPUTE : s ? FRAGMENT : VERTEX; if (e.sampler?.type === 'filtering' && nearest.has(key)) e.sampler.type = 'non-filtering';
    const list = groups[b.group] ??= [], had = list.find((x) => x.binding === e.binding);
    if (!had) { list.push(e); if (asStored) stored++; else if (b.kind === 'cbv' || b.kind === 'asked') constants++; continue; }
    // (both stages read it: the larger size, and filtered when one of them filters)
    had.visibility |= e.visibility;
    if (had.buffer?.hasDynamicOffset && e.buffer?.hasDynamicOffset && had.buffer.type === e.buffer.type) had.buffer.minBindingSize = Math.max(had.buffer.minBindingSize, e.buffer.minBindingSize);
    else if (had.texture && e.texture && had.texture.viewDimension === e.texture.viewDimension && /float/.test(had.texture.sampleType) && /float/.test(e.texture.sampleType)) { if (e.texture.sampleType === 'float') had.texture.sampleType = 'float'; }
    else if (JSON.stringify({ ...had, visibility: 0 }) !== JSON.stringify({ ...e, visibility: 0 })) return null;
  }
  if (!constants || constants > max || stored > maxStored) return null;
  for (const l of groups) if (l) { l.sort((a, b) => a.binding - b.binding); if (l.some((e) => e.buffer?.hasDynamicOffset) && !l.every((e) => e.buffer?.hasDynamicOffset)) return null; }
  return groups;
}

// The device's layouts, each made once: pipelines whose groups have the same entries share them, and so share bind groups
export function pipelineLayouts(device) {
  const groups = new Map(), made = new Map(), max = device.limits.maxDynamicUniformBuffersPerPipelineLayout, maxStored = device.limits.maxDynamicStorageBuffersPerPipelineLayout ?? 0;
  // (own, auto: pipelines by their layout; stored: those of them with constant buffers read as storage buffers; groups: the groups' layouts; set: draws with one, made: bind groups made for those)
  const stats = { own: 0, stored: 0, auto: 0, groups: 0, set: 0, made: 0 };
  const group = (entries) => { const k = JSON.stringify(entries); let l = groups.get(k); if (!l) { groups.set(k, l = device.createBindGroupLayout({ entries })); stats.groups++; } return l; };
  const of = (stages, compute = false) => {
    const g = groupsOf(stages, max, maxStored, compute); if (!g) { stats.auto++; return null; }
    stats.own++; if (stages.some((st) => st.stored?.size)) stats.stored++;
    const k = JSON.stringify(g); let l = made.get(k);
    if (!l) {
      const ls = Array.from(g, (e) => group(e ?? []));
      made.set(k, l = { groups: ls, sizes: new Map(g.flatMap((e, i) => (e ?? []).filter((x) => x.buffer?.hasDynamicOffset).map((x) => [`${i}/${x.binding}`, x.buffer.minBindingSize]))), pipeline: device.createPipelineLayout({ bindGroupLayouts: ls }) });
    }
    return l;
  };
  // the page's line at the end ('': no pipeline asked for one)
  const line = () => (stats.own + stats.auto ? `gpu constants: ${stats.own} pipelines with a layout of their own, at most ${max} constant buffers each${stats.stored ? ` (${stats.stored} with up to ${maxStored} more, read as storage buffers)` : ''}, ${stats.auto} with WebGPU's; ${stats.made} bind groups of constants made for ${stats.set} draws` : '');
  // the constant buffers a vertex and a pixel shader read as storage buffers: storedOf
  const stored = (stages, apart) => storedOf(stages, apart, max, maxStored, device.limits.maxStorageBuffersPerShaderStage ?? 8);
  return { of, stored, stats, line };
}
