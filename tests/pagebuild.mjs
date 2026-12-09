// SPDX-License-Identifier: GPL-2.0-or-later
// tests/pagebuild.mjs: `pisco page` (crates/pisco/src/page.rs) built for wasm32-wasip1 and run in Node's WASI, the
// way the tab will run it (docs/folded.md#bp1-pisco-in-phases). hello32 from its recipe:
//   1. `pisco page prepare`: the input checked and extracted, no job, the next phase "lift"
//   2. then lift, compile, link and pack, each phase's jobs run here as the tab's JavaScript will run them: the lifter
//      and clang natively, the link as `clang -###` prints its wasm-ld line (the driver is not run), each job's log
//      and `then` steps done by this script. The image must be the one `pisco build` makes of the same input (the
//      same manifest digest), built natively first with a cache of its own
// Needs target/wasm32-wasip1/release/pisco.wasm (cargo build --release --target wasm32-wasip1 -p pisco), the native
// lifter and pisco, wasi-sdk (WASI_SDK) and hello.exe for i686 (tests/run.sh build; PAGEBUILD_INPUT gives another).
// PAGEBUILD_PREPARE_ONLY=1 stops after 1. CLANG_WASM=<clang-wasm.wasm> (tools/build-clang-wasm.sh, BP4): every clang
// and wasm-ld job, and the -### of the link, run by that module in Node's WASI instead of wasi-sdk's programs (as
// many at a time as the machine has cores, as `pisco build` does), its --version line the build's; the times of
// `pisco build` and of the phases are said. JOBS: how many jobs at a time (default: the cores Node sees).
import { WASI } from 'node:wasi';
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync, spawn } from 'node:child_process';
import os from 'node:os';

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const T = path.join(root, 'out/pagebuild');
fs.rmSync(T, { recursive: true, force: true }); fs.mkdirSync(T, { recursive: true });
const fail = (m) => { console.log(m); process.exit(1); };
const wasm = path.join(root, 'target/wasm32-wasip1/release/pisco.wasm');
if (!fs.existsSync(wasm)) fail(`${wasm} is not built (cargo build --release --target wasm32-wasip1 -p pisco)`);
const input = path.resolve(process.env.PAGEBUILD_INPUT || path.join(root, 'fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe'));
if (!fs.existsSync(input)) fail(`${input}: not built (tests/run.sh build)`);
const host = { 'linux-x64': 'x86_64-linux', 'linux-arm64': 'arm64-linux', 'darwin-arm64': 'arm64-macos', 'darwin-x64': 'x86_64-macos' }[`${process.platform}-${process.arch}`];
const sdk = process.env.WASI_SDK || path.join(process.env.HOME, `tools/wasi-sdk-34.0-${host}`);
const clang = path.join(sdk, 'bin/clang');
const lifter = path.join(root, 'target/release/lifter');
// with CLANG_WASM, a tool's argv run by the module: argv[0] the native path (the same clang.cfg, headers and sysroot);
// WASI has no current folder, so clang is told it and given its output's path whole
const clangWasm = process.env.CLANG_WASM && path.resolve(process.env.CLANG_WASM);
const viaWasm = (argv, cwd) => {
  if (!clangWasm) return argv;
  const a = [...argv]; const o = a.indexOf('-o');
  if (cwd && o > 0 && !path.isAbsolute(a[o + 1])) a[o + 1] = path.join(cwd, a[o + 1]);
  if (cwd && /clang(\+\+)?$/.test(a[0])) a.splice(1, 0, `-working-directory=${cwd}`);
  return [process.execPath, path.join(root, 'tools/clang-wasm/run.mjs'), clangWasm, ...a];
};
const clangVersion = spawnSync(viaWasm([clang, '--version'])[0], viaWasm([clang, '--version']).slice(1), { encoding: 'utf8' }).stdout.split('\n')[0];

// pisco natively, for the reference digest (and the 32-bit import libraries' tables in out/apis/i686, which the page
// reads as a kit's)
const tn = performance.now();
const native = spawnSync(path.join(root, 'target/release/pisco'), ['build', 'recipes/hello32', '--input', `program=${input}`, '--out', path.join(T, 'native'), '--cache', path.join(T, 'native-cache')], { cwd: root, encoding: 'utf8' });
if (native.status !== 0) fail(`pisco build failed: ${native.stderr.split('\n').slice(-4).join('\n')}`);
const want = native.stdout.trim().split('\n').pop();
const nativeSeconds = (performance.now() - tn) / 1000;
fs.writeFileSync(path.join(T, 'native.seconds'), nativeSeconds.toFixed(1));   // (for tests/pagebuild-builder.mjs: pisco build from an empty cache)

const module = await WebAssembly.compile(fs.readFileSync(wasm));
const request = path.join(T, 'request.json');
fs.writeFileSync(request, JSON.stringify({ root, recipe: path.join(root, 'recipes/hello32'), inputs: { program: input }, cache: path.join(T, 'cache'), out: path.join(T, 'image'),
  tools: { clang, lifter, clang_version: clangVersion } }, null, 2));
