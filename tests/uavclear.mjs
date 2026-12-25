// SPDX-License-Identifier: GPL-2.0-or-later
// tests/uavclear.mjs: the bytes a clear of a buffer's unordered access view writes (web/gpu/dxbc2wgsl.js bufferClear,
// GPU_L_CLEAR_UAV), which both GPU back ends and a capture take from there. The numbers are worked out by hand from
// Microsoft's rules: whole numbers keep their low bits (Direct3D 11.3's functional specification, 5.2.3.2), floats are
// converted by its data conversion rules (toward zero into a smaller float, the largest finite value for one past it;
// NaN is 0 in a normalized format; a half goes away from zero there).
import { leave } from '../web/leave.mjs';
const { bufferClear } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url));
let fails = 0, checks = 0;
const hex = (w) => w.map((x) => x.toString(16)).join(' ');
const bits = (f) => Array.from(new Uint32Array(new Float32Array(f).buffer));
// a view's descriptor words: kind, resource, format, dimension, first element, elements, structure bytes, flags
const clear = (format, first, count, u, { floats = false, size = 4096, stride = 0 } = {}) => bufferClear([0, 1, format, 1, first, count, stride, 0], floats ? bits(u) : u, floats, size);
function is(what, got, off, n, words, edges = false) {
  checks++; const ok = got && got.off === off && got.n === n && got.edges === edges && hex(got.words) === words;
  if (!ok) { fails++; console.log(`FAIL ${what}: ${got ? `${got.n} bytes at ${got.off}, words ${hex(got.words)}, edges ${got.edges}` : got}, not ${n} at ${off}, ${words}, ${edges}`); }
}
const RAW = 39, R32G32B32A32_UINT = 3, R32_UINT = 42, R16_UINT = 57, R8_UINT = 62, R16_FLOAT = 54, R11G11B10 = 26, RGBA8 = 28, BGRA8 = 87, R8_SNORM = 63, B5G6R5 = 85;
const floats = true;
// where
is('a raw view', clear(RAW, 8, 100, [0x11223344, 5, 6, 7]), 32, 400, '11223344');
is('a structured view', clear(0, 3, 9, [5, 0, 0, 0], { stride: 32 }), 96, 288, '5');
is('four numbers', clear(R32G32B32A32_UINT, 5, 20, [1, 2, 3, 0xFFFFFFFF]), 80, 320, '1 2 3 ffffffff');
is('past the end of the buffer', clear(R32_UINT, 1000, 100, [1, 0, 0, 0]), 4000, 96, '1');
is('no elements', clear(R32_UINT, 1000, 0, [1, 0, 0, 0]), 4000, 0, '1');
is('16 bits, an odd count', clear(R16_UINT, 0, 1001, [7, 0, 0, 0]), 0, 2000, '70007', true);
is('16 bits, from an odd element', clear(R16_UINT, 1, 3, [7, 0, 0, 0]), 4, 4, '70007', true);
is('8 bits, inside one word', clear(R8_UINT, 1, 2, [7, 0, 0, 0]), 4, 0, '7070707', true);
checks++; if (clear(B5G6R5, 16, 64, [1, 1, 1, 1], { floats }) !== null) { fails++; console.log('FAIL a format that is not read: null'); }
// what
is('the low bits', clear(R16_UINT, 0, 2, [0x1ABCD, 0, 0, 0]), 0, 4, 'abcdabcd');
is('unorm, clamped', clear(RGBA8, 0, 1, [1, 0, 0.2, 2], { floats }), 0, 4, 'ff3300ff');
is('unorm, blue first', clear(BGRA8, 0, 1, [1, 0, 0, 0], { floats }), 0, 4, 'ff0000');
is('unorm, NaN', clear(RGBA8, 0, 1, [NaN, 0, 0, 1], { floats }), 0, 4, 'ff000000');
is('snorm, NaN', clear(R8_SNORM, 0, 4, [NaN, 0, 0, 0], { floats }), 0, 4, '0');
is('snorm, -1', clear(R8_SNORM, 0, 4, [-1, 0, 0, 0], { floats }), 0, 4, '81818181');
is('snorm, -63.5 of 127', clear(R8_SNORM, 0, 4, [-0.5, 0, 0, 0], { floats }), 0, 4, 'c0c0c0c0');
is('half, toward zero', clear(R16_FLOAT, 0, 2, [0.7, 0, 0, 0], { floats }), 0, 4, '39993999');
is('half, too large', clear(R16_FLOAT, 0, 2, [100000, 0, 0, 0], { floats }), 0, 4, '7bff7bff');
is('half, infinity', clear(R16_FLOAT, 0, 2, [-Infinity, 0, 0, 0], { floats }), 0, 4, 'fc00fc00');
is('11, 11 and 10 bits', clear(R11G11B10, 0, 1, [100000, -1, 1, 0], { floats }), 0, 4, '780007bf');
console.log(`${checks - fails} of ${checks} checks`);
console.log(fails ? 'FAIL' : 'PASS');
leave(fails ? 1 : 0);
