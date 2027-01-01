#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/shader-needs.mjs <shaders folder> [--used <record of pipelines>] [--names]: what an app's translated shaders (<digest>.wgsl
// and .json) need of a browser that not each browser, or none, has: counted, and how the page answers it (web/gpu/dxil-device.js). Before a
// port, it says which part is missing. --used: only the shaders of the pipelines in a record (shaders/pipelines.txt, or the page's own).
// --names: the shaders of each line, too. It asks no browser: tools/dxbc-wgsl/webgpu-check.mjs does
import fs from 'node:fs'; import path from 'node:path';
import { forBrowser } from '../web/gpu/dxil-device.js'; import { stageNames, parseName, PipelineRecord } from '../web/gpu/pipelines.js';
const argv = process.argv.slice(2), dir = argv[0], opt = (n) => { const i = argv.indexOf(n); return i < 0 ? null : argv[i + 1]; };
if (!dir || !fs.existsSync(dir)) { console.error('node tools/shader-needs.mjs <shaders folder> [--used <record of pipelines>] [--names]'); process.exit(2); }
let used = null; if (opt('--used')) { used = new Set(); for (const k of PipelineRecord.parse(fs.readFileSync(opt('--used'), 'utf8')).map.keys()) for (const n of stageNames(k)) used.add(parseName(n)[0]); }
const MOST = { srv: 16, uav: 16, texture: 48, sampler: 16, uniform: 12 };   // (storage buffers, read and written; sampled textures; samplers; uniform buffers a stage, as a browser on a desktop's graphics card has them)
const rows = new Map(), add = (what, name) => { let r = rows.get(what); if (!r) rows.set(what, r = []); r.push(name); }, stages = {};
let n = 0, bytes = 0;
for (const f of fs.readdirSync(dir).filter((x) => x.endsWith('.wgsl')).sort()) {
  const name = f.slice(0, -5); if (used && !used.has(name.split('+')[0]) && !used.has(name)) continue;
  const code = fs.readFileSync(path.join(dir, f), 'utf8'), info = JSON.parse(fs.readFileSync(path.join(dir, `${name}.json`), 'utf8')); n++; bytes += code.length; stages[info.stage] = (stages[info.stage] ?? 0) + 1;
  const count = (re) => (code.match(re) ?? []).length, { why } = forBrowser(code, info), without = forBrowser(code, info, 16, false).why;
  if (why) add(`refused: ${why}`, name);
  if (!why && without) add('a 64-bit atomic max (atomic-vec2u-min-max)', name);
  if (/\b(?:subgroup|quad)[A-Z]\w*\(|@builtin\(subgroup_/.test(code)) add('operations of a wave (subgroups)', name);
  if (/^enable f16;/m.test(code)) add('16-bit floats (shader-f16)', name);
  if (/\b(?:ray_query|acceleration_structure)\b/.test(code)) add('ray queries (no browser)', name);
  if (info.resources.some((r) => r.texels)) add('atomics on a texture (kept in a buffer in a page)', name);
  const buffers = count(/^@group\(\d+\) @binding\(\d+\) var<storage\b/gm), textures = count(/^@group\(\d+\) @binding\(\d+\) var \w+: texture_(?!storage)/gm), samplers = count(/^@group\(\d+\) @binding\(\d+\) var \w+: sampler/gm);
  if (buffers > MOST.srv) add(`more than ${MOST.srv} storage buffers`, name); if (textures > MOST.texture) add(`more than ${MOST.texture} textures`, name); if (samplers > MOST.sampler) add(`more than ${MOST.sampler} samplers`, name);
  if (info.stage === 'compute' && /\bnum_workgroups\b/.test(code)) add('asks for the number of groups (cannot be put in rows)', name);
  if (code.length > 100e3) add('over 100 KB of WGSL (slow to compile)', name);
}
console.log(`${n} shaders${used ? ` of the record's ${used.size}` : ''} (${Object.entries(stages).map(([k, v]) => `${v} ${k}`).join(', ')}), ${(bytes / 1e6).toFixed(1)} MB of WGSL`);
for (const [what, names] of [...rows].sort((a, b) => b[1].length - a[1].length)) { console.log(`${String(names.length).padStart(6)}  ${what}`); if (argv.includes('--names')) console.log(`        ${names.join(' ')}`); }
