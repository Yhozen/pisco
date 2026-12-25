// SPDX-License-Identifier: GPL-2.0-or-later
// wait.mjs <probe.wasm>: a worker runs each lifted spin-wait on shared memory; this thread sets the word after
// 200 ms. A loop that still reads the word returns; one whose read was moved out of the loop never does.
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
import { readFileSync } from 'node:fs';
import { leave } from '../../web/leave.mjs';
if (isMainThread) {
  const memory = new WebAssembly.Memory({ initial: 32, maximum: 32, shared: true });
  const mod = new WebAssembly.Module(readFileSync(process.argv[2]));
  const at = new WebAssembly.Instance(mod, { env: { memory } }).exports.flag_at();
  let failed = 0;
  for (const [which, name] of [[0, 'wait_pause'], [1, 'wait_plain']]) {
    new Uint32Array(memory.buffer)[at / 4] = 0;
    const w = new Worker(new URL(import.meta.url), { workerData: { mod, memory, which } });
    const done = new Promise((res) => w.once('message', res));
    await new Promise((r) => setTimeout(r, 200));
    Atomics.store(new Uint32Array(memory.buffer), at / 4, 5);
    const r = await Promise.race([done, new Promise((r) => setTimeout(() => r('timeout'), 2000))]);
    console.log(`${name}: ${r === 'timeout' ? 'HANGS: the word was read once, before the loop' : 'returned ' + r}`);
    if (r === 'timeout') { failed = 1; await w.terminate(); }
  }
  leave(failed);
} else {
  const e = new WebAssembly.Instance(workerData.mod, { env: { memory: workerData.memory } }).exports;
  parentPort.postMessage(String(e.run(workerData.which)));
}
