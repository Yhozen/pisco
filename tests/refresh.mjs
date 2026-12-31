// SPDX-License-Identifier: GPL-2.0-or-later
// tests/refresh.mjs: what a present that waits for the display goes by, and the vertex formats Vulkan offers.
//   - web/gpu/refresh.js: the refreshes counted in 10 s at 50 to 240 Hz, each frame up to 0.4 ms off its time: all of
//     them up to 60 Hz, about 60 a second above; and none lost for good after a second without frames
//   - each format rt/windows-x64/vulkan.c offers for vertex buffers is in web/gpu/vertex-formats.js, with its size (one
//     that was not drew Horizon's terrain from wrong places)
import { readFileSync } from 'node:fs';
import { counter } from '../web/gpu/refresh.js';
import { VERTEX_FORMATS, VERTEX_SIZE } from '../web/gpu/vertex-formats.js';
import { leave } from '../web/leave.mjs';
let fails = 0, checks = 0; const check = (ok, what) => { checks++; if (!ok) { fails++; console.log(`FAIL  ${what}`); } };
for (const [hz, least, most] of [[50, 50, 50], [59.94, 59.8, 60.1], [60, 59.9, 60.1], [75, 50, 63], [90, 58, 63], [120, 59.9, 60.1], [144, 58, 63], [165, 58, 63], [240, 58, 63]]) {
  const c = counter(); let n = 0; for (let i = 0; i < hz * 10; i++) if (c(i * 1000 / hz + 0.4 * Math.sin(i * 7))) n++;
  check(n / 10 >= least && n / 10 <= most, `${hz} Hz: ${n / 10} refreshes a second counted`);
}
{ const c = counter(); c(0); let n = 0; for (let i = 0; i < 60; i++) if (c(1000 + i * 1000 / 60)) n++; check(n === 60, `after a second without frames ${n} of 60 were counted`); }
for (const f of Object.values(VERTEX_FORMATS)) {
  const [, bits, n] = f.match(/^[a-z]+(\d+)(?:x(\d))?/), size = f === 'unorm10-10-10-2' ? 4 : bits * (n ?? 1) / 8;
  check((VERTEX_SIZE[f] ?? 4) === size, `${f} is ${size} bytes, not ${VERTEX_SIZE[f] ?? 4}`);
}
const rows = [...readFileSync(new URL('../rt/windows-x64/vulkan.c', import.meta.url), 'utf8').matchAll(/\{\s*(VK_FORMAT_\w+|\d+)\s*,\s*(\d+)\s*,[^{}]*\bF_V\b[^{}]*\}/g)];
check(rows.length > 20, `only ${rows.length} rows of vulkan.c's formats read`);
for (const [, vk, dxgi] of rows) check(VERTEX_FORMATS[dxgi], `${vk} (DXGI ${dxgi}) is offered for vertices and has no WebGPU format`);
console.log(`refresh: ${checks} checks, ${fails} failed`);
leave(fails ? 1 : 0);
