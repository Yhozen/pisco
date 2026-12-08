// SPDX-License-Identifier: GPL-2.0-or-later
// node wasm.mjs <wasm.wasm> < runs > results: runs wasm.c's build under Node's WASI, stdin and stdout passed through
import { readFileSync } from 'node:fs';
import { WASI } from 'node:wasi';
const wasi = new WASI({ version: 'preview1', args: [], env: {}, stdin: 0, stdout: 1, stderr: 2, returnOnExit: true });
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), wasi.getImportObject());
process.exitCode = wasi.start(instance);
