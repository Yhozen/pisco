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

export function forBrowser(code, info, most = 16, pairs = true) {
  const enables = [];
  for (const r of info.resources) if (r.texels && r.wide) {
    if (!pairs) return { code, why: 'this device has no atomics of 64 bits (atomic-vec2u-min-max)' };
    const { text, why } = asPairs(code, r); if (why) return { code, why }; code = text;
    if (!enables.length) enables.push('enable atomic_vec2u_min_max;');
  }
  if (WAVES.test(code)) { enables.push('enable subgroups;'); code = code.replace(/^diagnostic\(off, derivative_uniformity\);\n/m, (x) => `${x}diagnostic(off, subgroup_uniformity);\n`); }
  ({ code, info } = throughTextures(code, info, most)); const long = info.spirv ? null : inRows(code); if (long) code = long; if (!info.spirv && (long || info.stage === 'compute')) info = { ...info, rows: !!long };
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

// A dispatch of more groups in a row than WebGPU has (65,535 a side), which Direct3D 12's drivers run: Unreal Engine builds its
// field of distances with 160,000, Lumen has 313,456 for its rays. A shader can have them in rows, {x, y, 1 + n} for y rows of x groups, where
// the last n of them are too many (web/gpu/wide.js makes the three of what the app asked): it is given the numbers of its group and its thread as in
// the one long row. An app's own dispatch of 32,768 groups or more by 2 or more is taken for such rows: none was met. A Vulkan shader has none: Vulkan allows
// no more than WebGPU. null: the shader asks how many groups there are
export const ROW_LEAST = 32768; const GROUP = '@builtin(workgroup_id) _w: vec3<u32>', COUNT = '@builtin(num_workgroups) _n: vec3<u32>';
function inRows(code) {
  const main = /^(@compute[^\n]*\n)fn main\((.*)\) \{\n([^]*?)^\}\n/m.exec(code), size = /@workgroup_size\((\d+), (\d+), \d+\)/.exec(main?.[1] ?? ''); if (!size || /@builtin\(num_workgroups\)/.test(main[2])) return null;
  const named = (what) => new RegExp(`@builtin\\(${what}\\) (\\w+)`).exec(main[2])?.[1], group = named('workgroup_id'), thread = named('global_invocation_id'), w = group ?? '_w'; let vars = '', sums = '', body = main[3];
  const own = (id, name, sum) => { if (!id) return; vars += `    var ${name} = ${id};\n`; sums += sum; body = body.replace(new RegExp(`\\b${id}\\b`, 'g'), name); };
  own(group, '_g', ` _g = vec3<u32>(${w}.x + ${w}.y * _n.x, 0u, 0u);`); own(thread, '_t', ` _t.x += ${w}.y * _n.x * ${size[1]}u; _t.y -= ${w}.y * ${size[2]}u;`);
  // (which groups are too many: by the group's number, which is one for all its threads, as a barrier may follow)
  return code.replace(main[0], () => `${main[1]}fn main(${[main[2], ...(group ? [] : [GROUP]), COUNT].filter(Boolean).join(', ')}) {\n${vars}    if (_n.x >= ${ROW_LEAST}u && _n.y > 1u) { if (${w}.z > 0u || ${w}.x + ${w}.y * _n.x > _n.x * _n.y - _n.z) { return; }${sums} }\n${body}}\n`);
}
// The same shader without them, for one that is never asked for so many: Chrome copies the arguments of each indirect dispatch whose
// shader asks for its number of groups. In Gothic 1 Remake's camp such a dispatch took 25 us of the GPU's time, and 2 us without
export const withoutRows = (code) => code.replace(new RegExp(`(?:, )?${COUNT.replace(/[()]/g, '\\$&')}\\) \\{`), ') {').replace(new RegExp(`(?:, )?${GROUP.replace(/[()]/g, '\\$&')}\\) \\{`), ') {').replace(/^    if \(_n\.x >= [^\n]*\n/m, '');
