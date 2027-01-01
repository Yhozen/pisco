// SPDX-License-Identifier: GPL-2.0-or-later
// A DXIL shader's translation for the device it is loaded on (backend.js). One translation serves both hosts, and it has what naga
// reads: atomics of 64 bits on words, nothing that says that it uses the operations of a wave, and the group's conditions asked for
// before a barrier (dxil-group.js).
//   forNaga(code)           the native host's device: it checks no barrier, so each thread's own condition is taken
//   forBrowser(code, info, most)  a browser's: { code, info, why }; why: the shader cannot be had there; most: how many storage
//                           buffers a stage has there
import { ROW_TEXELS } from './dxbc2wgsl.js';
const SAME = /^fn _same\(v: u32\) -> u32 \{.*\}$/m, WAVES = /\b(?:subgroup|quad)[A-Z]\w*\(|@builtin\(subgroup_/;

export const forNaga = (code) => (code.includes('fn _same(') ? code.replace(SAME, 'fn _same(v: u32) -> u32 { return v; }').replace(/^var<workgroup> _first: u32;\n/m, '') : code);

export function forBrowser(code, info, most = 16) {
  const enables = [];
  for (const r of info.resources) if (r.texels && r.wide) {
    const { text, why } = asPairs(code, r); if (why) return { code, why }; code = text;
    if (!enables.length) enables.push('enable atomic_vec2u_min_max;');
  }
  if (WAVES.test(code)) { enables.push('enable subgroups;'); code = code.replace(/^diagnostic\(off, derivative_uniformity\);\n/m, (x) => `${x}diagnostic(off, subgroup_uniformity);\n`); }
  ({ code, info } = throughTextures(code, info, most)); const long = inRows(code); if (long) code = long; if (long || info.stage === 'compute') info = { ...info, rows: !!long };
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
// field of distances with 160,000. A shader that asks for no more of its group's number than x can have them in rows: {x, y, 1 + n}
// for y rows of x groups, where the last n of them are too many (web/gpu/wide.js makes the three of what the app asked). No
// other dispatch has rows of 32,768 groups. null: the shader asks for more
export const ROW_LEAST = 32768; const GROUP = ', @builtin(workgroup_id) _w: vec3<u32>';
function inRows(code) {
  const main = /^(@compute[^\n]*\n)fn main\((.*)\) \{\n([^]*?)^\}\n/m.exec(code); if (!main || /@builtin\(num_workgroups\)/.test(main[2])) return null;
  const made = (id, lines, more = '') => code.replace(main[0], () => `${main[1]}fn main(${main[2]}${more}, @builtin(num_workgroups) _n: vec3<u32>) {\n    var _g = ${id};\n    if (_n.x >= ${ROW_LEAST}u && _n.y > 1u) { ${lines} }\n${main[3].replace(new RegExp(`\\b${id}\\b`, 'g'), '_g')}}\n`);
  const id = /@builtin\(workgroup_id\) (\w+)/.exec(main[2])?.[1], thread = /@builtin\(global_invocation_id\) (\w+)/.exec(main[2])?.[1];
  // (by its thread's number in all of them: the thread of the long row, and its y and z are those in its group. Lumen's rays, a group for 32)
  if (thread && !id) {
    // (the group's number says which are too many: it is one for all its threads, and a barrier may follow)
    const [x, y] = /@workgroup_size\((\d+), (\d+), \d+\)/.exec(main[1])?.slice(1) ?? []; if (!y) return null;
    return made(thread, `_g.x += _w.y * _n.x * ${x}u; _g.y -= _w.y * ${y}u; if (_w.z > 0u || _w.x + _w.y * _n.x > _n.x * _n.y - _n.z) { return; }`, GROUP);
  }
  if (!id || thread) return null;
  const given = /\brun\(([^()]*)\);/.exec(main[3])?.[1].split(', ').indexOf(id) ?? -1, run = /^fn run\((.*)\) \{\n/m.exec(code), name = run?.[1].split(', ')[given]?.split(':')[0]; if (given < 0 || !name || main[3].split(new RegExp(`\\b${id}\\b`)).length !== 2) return null;
  const end = code.indexOf('\n}\n', run.index), body = code.slice(run.index + run[0].length, end); if (new RegExp(`\\b${name}\\b(?!\\.x\\b|\\[0u\\])`).test(body)) return null;
  return made(id, '_g.x += _g.y * _n.x; if (_g.z > 0u || _g.x > _n.x * _n.y - _n.z) { return; }');
}
// The same shader without them, for one that is never asked for so many: Chrome copies the arguments of each indirect dispatch whose
// shader asks for its number of groups. In Gothic 1 Remake's camp such a dispatch took 25 us of the GPU's time, and 2 us without
export const withoutRows = (code) => code.replace(`${GROUP}, @builtin(num_workgroups)`, ', @builtin(num_workgroups)').replace(', @builtin(num_workgroups) _n: vec3<u32>) {', ') {').replace(/^    if \(_n\.x >= [^\n]*\n/m, '');
