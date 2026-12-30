// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/shader-prep.mjs <file>... [--out <dir>] [--without <digest>]...: every shader container in the files (an app's exe and DLLs, .cso
// files, an engine's shader cache) becomes <dir>/<digest>.wgsl + <digest>.json, the names the GPU back end looks up
// (the container's own 16-byte digest, in hex). <dir> defaults to `shaders/` beside the first file.
//   DXIL (shader model 6): target/dxil2spv (tools/dxil-wgsl/build.sh), then naga (cargo install naga-cli).
//   DXBC with SHDR or SHEX (shader models 4.0 to 5.0): web/gpu/dxbc2wgsl.js, then validated by naga when it
//   is on the PATH. Geometry, hull and domain shaders are counted as not translatable (WebGPU has no such stages).
//   SPIR-V (Vulkan's), found by its magic and a walk of its instructions (web/gpu/spirv.js), named by the first 16
//   bytes of its SHA-256: web/gpu/spirv-prep.js's steps around spirv-opt (SPIRV-Tools: tools/setup-toolchain.sh
//   spirv) and naga, then the WGSL validated by naga again. Its JSON also says the entry points, the spec constants kept
//   as overrides and those frozen, and `ysign` (vertex: the override that says the viewport's y direction).
//   --without: a shader the app never uses and this cannot translate ([shaders] without in a recipe): left out, and said.
//   Any other that fails is a failure, and so is a digest that none of the files has.
//   Environment: NAGA, SPIRV_OPT, DXIL2SPV (the tools, when they are not the defaults).
import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import { execFileSync } from 'node:child_process';
import { translate } from './dxbc-wgsl/dxbc2wgsl.mjs';
import { findSpirv, spirvDigest } from '../web/gpu/spirv.js';
import { freeze, rewrite, finish, passesFor } from '../web/gpu/spirv-prep.js';
import { rewriteDxil, finishDxil } from '../web/gpu/dxil-prep.js';
import { passedOnDxil } from '../web/gpu/dxil-geometry.js';
import { unpack, packedMagic, packedDigest } from '../web/gpu/rays-state.js';
import { joinPacked } from '../web/gpu/rays-join.js';
import { leave } from '../web/leave.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const argv = process.argv.slice(2); let out = null; const files = [], without = new Map();
for (let i = 0; i < argv.length; i++) if (argv[i] === '--out') out = argv[++i]; else if (argv[i] === '--without') without.set(argv[++i], false); else files.push(argv[i]);
if (!files.length) { console.error('usage: shader-prep.mjs <file>... [--out dir]'); process.exit(2); }
out ??= path.join(path.dirname(path.resolve(files[0])), 'shaders');
fs.mkdirSync(out, { recursive: true });
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'shader-prep-'));
const dxil2spv = process.env.DXIL2SPV || path.join(root, 'target/dxil2spv'), naga = process.env.NAGA || 'naga';
let hasNaga = true; try { execFileSync(naga, ['--version'], { stdio: 'ignore' }); } catch { hasNaga = false; }
// spirv-opt: SPIRV_OPT, else the one tools/setup-toolchain.sh spirv built (its version from packaging/toolchain.lock), else the PATH's
const spirvOpt = process.env.SPIRV_OPT || (() => {
  const v = /\[spirv-tools\]\s*\nversion = "([^"]+)"/.exec(fs.existsSync(path.join(root, 'packaging/toolchain.lock')) ? fs.readFileSync(path.join(root, 'packaging/toolchain.lock'), 'utf8') : '')?.[1];
  const p = v && path.join(process.env.TOOLS || path.join(os.homedir(), 'tools'), `spirv-tools-${v}`, 'bin/spirv-opt');
  return p && fs.existsSync(p) ? p : 'spirv-opt';
})();
// (a container with nothing in it: a compute shader made of several has none of its own)
const NOTHING = Buffer.alloc(32); NOTHING.write('DXBC'); NOTHING.writeUInt32LE(32, 24);
const STAGES = ['pixel', 'vertex', 'geometry', 'hull', 'domain', 'compute'];
const count = { dxil: 0, dxbc: 0, spirv: 0, rays: 0 }, stages = {}, spirvStages = {}, digests = new Set();
let made = 0, failed = 0, skipped = 0;
const fail = (file, at, digest, msg) => {
  if (without.has(digest)) { without.set(digest, true); console.error(`shader-prep: ${path.basename(file)}+0x${at.toString(16)} (${digest}): left out, as asked: ${msg}`); return; }
  failed++; console.error(`shader-prep: ${path.basename(file)}+0x${at.toString(16)} (${digest}): ${msg}`); };