// one phase: pisco.wasm in WASI over this machine's files at the same paths
async function phase(name) {
  const out = path.join(T, `${name}.json`), err = path.join(T, `${name}.log`);
  const [o, e] = [fs.openSync(out, 'w'), fs.openSync(err, 'w')];
  const dirs = { [root]: root }; if (!input.startsWith(root + '/')) dirs[path.dirname(input)] = path.dirname(input);
  const wasi = new WASI({ version: 'preview1', args: ['pisco', 'page', name, request], env: {}, preopens: dirs, stdout: o, stderr: e, returnOnExit: true });
  const t0 = performance.now();
  const code = wasi.start(await WebAssembly.instantiate(module, wasi.getImportObject()));
  fs.closeSync(o); fs.closeSync(e);
  if (code !== 0) fail(`pisco page ${name}: exit ${code}: ${fs.readFileSync(err, 'utf8').trim().split('\n').slice(-3).join('\n')}`);
  return { ...JSON.parse(fs.readFileSync(out, 'utf8')), ms: performance.now() - t0 };
}
// a job as the tab will run it: its program, its log, then its `then` steps
const run = (argv, opts) => new Promise((ok) => {
  const c = spawn(argv[0], argv.slice(1), opts); const out = [], err = [];
  c.stdout.on('data', (d) => out.push(d)); c.stderr.on('data', (d) => err.push(d));
  c.on('close', (status) => ok({ status, stdout: Buffer.concat(out), stderr: Buffer.concat(err) }));
});
async function job(j) {
  let argv = j.argv;
  if (j.tool === 'clang' && !argv.includes('-c')) {
    // a link: the driver says what it would run (-###), and that wasm-ld line is run
    const hash = viaWasm([argv[0], '-###', ...argv.slice(1)], j.cwd);
    const r = spawnSync(hash[0], hash.slice(1), { cwd: j.cwd || root, encoding: 'utf8' });
    const line = r.stderr.split('\n').filter((l) => /^ "/.test(l)).pop();
    if (!line || !/wasm-ld"/.test(line.split('" ')[0] + '"')) fail(`clang -### gave no wasm-ld line:\n${r.stderr}`);
    argv = [...line.matchAll(/"((?:[^"\\]|\\.)*)"/g)].map((m) => m[1].replace(/\\(.)/g, '$1'));
  }
  if (j.tool !== 'lifter') argv = viaWasm(argv, j.cwd);
  const r = await run(argv, { cwd: j.cwd || root, env: { ...process.env, ...Object.fromEntries(Object.entries(j.env).filter(([, v]) => v !== null)) } });
  if (j.log) fs.writeFileSync(j.log, Buffer.concat([r.stdout || Buffer.alloc(0), r.stderr || Buffer.alloc(0)]));
  if (r.status !== 0) fail(`job ${j.id} (${j.tool} ${j.what}) failed: ${String(r.stderr).split('\n').slice(0, 4).join('\n')}`);
  for (const t of j.then) { if (t.rename) fs.renameSync(t.rename[0], t.rename[1]); else if (t.touch) fs.writeFileSync(t.touch, ''); }
}

// 1. prepare
const p = await phase('prepare');
if (p.phase !== 'prepare' || p.next !== 'lift' || p.jobs.length !== 0 || p.app !== 'hello32') fail(`pisco page prepare: ${JSON.stringify(p)}`);
const extracted = fs.readdirSync(path.join(T, 'cache/extract'));
if (extracted.length !== 1) fail(`pisco page prepare: the extraction is not in the cache (${extracted})`);
console.log(`pisco page prepare in Node's WASI: hello32's input checked and extracted (${(p.ms / 1000).toFixed(1)} s), no job; next: lift`);
if (process.env.PAGEBUILD_PREPARE_ONLY) process.exit(0);

// 2. the other phases, their jobs run here (a pool of as many as the machine has, as the tab's workers)
let last = p; const counts = []; const t0 = performance.now();
const pool = Math.max(1, Number(process.env.JOBS) || os.availableParallelism());
for (const name of ['lift', 'compile', 'link', 'pack']) {
  if (last.next !== name) fail(`after ${last.phase}, next is ${last.next}, not ${name}`);
  const tp = performance.now();
  last = await phase(name);
  const queue = [...last.jobs];
  await Promise.all(Array.from({ length: pool }, async () => { while (queue.length) await job(queue.shift()); }));
  counts.push(`${name} ${last.jobs.length} in ${((performance.now() - tp) / 1000).toFixed(1)} s`);
}
if (last.next !== null || !last.manifest) fail(`pisco page pack: no image: ${JSON.stringify(last)}`);
if (last.manifest !== want) fail(`the page's image ${last.manifest}, pisco build's ${want}`);
console.log(`the other phases' jobs run here (${counts.join(', ')}${clangWasm ? `; clang and wasm-ld: ${path.basename(clangWasm)} in Node's WASI, ${pool} at a time` : ''}): manifest ${last.manifest}, pisco build's`);
if (clangWasm) console.log(`times: pisco build ${nativeSeconds.toFixed(1)} s natively; the page's phases from lift to pack ${((performance.now() - t0) / 1000).toFixed(1)} s (prepare ${(p.ms / 1000).toFixed(1)} s)`);
