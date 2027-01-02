// SPDX-License-Identifier: GPL-2.0-or-later
// A DXIL shader's translation for the device it is loaded on (backend.js). One translation serves both hosts, and it has what naga
// reads: atomics of 64 bits on words, nothing that says that it uses the operations of a wave, and the group's conditions asked for
// before a barrier (dxil-group.js).
//   forNaga(code)           the native host's device: it checks no barrier, so each thread's own condition is taken
//   forBrowser(code, info, most)  a browser's: { code, info, why }; why: the shader cannot be had there; most: how many storage
//                           buffers a stage has there; pairs: whether it has WebGPU's one atomic of 64 bits
import { ROW_TEXELS } from './dxbc2wgsl.js';
const SAME = /^fn _same\(v: u32\) -> u32 \{.*\}$/m, WAVES = /\b(?:subgroup|quad)[A-Z]\w*\(|@builtin\(subgroup_/;

export const forNaga = (code) => (code.includes('fn _same(') ? code.replace(SAME, 'fn _same(v: u32) -> u32 { return v; }').replace(/^var<workgroup> _first: u32;\n/m, '') : code);

export function forBrowser(code, info, most = 16, pairs = true, room = { uniforms: 12, dynamic: 8 }) {
  const enables = [];
  for (const r of info.resources) if (r.texels && r.wide) {
    if (!pairs) return { code, why: 'this device has no atomics of 64 bits (atomic-vec2u-min-max)' };
    const { text, why } = asPairs(code, r); if (why) return { code, why }; code = text;
    if (!enables.length) enables.push('enable atomic_vec2u_min_max;');
  }
  if (WAVES.test(code)) { enables.push('enable subgroups;'); code = code.replace(/^diagnostic\(off, derivative_uniformity\);\n/m, (x) => `${x}diagnostic(off, subgroup_uniformity);\n`); }
  ({ code, info } = throughTextures(code, info, most)); if (!info.spirv && info.stage === 'compute') { const f = foldGroups(code, info, room); ({ code, info } = f ?? { code, info }); info = { ...info, folds: !!f }; }
  return { code: enables.length ? `${enables.join('\n')}\n${code}` : code, info };
}

// More storage buffers than a stage has: some that are only read, and whose size is not asked for, are read through a texture
// (backend.js asTexture copies their view there when it changed), as Direct3D 11's shaders do it (dxbc2wgsl.js inTexture). The
// first are those the shader reads in the fewest places: the lists and tables, and not what holds a scene's geometry
function throughTextures(code, info, most) {
  const all = Array.from(code.matchAll(/^@group\((\d)\) @binding\((\d+)\) var<storage(?:, (\w+))?> (\w+): (.*);$/gm), ([line, group, binding, access, name, type]) => ({ line, group: +group, binding: +binding, name, words: { 'array<u32>': 1, 'array<vec2<u32>>': 2, 'array<vec4<u32>>': 4 }[type], read: access !== 'read_write' }));
  let over = all.length - most; if (over <= 0) return { code, info };
  const count = (text) => code.split(new RegExp(text)).length - 1;
  const can = all.filter((x) => {
    if (!x.read || !x.words) return false;
    // (a typed buffer, dxbc2wgsl.js typedBuffer: what is past its view reads zeros in the texture too. Its place in the range is in the view's override)
    x.typed = code.includes(`override ${x.name}_view: `); if (x.typed) { x.uses = count(`\\b${x.name}_load\\(`) - 1; return count(`\\b${x.name}_len\\(`) === 2 && !info.resources.some((r) => r.group === x.group && r.binding === x.binding && r.place !== undefined); }
    x.uses = count(`\\b${x.name}\\b`) - 1; return x.uses === count(`\\b${x.name}\\[`) && !new RegExp(`\\b${x.name}_`).test(code);
  }).sort((a, b) => a.uses - b.uses).slice(0, over);
  if (can.length < over) return { code, info };   // (WebGPU says how many there are)
  for (const x of can) {
    const { name, words } = x, ty = words > 1 ? `vec${words}<u32>` : 'u32', shift = { 1: 2, 2: 1, 4: 0 }[words], open = new RegExp(`\\b${name}\\[`, 'g');
    const read = (text) => { let out = '', from = 0; for (let m; open.lastIndex = from, (m = open.exec(text));) { const at = open.lastIndex; let i = at, deep = 1; for (; deep; i++) deep += text[i] === '[' ? 1 : text[i] === ']' ? -1 : 0; out += `${text.slice(from, m.index)}${name}_at(${read(text.slice(at, i - 1))})`; from = i; } return out + text.slice(from); };
    if (x.typed) code = code.replace(`arrayLength(&${name})`, `(textureDimensions(${name}).y * ${4 * ROW_TEXELS}u)`);
    code = read(code.replace(x.line, () => '\0')).replace('\0', () => `@group(${x.group}) @binding(${x.binding}) var ${name}: texture_2d<u32>;\n` +
      `fn ${name}_at(i: u32) -> ${ty} { let x = i >> ${shift}u; if (x >= ${ROW_TEXELS}u * textureDimensions(${name}).y) { return ${ty}(); } let w = textureLoad(${name}, vec2<u32>(x % ${ROW_TEXELS}u, x / ${ROW_TEXELS}u), 0); return ${{ 1: 'w[i & 3u]', 2: 'select(w.xy, w.zw, (i & 1u) != 0u)', 4: 'w' }[words]}; }`);
  }
  const moved = new Set(can.map((x) => `${x.group}/${x.binding}`));
  return { code, info: { ...info, resources: info.resources.map((r) => (moved.has(`${r.group}/${r.binding}`) ? { ...r, inTexture: true } : r)) } };
}

// A texture of 64-bit integers as a buffer of pairs, the low half first, for WebGPU's one atomic of 64 bits (atomic-vec2u-min-max). It
// keeps the larger or the smaller of two numbers, and says nothing: neither what was there nor, without an atomic load, what is there.
// A shader that only asks if what is there is less than a number, before it writes that there (r.nearest), is told that nothing is
// there yet. It then writes what it need not have written, and what is kept is the same
function asPairs(code, r) {
  const n = `u${r.binding}`, OPS = { max: 'atomicStoreMax', min: 'atomicStoreMin' };
  for (const [, w, gives] of code.matchAll(new RegExp(`^fn ${n}_(\\w+)\\([^)]*\\)( ->)?`, 'gm'))) if (!['at', 'dims'].includes(w) && (w === 'load' ? !r.nearest : !OPS[w] || gives)) return { why: `a browser has no "${w}" of 64 bits${OPS[w] ? ' that says what was there' : ''}` };
  return { text: code.replace(new RegExp(`(var<storage, read_write> ${n}: array<atomic<)u64>>;`), '$1vec2<u32>>>;').replace(new RegExp(`^fn ${n}_load\\(.*$`, 'm'), `fn ${n}_load(p: vec3<u32>) -> vec2<u32> { return vec2<u32>(); }`)
    .replace(new RegExp(`^fn ${n}_(max|min)\\(.*$`, 'gm'), (x, w) => `fn ${n}_${w}(p: vec3<u32>, v: vec2<u32>) { ${OPS[w]}(&${n}[${n}_at(p)], v); }`) };
}

// A dispatch of more groups than WebGPU has a side (65,535), which Direct3D 12's drivers run: Unreal Engine builds its field of distances
// with 160,000, Lumen has 313,456 for its rays. Such a dispatch is folded, into `w` groups a row and as many rows as it takes (web/gpu/wide.js). The
// shader is told what the app asked for, x, y, z and w, in a uniform, and works out its group's and its thread's numbers from that; the groups past
// the last end at once. Where nothing is folded w is 0. The uniform stands beside the constant buffers, at a dynamic offset (layouts.js), so it costs a
// dispatch no call. (Not num_workgroups: Chrome copies the arguments of each indirect dispatch whose shader asks for it, 25 us of the GPU's time in
// Gothic 1 Remake's camp where such a dispatch took 2.) A shader that asks how many groups there are is told what the app asked too.
// room: { uniforms, dynamic }, how many uniform buffers a stage has, and how many of them at dynamic offsets. null: no room for one more, or no such entry point
export const ASKED = { group: 0, binding: 990 };
function foldGroups(code, info, room) {
  const main = /^(@compute[^\n]*\n)fn main\((.*)\) \{\n([^]*?)^\}\n/m.exec(code), size = /@workgroup_size\((\d+), (\d+), (\d+)\)/.exec(main?.[1] ?? ''); if (!size) return null;
  if (code.split('var<uniform>').length > room.uniforms || info.resources.filter((b) => b.kind === 'cbv').length >= room.dynamic) return null;
  const named = (what) => new RegExp(`@builtin\\(${what}\\) (\\w+)`).exec(main[2])?.[1], group = named('workgroup_id'), thread = named('global_invocation_id'), count = named('num_workgroups'), w = group ?? '_w'; let vars = '', sums = '', body = main[3];
  const own = (id, name, sum) => { if (!id) return; vars += `    var ${name} = ${id};\n`; sums += sum; body = body.replace(new RegExp(`\\b${id}\\b`, 'g'), name); };
  own(group, '_g', ' _g = vec3<u32>(_x, _y, _z);'); own(thread, '_t', ` _t = vec3<u32>(${thread}.x + (_x - ${w}.x) * ${size[1]}u, ${thread}.y + (_y - ${w}.y) * ${size[2]}u, ${thread}.z + (_z - ${w}.z) * ${size[3]}u);`); own(count, '_n', ' _n = _asked.xyz;');
  // (which groups are too many: by the group's number, which is one for all its threads, as a barrier may follow)
  const fold = `    if (_asked.w > 0u) { let _i = ${w}.x + ${w}.y * _asked.w; if (_i >= _asked.x * _asked.y * _asked.z) { return; } let _q = _i / _asked.x; let _x = _i - _q * _asked.x; let _z = _q / _asked.y; let _y = _q - _z * _asked.y;${sums} }\n`;
  return { code: code.replace(main[0], () => `@group(${ASKED.group}) @binding(${ASKED.binding}) var<uniform> _asked: vec4<u32>;\n${main[1]}fn main(${[main[2], ...(group ? [] : ['@builtin(workgroup_id) _w: vec3<u32>'])].filter(Boolean).join(', ')}) {\n${vars}${fold}${body}}\n`),
    info: { ...info, resources: [...info.resources, { kind: 'asked', space: 0, register: 0, count: 1, resourceKind: 0, ...ASKED }] } };
}
