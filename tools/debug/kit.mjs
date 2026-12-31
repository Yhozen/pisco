// SPDX-License-Identifier: GPL-2.0-or-later
// A kit: a test for another computer, as one archive (docs/debug-runs.md#a-kit). It carries the Node that runs it, the hosts (web/),
// the native host's add-on, the debug launcher, what the steps file holds (an image, a program, files to compare with), the
// steps, and the places its runs are sent to. Nothing is installed there: its runs, and what a step writes, stay in the kit's
// folder. (Node keeps what it compiled of the hosts in the system's temporary folder, as for any program it runs.)
//   <name>-<system>-<arch>/run, send   (run.cmd, send.cmd on Windows) the steps, a debug run each; what could not be sent
//     node/           its Node: packaging/toolchain.lock's with Node's notice, or the program --node names (without one)
//     app/            web/, native/<the add-on and the libraries it loads from beside it>, tools/debug.mjs and what it needs, pisco's licences
//     held/<word>     what the steps file holds
//     steps.json, debug.json, kit.json
// A key is never put in a kit: a kit goes to computers of the developer's tailnet, which send to the developer's collector.
import { spawnSync } from 'node:child_process'; import crypto from 'node:crypto'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { placeAt } from './send.mjs'; import { launchesOf } from './steps.mjs';

const root = path.resolve(import.meta.dirname, '../..');
export const TARGETS = { 'darwin-arm64': 'arm64-macos', 'darwin-x64': 'x86_64-macos', 'linux-x64': 'x86_64-linux', 'linux-arm64': 'arm64-linux', 'win32-x64': 'windows' };
// (what the add-on loads from its own folder, web/gpu/native.mjs: the translator of DXIL, and Windows' compiler of it)
const BESIDE = { win32: ['pisco-dxil.dll', 'dxcompiler.dll', 'dxil.dll'], darwin: ['pisco-dxil.dylib'], linux: ['pisco-dxil.so'] };
const APP = ['web', 'tools/debug.mjs', 'tools/debug-run.mjs', 'tools/debug', 'LICENSE', 'LICENSES', 'LICENSING.md', 'THIRD_PARTY.md'];

// Node for a target, as the lock file names it: { version, url, sha256, dir, bin, license: { url, sha256 } }
export function nodeOf(lock, target) {
  const table = /^\[node\]\n((?:(?!\[).*\n?)*)/m.exec(lock)?.[1] ?? '', one = (key) => { const l = new RegExp(`^${key} = \\{(.*)\\}`, 'm').exec(table)?.[1]; return l ? Object.fromEntries([...l.matchAll(/(\w+) = "([^"]*)"/g)].map((m) => [m[1], m[2]])) : null; };
  const at = one(TARGETS[target] ?? ''), version = /^version = "([^"]+)"/m.exec(table)?.[1], license = one('license');
  if (!at?.url || !/^[0-9a-f]{64}$/.test(at.sha256 ?? '') || !version || !license?.url) throw new Error(`packaging/toolchain.lock names no Node for ${target}`);
  return { version, ...at, license };
}
// A file of the lock, fetched once into `cache` and kept only when its sha256 is the lock's
export async function fetched({ url, sha256 }, cache, { get = fetch, say = () => {} } = {}) {
  const file = path.join(cache, `${sha256.slice(0, 12)}-${path.basename(new URL(url).pathname)}`), sum = (f) => crypto.createHash('sha256').update(fs.readFileSync(f)).digest('hex');
  if (fs.existsSync(file) && sum(file) === sha256) return file;
  say(`debug: fetching ${url}`); const r = await get(url, { signal: AbortSignal.timeout(600_000) }); if (!r.ok) throw new Error(`${url}: ${r.status}`);
  fs.mkdirSync(cache, { recursive: true }); fs.writeFileSync(`${file}.part`, Buffer.from(await r.arrayBuffer()));
  const got = sum(`${file}.part`); if (got !== sha256) { fs.rmSync(`${file}.part`); throw new Error(`${url}: sha256 ${got}, packaging/toolchain.lock says ${sha256}: refused`); }
  fs.renameSync(`${file}.part`, file); return file;
}
const sh = (node) => (what) => `#!/bin/sh\n# A debug kit of pisco (docs/debug-runs.md). Everything stays in this folder.\nhere=$(cd "$(dirname "$0")" && pwd)\nexec ${node ? '"$here/node/bin/node"' : 'node'} "$here/app/tools/debug.mjs" ${what} "$@"\n`;
const cmd = (node) => (what) => `@echo off\r\nrem A debug kit of pisco (docs/debug-runs.md). Everything stays in this folder.\r\n${node ? '"%~dp0node\\node.exe"' : 'node'} "%~dp0app\\tools\\debug.mjs" ${what.replaceAll('$here/', '%~dp0').replaceAll('/', '\\')} %*\r\n`;
// A file or a folder as it is, and what a name is a link to when the name itself is one. A link inside a folder stays a link (a
// Mac's app is full of them), and must point into the folder: a kit carries files, and a link out of it would carry a path
const copy = (from, to) => fs.cpSync(fs.realpathSync(from), to, { recursive: true, mode: fs.constants.COPYFILE_FICLONE, verbatimSymlinks: true });
function linksOf(top, dir = top) {
  return fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    const at = path.join(dir, e.name); if (e.isDirectory()) return linksOf(top, at); if (!e.isSymbolicLink()) return [];
    const to = fs.readlinkSync(at), aim = path.resolve(dir, to); return path.isAbsolute(to) || path.relative(top, aim).startsWith('..') || !fs.existsSync(aim) ? [`${path.relative(top, at)} -> ${to}`] : [];
  });
}
const sizeOf = (d) => { const st = fs.lstatSync(d); return st.isDirectory() ? fs.readdirSync(d).reduce((n, f) => n + sizeOf(path.join(d, f)), 0) : st.size; };
// (every folder of a kit can be written in: a kit is removed as any folder is, here and on the other computer)
const opened = (d) => { fs.chmodSync(d, fs.statSync(d).mode | 0o700); for (const e of fs.readdirSync(d, { withFileTypes: true })) if (e.isDirectory()) opened(path.join(d, e.name)); };
const isKit = (dir) => { try { return JSON.parse(fs.readFileSync(path.join(dir, 'kit.json'), 'utf8')).format === 'pisco-debug-kit'; } catch { return false; } };
// (the archive says nothing of who made it: no name of a user or a group)
const nobody = () => (/bsdtar/.test(spawnSync('tar', ['--version'], { encoding: 'utf8' }).stdout ?? '') ? ['--uid', '0', '--gid', '0', '--uname', '', '--gname', ''] : ['--owner=0', '--group=0', '--numeric-owner']);

