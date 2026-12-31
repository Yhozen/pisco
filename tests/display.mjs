// SPDX-License-Identifier: GPL-2.0-or-later
// DISPLAY_HZ=<n> node --import ./tests/display.mjs web/run-node.mjs ...: gives the Node host a display that counts its
// refreshes as a page does (GPU_H_REFRESHES, by web/gpu/refresh.js's own count). The Node host has none, so its presents
// wait by the clock. DISPLAY_STOPS=<ms>: no more of them after so long, as in a tab that is hidden.
import { Worker, isMainThread, workerData } from 'node:worker_threads';
if (isMainThread) {
  let memory = null; const Memory = WebAssembly.Memory;
  WebAssembly.Memory = new Proxy(Memory, { construct(t, a) { const m = Reflect.construct(t, a); if (a[0]?.shared) memory ??= m; return m; } });
  const opened = new BroadcastChannel('pisco-gpu'); opened.unref();   // (web/run-node.mjs: a thread of the app opened the ring)
  opened.onmessage = (e) => {
    if (typeof e.data === 'object') return;
    new Worker(new URL(import.meta.url), { execArgv: [], workerData: { display: { memory, ring: e.data, hz: +process.env.DISPLAY_HZ, stops: +(process.env.DISPLAY_STOPS || Infinity) } } }).unref();
  };
} else if (workerData?.display) {
  const { memory, ring, hz, stops } = workerData.display;
  const [{ counter }, { GPU }] = await Promise.all([import('../web/gpu/refresh.js'), import('../web/gpu/cmd.gen.js')]);
  const words = new Int32Array(memory.buffer, ring, 16), never = new Int32Array(new SharedArrayBuffer(4)), counts = counter(), t0 = performance.now(); let n = 0;
  for (let i = 1; i * 1000 / hz < stops; i++) {
    const t = i * 1000 / hz, left = t0 + t - performance.now(); if (left > 0) Atomics.wait(never, 0, 0, left);
    if (counts(t)) { Atomics.store(words, GPU.H_REFRESHES, ++n); Atomics.notify(words, GPU.H_REFRESHES); }
  }
}