for (const file of files) {
  const b = fs.readFileSync(file);
  for (let at = b.indexOf('DXBC'); at >= 0; at = b.indexOf('DXBC', at + 4)) {
    if (at + 32 > b.length) break;
    const size = b.readUInt32LE(at + 24), parts = b.readUInt32LE(at + 28);
    if (b.readUInt32LE(at + 20) !== 1 || size < 32 || at + size > b.length || parts > 64) continue;
    const c = b.subarray(at, at + size);
    let dxil = false, sm = null, library = false;
    for (let p = 0; p < parts; p++) {
      const o = c.readUInt32LE(32 + 4 * p); if (o + 8 > size) continue;
      const tag = c.toString('latin1', o, o + 4);
      if (tag === 'DXIL' || tag === 'ILDB') { dxil = true; library = o + 16 <= size && c.readUInt32LE(o + 8) >>> 16 === 6; }
      if ((tag === 'SHDR' || tag === 'SHEX') && o + 16 <= size) sm = c.readUInt32LE(o + 8) >>> 16;
    }
    if ((!dxil && sm === null) || library) continue;   // (a library's shaders are a pipeline's, below)
    count[dxil ? 'dxil' : 'dxbc']++;
    const digest = c.subarray(4, 20).toString('hex');
    if (dxil && at && /^[0-9a-f]{32}\+[0-9a-f]{32}\./.test(path.basename(file))) continue;   // (a pair's geometry shader: translated with its vertex shader, below)
    if (!dxil) { const s = STAGES[sm] || 'other'; stages[s] = (stages[s] || 0) + 1; }
    if (digests.has(digest)) continue;
    digests.add(digest);
    const wgsl = path.join(out, `${digest}.wgsl`), json = path.join(out, `${digest}.json`);
    // (a file <vertex shader's>+<geometry shader's>, SW_SHADER_DUMP writes them: the two, and first the pair)
    const pair = dxil && at === 0 && /^([0-9a-f]{32})\+[0-9a-f]{32}(?=\.)/.exec(path.basename(file)), both = pair && pair[0];
    if (both && pair[1] === digest && !fs.existsSync(path.join(out, `${both}.wgsl`))) try {
      const part = (bytes, n) => { const [src, spv, own] = ['dxbc', 'spv', 'json'].map((e) => path.join(tmp, `pair-${n}.${e}`)); fs.writeFileSync(src, bytes); execFileSync(dxil2spv, [src, spv, own], { stdio: ['ignore', 'ignore', 'pipe'] }); return [fs.readFileSync(spv), JSON.parse(fs.readFileSync(own, 'utf8'))]; };
      const passed = passedOnDxil(part(b.subarray(size), 'g')[0], b.subarray(size)), [spv, own] = part(c, 'v'); fromDxil(spv, own, c, both, passed); made++;
    } catch (e) { fail(file, at, both, String(e.stderr || e.message).trim().split('\n').filter((l) => l.trim() && !l.includes('WARN')).slice(0, 4).join(' | ')); }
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
    const src = path.join(tmp, `${digest}.dxbc`), spv = path.join(tmp, `${digest}.spv`), own = path.join(tmp, `${digest}.json`);
    fs.writeFileSync(src, c);
    try {
      execFileSync(dxil2spv, [src, spv, own], { stdio: ['ignore', 'ignore', 'pipe'] });
      fromDxil(fs.readFileSync(spv), JSON.parse(fs.readFileSync(own, 'utf8')), c, digest); made++;
    } catch (e) { if (process.env.KEEP) for (const f of [src, spv, path.join(tmp, `${digest}.wgsl`)]) if (fs.existsSync(f)) fs.copyFileSync(f, path.join(process.env.KEEP, path.basename(f))); fail(file, at, digest, String(e.stderr || e).trim().split('\n').filter((l) => l.trim() && !l.includes('WARN')).slice(0, 4).join(' | ')); }
  }
  // a raytracing pipeline (web/gpu/rays-state.js; SW_SHADER_DUMP writes them): its libraries' shaders as one compute shader
  for (let at = b.indexOf(packedMagic); at >= 0; at = b.indexOf(packedMagic, at + 8)) {
    if (at + 16 > b.length) break; const size = b.readUInt32LE(at + 8); if (size < 16 || at + size > b.length) continue;
    const c = b.subarray(at, at + size), digest = packedDigest(c); count.rays++; if (digests.has(digest)) continue; digests.add(digest);
    const wgsl = path.join(out, `${digest}.wgsl`); if (fs.existsSync(wgsl)) continue;
    try {
      let n = 0; const spirvOf = (library, entry) => { const [src, spv, own] = ['dxbc', 'spv', 'json'].map((e) => path.join(tmp, `${digest}-${n}.${e}`)); n++; fs.writeFileSync(src, library); execFileSync(dxil2spv, [src, spv, own, entry], { stdio: ['ignore', 'ignore', 'pipe'] }); return { bytes: new Uint8Array(fs.readFileSync(spv)), json: JSON.parse(fs.readFileSync(own, 'utf8')) }; };
      const j = joinPacked(unpack(c), spirvOf); fromDxil(j.bytes, j.json, NOTHING, digest); made++;
    } catch (e) { fail(file, at, digest, String(e.stderr || e.message).trim().split('\n').filter((l) => l.trim() && !l.includes('WARN')).slice(0, 4).join(' | ')); }
  }
  for (const s of findSpirv(b)) {
    count.spirv++;
    for (const m of s.models) spirvStages[m] = (spirvStages[m] || 0) + 1;
    const mod = b.subarray(s.at, s.end), digest = spirvDigest(mod);
    if (digests.has(digest)) continue;
    digests.add(digest);
    const wgsl = path.join(out, `${digest}.wgsl`), json = path.join(out, `${digest}.json`);
    if (fs.existsSync(wgsl)) continue;
    if (!s.models.some((m) => m === 'vertex' || m === 'fragment' || m === 'compute')) { skipped++; console.error(`shader-prep: ${path.basename(file)} (${digest}): not translatable: ${s.models.join(', ')} (WebGPU has only vertex, fragment and compute shaders)`); continue; }
    try {
      const r = spirv(mod, digest);
      fs.writeFileSync(json, JSON.stringify(r.json) + '\n'); fs.writeFileSync(wgsl, r.wgsl); made++;
    } catch (e) { fail(file, s.at, digest, e.message); }
  }
}
fs.rmSync(tmp, { recursive: true, force: true });
for (const d of without.keys()) if (!digests.has(d)) { failed++; console.error(`shader-prep: --without ${d}: none of the files has it`); }
const left = [...without.values()].filter(Boolean).length;
if (count.spirv) console.log(`shader-prep: ${count.spirv} SPIR-V modules (${Object.entries(spirvStages).map(([s, n]) => `${n} ${s}`).join(', ')})`);
if (count.rays) console.log(`shader-prep: ${count.rays} raytracing pipelines`);
const byStage = Object.entries(stages).map(([s, n]) => `${n} ${s}`).join(', ');
console.log(`shader-prep: ${count.dxil} DXIL and ${count.dxbc} DXBC shaders${byStage ? ` (${byStage})` : ''}, ${digests.size} different: ${made} translated now${count.dxbc && !hasNaga ? ' (no naga: not validated)' : ''}, ${skipped} not translatable, ${left ? `${left} left out, ` : ''}${failed} failed -> ${out}`);
leave(failed ? 1 : 0);