// Makes the kit of `plan` (steps.mjs's planOf) for `target` in `out`: its folder, and its archive beside it.
//   node: 'own' (the lock's, fetched once into `cache`), 'none' (the computer's own node runs it: 24 or later), or a Node program
//   addon: the native host's add-on for the target, a file of any name (else PISCO_NATIVE_GPU's when it is that one, else
//          target/native-gpu's); it is carried under the name the host looks for, with the libraries it loads from beside it
//   to: the addresses its runs are sent to; the first is where the archive is fetched from (a collector hands kits out)
// Answers { dir, archive, bytes, lines: what to paste on the other computer }
export async function makeKit({ plan, target = `${process.platform}-${process.arch}`, out, node = 'own', addon = null, to = [], cache = path.join(process.env.TOOLS || path.join(os.homedir(), 'tools'), 'node'), say = () => {}, get = fetch, env = process.env }) {
  if (!(target in TARGETS)) throw new Error(`no kit for ${target} (${Object.keys(TARGETS).join(', ')})`);
  const [system] = target.split('-'), win = system === 'win32', name = `${plan.name}-${target}`, dir = path.join(out, name), archive = path.join(out, `${name}.tgz`), launches = launchesOf(plan, system);
  if (!launches.length) throw new Error(`${plan.file}: no step for ${system}`);
  for (const u of to) placeAt(u);   // (an address alone: a kit carries no key)
  // what it needs is looked for before anything is made
  const needs = launches.some((l) => l.kind !== 'outside'), file = `pisco-native-gpu-${target}.node`, named = env.PISCO_NATIVE_GPU && path.basename(env.PISCO_NATIVE_GPU) === file ? env.PISCO_NATIVE_GPU : null, from = addon ?? named ?? path.join(root, 'target/native-gpu', file);
  if (needs && !fs.existsSync(from)) throw new Error(`${from} is not there: tools/build-native-gpu.sh${win ? ' windows' : ''} builds the native host's add-on for ${target} (docs/native-host.md), or --addon names it`);
  if (!['own', 'none'].includes(node) && !fs.existsSync(node)) throw new Error(`--node ${node}: not there`);
  // (what a step names must be in the kit: a path of this computer is nothing on the other one)
  const steps = plan.steps.filter((x) => [x.on ?? system].flat().includes(system)), carried = (x) => Object.hasOwn(plan.holds, /^\{([a-z][a-z0-9-]*)\}/.exec(x)?.[1] ?? '');
  for (const s of steps) {
    const not = (what, x) => { throw new Error(`${plan.file}: step "${s.name}": ${what} ${x} is not carried by a kit: name it in "holds", and write {its word}`); };
    if (s.expect !== undefined && !carried(s.expect)) not('"expect"', s.expect); for (const from of Object.values(s.copies ?? {})) if (!carried(from)) not('"copies"', from);
    const app = (s.run ?? s.check)?.[0]; if (app !== undefined && !carried(app)) not('the app', app);
  }
  const words = new Set([...JSON.stringify(steps).matchAll(/\{([a-z][a-z0-9-]*)\}/g)].map((m) => m[1])), held = Object.entries(plan.holds).filter(([w]) => words.has(w));
  for (const [word, at] of held) { const real = fs.realpathSync(at), out1 = fs.statSync(real).isDirectory() ? linksOf(real) : []; if (out1.length) throw new Error(`"holds": ${word}: ${out1[0]} is a link out of it${out1.length > 1 ? ` (and ${out1.length - 1} more)` : ''}: a kit carries the files of a folder, not what its links point at elsewhere`); }
  const pin = node === 'own' ? nodeOf(fs.readFileSync(path.join(root, 'packaging/toolchain.lock'), 'utf8'), target) : null, got = pin ? { node: await fetched(pin, cache, { get, say }), license: await fetched(pin.license, cache, { get, say }) } : null;
  // (a folder that is there is replaced only when it is a kit this made; one that could not be made whole is not left)
  if (fs.existsSync(dir)) { if (!isKit(dir)) throw new Error(`${dir} is there and is no kit: remove it, or name another --out`); opened(dir); fs.rmSync(dir, { recursive: true }); }
  const json = (name, what) => fs.writeFileSync(path.join(dir, name), `${JSON.stringify(what, null, 1)}\n`), commit = spawnSync('git', ['-C', root, 'rev-parse', '--short=12', 'HEAD'], { encoding: 'utf8' }).stdout?.trim() || null;
  fs.mkdirSync(path.join(dir, 'app/tools'), { recursive: true }); json('kit.json', { format: 'pisco-debug-kit', version: 1, name: plan.name, target, node: pin?.version ?? (node === 'none' ? null : path.basename(node)), commit, made: new Date().toISOString() });
  try {
    for (const f of APP) copy(path.join(root, f), path.join(dir, 'app', f));
    // (the add-on under the name the host looks for, whatever its file is called here; and the libraries it loads from beside it)
    if (needs) { fs.mkdirSync(path.join(dir, 'app/native')); copy(from, path.join(dir, 'app/native', file)); for (const f of BESIDE[system] ?? []) if (fs.existsSync(path.join(path.dirname(from), f))) copy(path.join(path.dirname(from), f), path.join(dir, 'app/native', f)); }
    if (node !== 'none') {
      const program = path.join(dir, win ? 'node/node.exe' : 'node/bin/node'); fs.mkdirSync(path.dirname(program), { recursive: true });
      if (!pin || win) copy(got?.node ?? node, program);
      else { const r = spawnSync('tar', ['-xzf', got.node, '-C', path.dirname(program), '--strip-components', '2', `${pin.dir}/${pin.bin}`], { encoding: 'utf8' }); if (r.status !== 0 || !fs.existsSync(program)) throw new Error(`${got.node}: no ${pin.bin} in it: ${r.stderr || r.error?.message}`); }
      if (pin) copy(got.license, path.join(dir, 'node/LICENSE')); if (!win) fs.chmodSync(program, 0o755);
    }
    // (of the steps, those of its system; of what the file holds, what they name)
    const holds = {};
    for (const [word, at] of held) { const whole = fs.statSync(at).isDirectory(); holds[word] = whole ? `held/${word}` : `held/${word}/${path.basename(at)}`; fs.mkdirSync(path.join(dir, 'held', whole ? '' : word), { recursive: true }); copy(at, path.join(dir, holds[word])); }
    json('steps.json', { name: plan.name, holds, steps }); json('debug.json', { to: to.map((url) => ({ url: url.replace(/\/+$/, '') })) });
    const script = (win ? cmd : sh)(node !== 'none'), places = '--runs "$here/runs" --places "$here/debug.json"';
    for (const [name2, what] of [['run', `steps ${places} "$here/steps.json"`], ['send', `send ${places}`]]) fs.writeFileSync(path.join(dir, win ? `${name2}.cmd` : name2), script(what), { mode: 0o755 });
    opened(dir);
  } catch (e) { try { opened(dir); } catch {} fs.rmSync(dir, { recursive: true, force: true }); throw e; }

  // (no file of macOS' own beside each file; the archive has its name once it is whole, since a collector hands it out)
  const mac = process.platform === 'darwin', r = spawnSync('tar', [...(mac ? ['--no-xattrs', '--no-mac-metadata'] : []), ...nobody(), '-czf', `${archive}.part`, '-C', out, name], { encoding: 'utf8', env: { ...env, COPYFILE_DISABLE: '1' } });
  if (r.status !== 0) { fs.rmSync(`${archive}.part`, { force: true }); throw new Error(`tar: ${r.stderr || r.error?.message}`); }
  fs.renameSync(`${archive}.part`, archive);
  const at = to[0] ? `${to[0].replace(/\/+$/, '')}/kits/${name}.tgz` : null;
  const lines = !at ? [] : win ? [`curl.exe -fo ${name}.tgz ${at}; tar -xf ${name}.tgz; .\\${name}\\run.cmd`] : [`curl -f ${at} | tar xz && ./${name}/run`];
  return { dir, archive, bytes: fs.statSync(archive).size, whole: sizeOf(dir), lines };
}
