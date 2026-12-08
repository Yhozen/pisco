// SPDX-License-Identifier: GPL-2.0-or-later
// Runs a dex2c wasm module (wasm32-wasip1, or wasip1-threads with an imported shared memory) in Node's WASI:
//   node run.mjs module.wasm [args...]
import { readFileSync } from 'node:fs';
import { WASI } from 'node:wasi';

const [path, ...args] = process.argv.slice(2);
const wasi = new WASI({ version: 'preview1', args: [path, ...args], env: process.env, returnOnExit: true });
const mod = await WebAssembly.compile(readFileSync(path));
const imports = { wasi_snapshot_preview1: wasi.wasiImport };
const memImport = WebAssembly.Module.imports(mod).find((i) => i.kind === 'memory');
let memory;
if (memImport) {
  memory = new WebAssembly.Memory({ initial: 256, maximum: 65536, shared: true });
  imports[memImport.module] = { [memImport.name]: memory };
}
const inst = await WebAssembly.instantiate(mod, imports);
process.exitCode = wasi.start(memory ? { exports: { ...inst.exports, memory } } : inst);
