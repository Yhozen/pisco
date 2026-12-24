// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/hlsl-prep.mjs <run log>... --app <app folder>: the HLSL an app compiles at run time (D3DCompile),
// compiled ahead of time. A run logs every source it found no shader for ("d3dcompile-source <key> <target>
// <entry> <base64> [<base64 of the defines, NAME=VALUE;...>]", rt/gdk/d3dcompiler.c); this compiles each with dxc to DXIL (shader model 6.0 for 4.x/5.x targets)
// into <app folder>/shaders/hlsl/<key>.cso, the file D3DCompile looks up, then translates them for the GPU
// back end (tools/shader-prep.mjs). A Vulkan app's run logs each SPIR-V module it made instead ("vulkan-spirv <key>
// <base64>", rt/windows-x64/vulkan.c with SW_SPIRV_CAPTURE=1): those are translated along with them. Environment: DXC (default ~/winsdk/dxc/dxc-docker, which needs paths
// under $HOME, or else ~/tools/dxc/dxc: Microsoft's dxc under Wine, tools/setup-toolchain.sh dxc; or else
// ~/tools/dxc-macos/bin/dxc: the same built for a Mac, tools/setup-toolchain.sh dxc-macos).
import fs from 'node:fs'; import path from 'node:path'; import { execFileSync } from 'node:child_process';
import { leave } from '../web/leave.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const argv = process.argv.slice(2); let app = null; const logs = [];
for (let i = 0; i < argv.length; i++) if (argv[i] === '--app') app = argv[++i]; else logs.push(argv[i]);
if (!app || !logs.length) { console.error('usage: hlsl-prep.mjs <run log>... --app <app folder>'); process.exit(2); }
const dxc = process.env.DXC || [path.join(process.env.HOME, 'winsdk/dxc/dxc-docker'), path.join(process.env.HOME, 'tools/dxc/dxc'), path.join(process.env.HOME, 'tools/dxc-macos/bin/dxc')].find((p) => fs.existsSync(p)) || 'dxc';
const out = path.resolve(app, 'shaders/hlsl'); fs.mkdirSync(out, { recursive: true });
const tmp = fs.mkdtempSync(path.join(root, 'out', 'hlsl-prep-'));
const seen = new Map();
for (const log of logs) for (const m of fs.readFileSync(log, 'utf8').matchAll(/d3dcompile-source ([0-9a-f]{16}) (\S+) (\S+) ([A-Za-z0-9+/=]+)(?: ([A-Za-z0-9+/=]+))?$/gm)) seen.set(m[1], { target: m[2], entry: m[3], source: Buffer.from(m[4], 'base64'), defines: m[5] ? Buffer.from(m[5], 'base64').toString().split(';').filter(Boolean) : [] });
const spirv = new Map();
for (const log of logs) for (const m of fs.readFileSync(log, 'utf8').matchAll(/vulkan-spirv ([0-9a-f]{16}) ([A-Za-z0-9+/=]+)$/gm)) spirv.set(m[1], m[2]);
const spvs = [...spirv].map(([key, b]) => { const f = path.join(tmp, `${key}.spv`); fs.writeFileSync(f, Buffer.from(b, 'base64')); return f; });
let made = 0, failed = 0;
for (const [key, s] of seen) {
  const dst = path.join(out, `${key}.cso`);
  if (fs.existsSync(dst)) continue;
  const [stage, major] = s.target.split('_'), target = +major >= 6 ? s.target : `${stage}_6_0`;
  const src = path.join(tmp, `${key}.hlsl`); fs.writeFileSync(src, s.source);
  try { execFileSync(dxc, ['-T', target, '-E', s.entry, ...s.defines.flatMap((d) => ['-D', d]), src, '-Fo', dst], { stdio: ['ignore', 'ignore', 'pipe'] }); made++; }
  catch (e) { failed++; console.error(`hlsl-prep: ${key} (${s.target} ${s.entry}): ${String(e.stderr || e).trim().split('\n').slice(0, 3).join(' | ')}`); }
}
console.log(`hlsl-prep: ${seen.size} sources, ${made} compiled now, ${failed} failed -> ${out}; ${spirv.size} SPIR-V modules`);
const csos = fs.readdirSync(out).filter((f) => f.endsWith('.cso')).map((f) => path.join(out, f));
try { if (csos.length || spvs.length) execFileSync(process.execPath, [path.join(root, 'tools/shader-prep.mjs'), ...csos, ...spvs, '--out', path.resolve(app, 'shaders')], { stdio: 'inherit' }); }
finally { fs.rmSync(tmp, { recursive: true, force: true }); }
leave(failed ? 1 : 0);
