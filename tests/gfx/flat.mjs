// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gfx/flat.mjs: when patches are drawn without their hull and domain shader (web/gpu/dxbc2wgsl.js drawnFlat), on
// the vertex and pixel shader of fixtures/d3d12/patches.h: as they are, and with their signatures changed.
import fs from 'node:fs';
import { drawnFlat } from '../../web/gpu/dxbc2wgsl.js';
const text = fs.readFileSync(new URL('../../fixtures/d3d12/patches.h', import.meta.url), 'utf8');
const bytes = (name) => { const s = text.slice(text.indexOf(`${name}_code[]`)); return new Uint8Array(new Uint32Array(s.slice(s.indexOf('{'), s.indexOf('};')).replace(/\/\/.*/g, '').match(/0x[0-9a-f]+/g).map(Number)).buffer); };
// a signature's element with one word changed: 1 the index, 2 the system value, 4 the register (its words: name, index, system value, type, register, masks)
const changed = (b, tag, element, word, value) => {
  const c = b.slice(), dv = new DataView(c.buffer);
  for (let i = 0; i < dv.getUint32(28, true); i++) { const o = dv.getUint32(32 + 4 * i, true); if (String.fromCharCode(...c.subarray(o, o + 4)) === tag) dv.setUint32(o + 8 + 8 + 24 * element + 4 * word, value, true); }
  return c;
};
const vs = bytes('vs'), ps = bytes('ps');
const cases = [
  ['as they are', drawnFlat(vs, ps), true], ['without a pixel shader', drawnFlat(vs, null), true],
  ['the vertex shader makes no position', drawnFlat(changed(vs, 'OSGN', 0, 2, 0), ps), false],
  ['the pixel shader reads another register', drawnFlat(vs, changed(ps, 'ISGN', 1, 4, 2)), false],
  ['the pixel shader reads another index', drawnFlat(vs, changed(ps, 'ISGN', 1, 1, 1)), false],
];
let bad = 0; for (const [what, got, want] of cases) if (got !== want) { bad++; console.log(`flat: ${what}: ${got}, not ${want}`); }
if (!bad) console.log(`flat: ${cases.length} cases`);
process.exit(bad ? 1 : 0);
