// SPDX-License-Identifier: GPL-2.0-or-later
// tests/viewplaces.mjs: a structured or raw buffer's view that starts anywhere (web/gpu/dxbc2wgsl.js viewsAnywhere and
// rangeFrom; docs/spec/shaders.md, "Structured and raw buffers that start anywhere"): the shader's form, and that the
// range it is bound to is one WebGPU takes, holds the view, and says by its length where the view starts.
import { leave } from '../web/leave.mjs';
const { viewsAnywhere, rangeFrom } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url));
let fails = 0, checks = 0;
const is = (what, got, want) => { checks++; if (got !== want) { fails++; console.log(`FAIL ${what}:\n  ${got}\nnot\n  ${want}`); } };
// ---- the shader's form ----
const declared = (group, binding, access, name, type = 'u32') => `@group(${group}) @binding(${binding}) var<storage, ${access}> ${name}: array<${type}>;\n`;
const first = (group, binding, name) => `@group(${group}) @binding(${binding + 330}) var<uniform> ${name}_first: vec4<u32>;\n`;
const t4 = declared(1, 4, 'read', 't4'), u3 = declared(3, 3, 'read_write', 'u3', 'atomic<u32>'), t9 = `${declared(1, 9, 'read', 't9')}override t9_view: u32;\n`, g4 = declared(1, 204, 'read', 'g_t4');
const within = '\nfn _within(first: u32, i: u32) -> u32 { return select(first + i, 0xffffffffu, i > 0xffffffffu - first); }\n';
const form = (code) => viewsAnywhere(code)?.code ?? null, places = (code) => [...viewsAnywhere(code).places].join(' ');
const at = (n) => `(arrayLength(&${n}) & 63u) + `;
is('a load', form(`${t4}x = t4[q1 + 0u];`), `${t4}x = t4[${at('t4')}(q1 + 0u)];`);
is('a load in the place of another', form(`${t4}x = t4[t4[1u] + a[2]] + t4[3u];`), `${t4}x = t4[${at('t4')}(t4[${at('t4')}(1u)] + a[2])] + t4[${at('t4')}(3u)];`);
is('an atomic', form(`${u3}atomicAdd(&u3[r[0] >> 2u], 1u);`), `${u3}${first(3, 3, 'u3')}atomicAdd(&u3[_within(u3_first.x, r[0] >> 2u)], 1u);${within}`);
is('a write from a load', form(`${t4}${u3}u3[t4[1u]] = 2u;`), `${t4}${u3}${first(3, 3, 'u3')}u3[_within(u3_first.x, t4[${at('t4')}(1u)])] = 2u;${within}`);
is('the size of one that is read', form(`${t4}x = arrayLength(&t4) / 2u + t4[1u];`), `${t4}${first(1, 4, 't4')}x = (arrayLength(&t4) - t4_first.x - t4_first.y) / 2u + t4[_within(t4_first.x, 1u)];${within}`);
is('how each is placed', places(`${t4}${u3}${t9}x = t4[0u];`), '1/4,length 3/3,exact');
is('a joined geometry shader\'s', form(`${t4}${g4}x = t4[0u] + g_t4[1u];`), `${t4}${g4}x = t4[${at('t4')}(0u)] + g_t4[${at('g_t4')}(1u)];`);
is('and its typed one at the register of another', form(`${t4}${g4}override g_t4_view: u32;\nx = t4[0u] + g_t4[1u];`), `${t4}${g4}override g_t4_view: u32;\nx = t4[${at('t4')}(0u)] + g_t4[1u];`);
is('a typed buffer, and a longer name', form(`${t4}${t9}x = t9[1u] + at4[1u] + t44[1u];`), `${t4}${t9}x = t9[1u] + at4[1u] + t44[1u];`);
// (elements of two or four words: their first number, and what is left of a view's words, are of elements)
const v4 = declared(1, 4, 'read', 't4', 'vec4<u32>'), v2 = declared(3, 3, 'read_write', 'u3', 'vec2<u32>');
for (const [what, code] of [['four', `${v4}x = t4[q].x;`], ['two', `${v2}u3[q] = vec2<u32>(1u, 2u);`]]) {
  const r = viewsAnywhere(code); is(`elements of ${what} words: every access is moved`, r && !/[tu]\d\[q\]/.test(r.code), true); is(`elements of ${what} words: how it is placed`, r && [...r.places.values()].every((x) => x === 'exact' || x === 'length'), true);
}
is('no such buffer', viewsAnywhere(`${t9}x = t9[1u];`), null);
const cbs = (n) => Array.from({ length: n }, (x, k) => `@group(0) @binding(${k}) var<uniform> cb${k}: array<vec4<u32>, 4>;\n`).join('');
is('a stage with 11 constant buffers has room for one', places(`${cbs(11)}${u3}${declared(3, 5, 'read_write', 'u5')}u3[0u] = u5[0u];`), '3/3,exact 3/5,length');
const written = [0, 1, 2, 3, 4, 5, 6].map((k) => declared(3, k, 'read_write', `u${k}`)).join(''), image = '@group(3) @binding(7) var u7: texture_storage_2d<r32uint, write>;\n';
const exacts = (code) => [...viewsAnywhere(code).places.values()].filter((x) => x === 'exact').length;
is('5 constant buffers and 7 written ones', exacts(`${cbs(5)}${written}@compute fn main() { u0[0u] = 1u; }`), 7);
is('and a texture that may take a uniform for its size', exacts(`${cbs(5)}${written}${image}@compute fn main() { u0[0u] = 1u; }`), 6);
// ---- the range ----
const TAIL = 65536;
for (const size of [256, 4096, 1048576]) for (const stride of [4, 8, 32, 156, 160]) for (const first of [0, 1, 7, 8, 30, 485]) for (const count of [1, 6, 64, 500]) {
  const from = first * stride, bytes = Math.min(count * stride, size - from); if (from >= size) continue;
  const r = rangeFrom(size + TAIL, from, bytes, false), e = rangeFrom(size + TAIL, from, bytes, true), what = `${count} of ${stride} bytes from ${first}, in ${size}`;
  is(`${what}: from a multiple of 256, inside the buffer`, r.offset % 256 === 0 && r.size % 4 === 0 && r.offset + r.size <= size + TAIL, true);
  is(`${what}: where it starts`, r.offset + ((r.size / 4) & 63) * 4, from);
  is(`${what}: all of the view, and the words after it`, r.offset + r.size - r.pad * 4 === from + bytes && r.pad >= 0 && r.pad < 64, true);
  is(`${what}: exact`, e.offset === r.offset && e.first === r.first && e.offset + e.first * 4 === from && e.offset + e.size === from + bytes && e.pad === 0, true);
}
is('a buffer that ends with the view', JSON.stringify(rangeFrom(1024, 512, 512, false)), '{"offset":512,"size":512,"first":0,"pad":0}');
is('no room for the length', rangeFrom(300, 260, 40, false), null);
is('room for the view alone', JSON.stringify(rangeFrom(300, 260, 40, true)), '{"offset":256,"size":44,"first":1,"pad":0}');
console.log(fails ? `FAIL (${fails} of ${checks})` : `PASS (${checks} checks)`); leave(fails ? 1 : 0);
