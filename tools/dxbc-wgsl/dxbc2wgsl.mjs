// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/dxbc-wgsl/dxbc2wgsl.mjs <container> <out.wgsl> <out.json>: one DXBC container to WGSL and its JSON.
// The translator is web/gpu/dxbc2wgsl.js (plain JavaScript, so that the GPU back ends can run it too); this is its
// command line, and what tools/shader-prep.mjs imports it from.
import fs from 'node:fs';
import { translate, isDxbc } from '../../web/gpu/dxbc2wgsl.js';
export { translate, isDxbc };

if (import.meta.url === `file://${process.argv[1]}`) {
  const [src, wgslOut, jsonOut] = process.argv.slice(2);
  if (!jsonOut) { console.error('usage: dxbc2wgsl.mjs <container> <out.wgsl> <out.json>'); process.exit(2); }
  try {
    const { wgsl, info } = translate(fs.readFileSync(src));
    fs.writeFileSync(wgslOut, wgsl); fs.writeFileSync(jsonOut, JSON.stringify(info) + '\n');
  } catch (e) { console.error(`dxbc2wgsl: ${e.message}`); process.exit(1); }
}
