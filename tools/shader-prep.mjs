// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/shader-prep.mjs <file>... [--out <dir>]: every shader container in the files (an app's exe and DLLs, .cso
// files, an engine's shader cache) becomes <dir>/<digest>.wgsl + <digest>.json, the names the GPU back end looks up
// (the container's own 16-byte digest, in hex). <dir> defaults to `shaders/` beside the first file.
//   DXIL (shader model 6): target/dxil2spv (tools/dxil-wgsl/build.sh), then naga (cargo install naga-cli).
//   DXBC with SHDR or SHEX (shader models 4.0 to 5.0): tools/dxbc-wgsl/dxbc2wgsl.mjs, then validated by naga when it
//   is on the PATH. Geometry, hull and domain shaders are counted as not translatable (WebGPU has no such stages).
import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import { execFileSync } from 'node:child_process';
import { translate } from './dxbc-wgsl/dxbc2wgsl.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const argv = process.argv.slice(2); let out = null; const files = [];
for (let i = 0; i < argv.length; i++) if (argv[i] === '--out') out = argv[++i]; else files.push(argv[i]);
if (!files.length) { console.error('usage: shader-prep.mjs <file>... [--out dir]'); process.exit(2); }
out ??= path.join(path.dirname(path.resolve(files[0])), 'shaders');
fs.mkdirSync(out, { recursive: true });
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'shader-prep-'));
const dxil2spv = process.env.DXIL2SPV || path.join(root, 'target/dxil2spv'), naga = process.env.NAGA || 'naga';
let hasNaga = true; try { execFileSync(naga, ['--version'], { stdio: 'ignore' }); } catch { hasNaga = false; }
const STAGES = ['pixel', 'vertex', 'geometry', 'hull', 'domain', 'compute'];
const count = { dxil: 0, dxbc: 0 }, stages = {}, digests = new Set();
let made = 0, failed = 0, skipped = 0;
const fail = (file, at, digest, msg) => { failed++; console.error(`shader-prep: ${path.basename(file)}+0x${at.toString(16)} (${digest}): ${msg}`); };
for (const file of files) {
  const b = fs.readFileSync(file);
  for (let at = b.indexOf('DXBC'); at >= 0; at = b.indexOf('DXBC', at + 4)) {
    if (at + 32 > b.length) break;
    const size = b.readUInt32LE(at + 24), parts = b.readUInt32LE(at + 28);
    if (b.readUInt32LE(at + 20) !== 1 || size < 32 || at + size > b.length || parts > 64) continue;
    const c = b.subarray(at, at + size);
    let dxil = false, sm = null;
    for (let p = 0; p < parts; p++) {
      const o = c.readUInt32LE(32 + 4 * p); if (o + 8 > size) continue;
      const tag = c.toString('latin1', o, o + 4);
      if (tag === 'DXIL' || tag === 'ILDB') dxil = true;
      if ((tag === 'SHDR' || tag === 'SHEX') && o + 16 <= size) sm = c.readUInt32LE(o + 8) >>> 16;
    }
    if (!dxil && sm === null) continue;
    count[dxil ? 'dxil' : 'dxbc']++;
    const digest = c.subarray(4, 20).toString('hex');
    if (!dxil) { const s = STAGES[sm] || 'other'; stages[s] = (stages[s] || 0) + 1; }
    if (digests.has(digest)) continue;
    digests.add(digest);
    const wgsl = path.join(out, `${digest}.wgsl`), json = path.join(out, `${digest}.json`);
    if (fs.existsSync(wgsl)) continue;
    if (!dxil) {
      let r;
      try { r = translate(c); } catch (e) {
        if (/WebGPU has only/.test(e.message)) { skipped++; console.error(`shader-prep: ${path.basename(file)} (${digest}): not translatable: ${e.message}`); }
        else fail(file, at, digest, e.message);
        continue;
      }
      const t = path.join(tmp, `${digest}.wgsl`); fs.writeFileSync(t, r.wgsl);
      if (hasNaga) try { execFileSync(naga, [t], { stdio: ['ignore', 'ignore', 'pipe'] }); } catch (e) { fail(file, at, digest, `naga: ${String(e.stderr || e).trim().split('\n').filter((l) => !l.includes('WARN')).slice(0, 4).join(' | ')}`); continue; }
      fs.writeFileSync(json, JSON.stringify(r.info) + '\n'); fs.renameSync(t, wgsl); made++;
      continue;
    }
    const src = path.join(tmp, `${digest}.dxbc`), spv = path.join(tmp, `${digest}.spv`);
    fs.writeFileSync(src, c);
    try {
      execFileSync(dxil2spv, [src, spv, json], { stdio: ['ignore', 'ignore', 'pipe'] });
      execFileSync(naga, ['--keep-coordinate-space', spv, wgsl], { stdio: ['ignore', 'ignore', 'pipe'] });
      made++;
    } catch (e) { fail(file, at, digest, String(e.stderr || e).trim().split('\n').slice(-3).join(' | ')); }
  }
}
fs.rmSync(tmp, { recursive: true, force: true });
const byStage = Object.entries(stages).map(([s, n]) => `${n} ${s}`).join(', ');
console.log(`shader-prep: ${count.dxil} DXIL and ${count.dxbc} DXBC shaders${byStage ? ` (${byStage})` : ''}, ${digests.size} different: ${made} translated now${count.dxbc && !hasNaga ? ' (no naga: not validated)' : ''}, ${skipped} not translatable, ${failed} failed -> ${out}`);
process.exit(failed ? 1 : 0);
