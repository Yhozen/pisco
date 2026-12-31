// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/clock-threads.mjs (tests/clockthreads.sh): the app's clock in a page (web/clock.mjs) never goes back from one
// thread to another. Four threads read it, each over a clock as Chrome gives one: steps of 5 us, each thread's a few us off
// the others'. What a thread has read it tells the others; a read before a time told is a fault. Also without the word
// that the threads share, which must show the fault: else the test sees nothing.
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
import { appClock } from '../web/clock.mjs';
const N = 4, READS = 200000;
if (isMainThread) {
  // two clocks on one thread, one 5 us behind
  const at = (off) => ({ timeOrigin: 1000, now: () => 7 + off }), last = new BigInt64Array(new SharedArrayBuffer(8));
  const said = [appClock(1000, last, at(0.005))(), appClock(1000, last, at(0))(), appClock(1000, null, at(0))()];
  if (String(said) !== '7005,7005,7000') { console.log(`clocks 5 us apart said ${said}, not 7005,7005,7000`); process.exit(1); }
  let origins = 0; const counted = appClock(0, null, { get timeOrigin() { origins++; return 0; }, now: () => 1 }); counted(); counted();
  if (origins !== 1) { console.log(`timeOrigin was read ${origins} times`); process.exit(1); }
  const back = async (kept) => {
    const words = new SharedArrayBuffer(24), t0 = performance.timeOrigin;
    const all = await Promise.all([...Array(N)].map((_, i) => new Promise((ok, bad) => new Worker(new URL(import.meta.url), { workerData: { words, t0, kept, i } }).on('message', ok).on('error', bad))));
    return { back: all.reduce((n, r) => n + r.back, 0), most: Math.max(...all.map((r) => r.most)) };
  };
  const without = await back(false), withIt = await back(true);
  if (!without.back || withIt.back) { console.log(`reads before another thread's: ${without.back} without the shared word, ${withIt.back} with it (up to ${withIt.most} us)`); process.exit(1); }
  console.log(`four threads whose clocks are up to 5 us apart: no read before another thread's, of ${N * READS} (${without.back} without the word they share, by up to ${without.most} us)`);
} else {
  const { words, t0, kept, i } = workerData, told = new BigInt64Array(words, 8, 1), go = new Int32Array(words, 16, 1);
  const perf = { timeOrigin: performance.timeOrigin, now: () => Math.floor(performance.now() * 200) / 200 + (i % 2) * 0.005 };
  const us = appClock(t0, kept ? new BigInt64Array(words, 0, 1) : null, perf);
  let back = 0, most = 0; Atomics.add(go, 0, 1); while (Atomics.load(go, 0) < N);
  for (let k = 0; k < READS; k++) {
    const seen = Number(Atomics.load(told, 0)), t = Math.round(us());
    if (t < seen) { back++; most = Math.max(most, seen - t); }
    for (let was = seen; t > was;) { const w = Number(Atomics.compareExchange(told, 0, BigInt(was), BigInt(t))); if (w === was) break; was = w; }
  }
  parentPort.postMessage({ back, most });
}
