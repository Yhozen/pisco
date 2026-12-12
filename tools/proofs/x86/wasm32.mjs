// SPDX-License-Identifier: GPL-2.0-or-later
// node wasm32.mjs <wasm32.wasm> < runs > results: wasm32.c's build (a reactor) under Node's WASI. Each Run32 record
// (run32.h, 224 bytes; seq32w.c's Seq32, as long as its w32_size says) from stdin goes into its memory, w32_run runs
// it, and the record comes back out to stdout. A trap ends that run only: the stack pointer is put back and
// w32_trapped marks the run stopped (5).
import { readFileSync, readSync, writeSync } from 'node:fs';
import { WASI } from 'node:wasi';
const wasi = new WASI({ version: 'preview1', args: [], env: {}, returnOnExit: true });
const { instance } = await WebAssembly.instantiate(readFileSync(process.argv[2]), wasi.getImportObject());
wasi.initialize(instance);
const e = instance.exports, at = e.w32_init(), sp = e.__stack_pointer.value;
const SIZE = e.w32_size ? e.w32_size() : 224, input = Buffer.alloc(SIZE * 8192), output = Buffer.alloc(SIZE * 8192);
if (!at) {
  console.error('wasm32: the program\'s data or stack is below the memory window\'s end: link it with a higher --global-base');
  process.exit(2);
}
let have = 0;
for (;;) {
  let got;
  try { got = readSync(0, input, have, input.length - have, null); } catch (err) { if (err.code === 'EAGAIN') continue; throw err; }
  have += got;
  const whole = have - have % SIZE, mem = new Uint8Array(e.memory.buffer);
  for (let off = 0; off < whole; off += SIZE) {
    mem.set(input.subarray(off, off + SIZE), at);
    try {
      if (e.w32_run()) { console.error('wasm32: a record for a form it does not have'); process.exit(2); }
    } catch (err) {
      if (!(err instanceof WebAssembly.RuntimeError)) throw err;
      e.__stack_pointer.value = sp; e.w32_trapped();
    }
    output.set(mem.subarray(at, at + SIZE), off);
  }
  for (let w = 0; w < whole;) w += writeSync(1, output, w, whole - w);
  input.copy(input, 0, whole, have); have -= whole;
  if (!got) break;
}
if (have) { console.error('wasm32: the runs end inside a record'); process.exit(2); }
