// SPDX-License-Identifier: GPL-2.0-or-later
// tests/viewplaces.mjs: a structured or raw buffer's view that starts anywhere (web/gpu/dxbc2wgsl.js viewsAnywhere and
// rangeFrom; docs/spec/shaders.md, "Structured and raw buffers that start anywhere"): the shader's form, and that the
// range it is bound to is one WebGPU takes, holds the view, and says by its length where the view starts.
const { viewsAnywhere, rangeFrom } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url));
let fails = 0, checks = 0;
const is = (what, got, want) => { checks++; if (got !== want) { fails++; console.log(`FAIL ${what}:\n  ${got}\nnot\n  ${want}`); } };
// ---- the shader's form ----
const head = `@group(1) @binding(4) var<storage, read> t4: array<u32>;
@group(3) @binding(3) var<storage, read_write> u3: array<atomic<u32>>;
@group(1) @binding(9) var<storage, read> t9: array<u32>;
override t9_view: u32;
`, form = (body) => { const w = viewsAnywhere(head + body); return w.startsWith(head) ? w.slice(head.length) : `(its declarations changed) ${w}`; };
const at = (n) => `(arrayLength(&${n}) & 63u) + `;
is('a load', form('x = t4[q1 + 0u];'), `x = t4[${at('t4')}(q1 + 0u)];`);
is('an atomic', form('atomicAdd(&u3[r[0] >> 2u], 1u);'), `atomicAdd(&u3[${at('u3')}(r[0] >> 2u)], 1u);`);
is('a load in the place of another', form('x = t4[t4[1u] + a[2]] + t4[3u];'), `x = t4[${at('t4')}(t4[${at('t4')}(1u)] + a[2])] + t4[${at('t4')}(3u)];`);
is('the size', form('x = arrayLength(&t4) / 2u;'), 'x = (arrayLength(&t4) & 0xffffffc0u) / 2u;');
is('a typed buffer, and a longer name', form('x = t9[1u] + at4[1u] + t44[1u];'), 'x = t9[1u] + at4[1u] + t44[1u];');
is('no such buffer', viewsAnywhere('x = t4[1u];'), 'x = t4[1u];');
// ---- the range ----
const TAIL = 65536;
for (const size of [256, 4096, 1048576]) for (const stride of [4, 8, 32, 156, 160]) for (const first of [0, 1, 7, 8, 30, 485]) for (const count of [1, 6, 64, 500]) {
  const from = first * stride, bytes = Math.min(count * stride, size - from); if (from >= size) continue;
  const r = rangeFrom(size + TAIL, from, bytes), what = `${count} of ${stride} bytes from ${first}, in ${size}`;
  is(`${what}: from a multiple of 256, inside the buffer`, r.offset % 256 === 0 && r.size % 4 === 0 && r.offset + r.size <= size + TAIL, true);
  is(`${what}: where it starts`, r.offset + ((r.size / 4) & 63) * 4, from);
  is(`${what}: all of the view, and at most 63 words more`, r.offset + r.size >= from + bytes && r.offset + r.size - from - bytes < 256, true);
}
is('a buffer that ends with the view', JSON.stringify(rangeFrom(1024, 512, 512)), '{"offset":512,"size":512}');
is('no room for the length', rangeFrom(300, 260, 40), null);
console.log(fails ? `FAIL (${fails} of ${checks})` : `PASS (${checks} checks)`); process.exit(fails ? 1 : 0);
