// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/clock-threads.mjs (tests/clockthreads.sh): the app's clock in a page (web/clock.mjs) never goes back from one
// thread to another. Four threads read it, each over a clock as Chrome gives one: steps of 5 us, each thread's a step off
// the others'. What a thread has read it tells the others; a read before a time told is a fault. Also without the words
// that the threads share, which must show the fault: else the test sees nothing. Then beside a thread whose clock is 2 s
// ahead, one 2 s behind, and both: the four still agree, and no thread is told a time more than 1 ms off its own clock
// (it would stand still, or run away). And a thread of the page without the words is refused.
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
import { appClock, clockWords, pageClock } from '../web/clock.mjs';
const N = 4, READS = 200000;
const fail = (s) => { console.log(s); process.exit(1); };
if (isMainThread) {
  // on one thread, step by step: clocks 5 us apart, then one 2 s ahead that comes late, and one 2 s behind
  let t = 7; const at = (off) => ({ timeOrigin: 1000, now: () => t + off }), words = clockWords();
  const a = appClock(1000, words, at(0.005)), b = appClock(1000, words, at(0)), ahead = appClock(1000, words, at(2000)), behind = appClock(1000, words, at(-5));
  const said = [a(), b(), appClock(1000, null, at(0))(), ahead(), a(), b(), behind()]; t += 0.02; said.push(a(), b(), ahead(), behind(), b());
  const want = [7005, 7005, 7000, 2007000, 7005, 7005, 2000, 7025, 7025, 2007020, 2020, 7025];
  if (String(said) !== String(want)) fail(`clocks apart said ${said}, not ${want}`);
  // a thread put to sleep for 2 ms as it reads its clock, while another tells a later time: it is not astray, and stays at
  // the word (web/clock.mjs reads the word before the clock; the other way round it would leave)
  { let t = 1, nap = 0; const words = clockWords(), a = appClock(0, words, { timeOrigin: 0, now: () => t + 0.005 });
    const b = appClock(0, words, { timeOrigin: 0, now: () => { const x = t; if (nap) { t += nap; nap = 0; a(); } return x; } });
    a(); b(); nap = 2; b(); const one = a(), two = b(); if (two !== one) fail(`a thread that slept as it read its clock left the others: told ${two} after ${one}`); }
  let origins = 0; const counted = appClock(0, null, { get timeOrigin() { origins++; return 0; }, now: () => 1 }); counted(); counted();
  if (origins !== 1) fail(`timeOrigin was read ${origins} times`);
  let refused = false; try { pageClock(0, undefined); } catch { refused = true; } if (!refused) fail('a thread of the page without the shared words was not refused');
  const back = async (kept, astray = []) => {
    const words = clockWords(), told = new SharedArrayBuffer(16), t0 = performance.timeOrigin, offs = [...astray, ...Array(N).keys()].map((x, i) => (i < astray.length ? x : (x % 2) * 0.005));
    const all = await Promise.all(offs.map((off, i) => new Promise((ok, bad) => new Worker(new URL(import.meta.url), { workerData: { words: kept ? words : null, told, t0, off, i, first: astray.length, all: offs.length } }).on('message', ok).on('error', bad))));
    return { back: all.slice(astray.length).reduce((n, r) => n + r.back, 0), most: Math.max(...all.slice(astray.length).map((r) => r.most)), off: Math.max(...all.map((r) => r.off)) };
  };
  const without = await back(false); if (!without.back) fail('no read before another thread\'s without the shared words: the test sees nothing');
  for (const [name, astray] of [['the four alone', []], ['one 2 s ahead', [2000]], ['one 2 s behind', [-2000]], ['one 2 s ahead, one 2 s behind', [2000, -2000]]]) {
    const r = await back(true, astray);
    if (r.back) fail(`${name}: ${r.back} reads before another thread's, by up to ${r.most} us`);
    if (r.off > 1000) fail(`${name}: a thread was told a time ${r.off} us off its own clock`);
  }
  console.log(`four threads whose clocks are 5 us apart: no read before another thread's, of ${N * READS} (${without.back} without the words they share, by up to ${without.most} us), nor beside one 2 s ahead and one 2 s behind, and none held up`);
} else {
  const { words, told: shared, t0, off, i, first, all } = workerData, told = new BigInt64Array(shared, 0, 1), go = new Int32Array(shared, 8, 1);
  const perf = { timeOrigin: performance.timeOrigin, now: () => Math.floor(performance.now() * 200) / 200 + off }, own = () => Math.round((perf.timeOrigin - t0 + perf.now()) * 1000);
  const us = appClock(t0, words, perf);
  // the threads that are astray read first, one after the other: the four then find a word that is not theirs
  while (Atomics.load(go, 0) < Math.min(i, first)); us(); Atomics.add(go, 0, 1); while (Atomics.load(go, 0) < all); us(); Atomics.add(go, 0, 1); while (Atomics.load(go, 0) < 2 * all);
  let back = 0, most = 0, far = 0;
  for (let k = 0; k < READS; k++) {
    const seen = Number(Atomics.load(told, 0)), before = own(), t = Math.round(us()), after = own();
    far = Math.max(far, before - t, t - after); if (i < first) continue;
    if (t < seen) { back++; most = Math.max(most, seen - t); }
    for (let was = seen; t > was;) { const w = Number(Atomics.compareExchange(told, 0, BigInt(was), BigInt(t))); if (w === was) break; was = w; }
  }
  parentPort.postMessage({ back, most, off: far });
}