// dxil2spv's SPIR-V and JSON of a DXIL shader (container: its bytes) to WGSL, by naga, whose WGSL it reads again
function fromDxil(bytes, json, container, digest, passed = null) {
  const spv = path.join(tmp, `${digest}.spv`), said = path.join(tmp, `${digest}.wgsl`), r = rewriteDxil(bytes, json, container, passed); fs.writeFileSync(spv, r.bytes);
  execFileSync(naga, ['--keep-coordinate-space', spv, said], { stdio: ['ignore', 'ignore', 'pipe'] });
  const done = finishDxil(fs.readFileSync(said, 'utf8'), r.made); fs.writeFileSync(said, done.wgsl);
  execFileSync(naga, [said], { stdio: ['ignore', 'ignore', 'pipe'] });
  fs.writeFileSync(path.join(out, `${digest}.json`), JSON.stringify(done.info) + '\n'); fs.copyFileSync(said, path.join(out, `${digest}.wgsl`));
}

// one SPIR-V module to WGSL and its JSON: spec constants frozen where naga needs it (all of them, when naga refused the
// module with the others kept), spirv-opt, the rewrite, naga, the WGSL finished and validated by naga
function spirv(mod, digest) {
  const run = (cmd, args) => { try { return execFileSync(cmd, args, { stdio: ['ignore', 'pipe', 'pipe'] }); } catch (e) { const err = new Error(`${path.basename(cmd)}: ${String(e.stderr || e.message).trim().split('\n').filter((l) => !l.includes('WARN')).slice(0, 4).join(' | ')}`); err.tool = true; throw err; } };
  const once = (all) => {
    const f = freeze(mod, all); let bytes = f.bytes;
    const passes = passesFor(bytes, f.fold);
    const a = path.join(tmp, `${digest}.in.spv`), o = path.join(tmp, `${digest}.opt.spv`), s = path.join(tmp, `${digest}.spv`), w = path.join(tmp, `${digest}.wgsl`), v = path.join(tmp, `${digest}.out.wgsl`);
    if (passes.length) { fs.writeFileSync(a, bytes); run(spirvOpt, ['--skip-validation', ...passes, a, '-o', o]); bytes = fs.readFileSync(o); }   // (naga is the judge, not spirv-val)
    const r = rewrite(bytes);
    fs.writeFileSync(s, r.bytes);
    run(naga, [s, w]);
    const done = finish(fs.readFileSync(w, 'utf8'), r.info, f.frozen, f.derived);
    fs.writeFileSync(v, done.wgsl); run(naga, [v]);
    return done;
  };
  try { return once(false); } catch (e) {
    if (!e.tool) throw e;
    try { const r = once(true); r.json.notes = [...(r.json.notes || []), 'every spec constant frozen']; return r; } catch { throw e; }
  }
}
