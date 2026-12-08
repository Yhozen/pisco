// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/clang-wasm/run.mjs <clang-wasm.wasm> <argv0> [args...]: runs the multi-call module of
// tools/build-clang-wasm.sh under Node's WASI, argv0 saying which program it is (a path ending in clang, clang++ or
// wasm-ld). The host's / is the guest's /, so absolute paths are the same on both sides: a compile reads the same
// clang.cfg, headers and sysroot as wasi-sdk's own clang when argv0 is that clang's path. WASI has no current folder
// ("/" for wasi-libc): give paths whole. Exits with the program's code; CLANG_WASM_TIME=1 says the time taken on stderr.
import { readFileSync } from 'node:fs';
process.removeAllListeners('warning');   // (node:wasi is "experimental": said once per run, on stderr, where clang -### writes)
const { WASI } = await import('node:wasi');

const [mod, ...args] = process.argv.slice(2);
if (!mod || !args.length) { console.error('usage: run.mjs <clang-wasm.wasm> <argv0> [args...]'); process.exit(2); }
const t0 = performance.now();
const module = await WebAssembly.compile(readFileSync(mod));
const t1 = performance.now();
const wasi = new WASI({ version: 'preview1', args, env: { PATH: '/usr/bin:/bin' }, preopens: { '/': '/' }, returnOnExit: true });
const instance = await WebAssembly.instantiate(module, wasi.getImportObject());
const code = wasi.start(instance);
if (process.env.CLANG_WASM_TIME) console.error(`clang-wasm: compiled the module in ${((t1 - t0) / 1000).toFixed(1)} s, ran in ${((performance.now() - t1) / 1000).toFixed(1)} s`);
process.exitCode = code;
