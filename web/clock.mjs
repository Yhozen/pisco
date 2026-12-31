// SPDX-License-Identifier: GPL-2.0-or-later
// The app's monotonic clock for one of its threads (`now_us`, docs/spec/host.md): microseconds since t0, a
// performance.timeOrigin, so that the workers, whose performance.now() each counts from its own start, read one clock.
// timeOrigin never changes in a worker's life (nor in a tab that was frozen), and asking for it costs as much as now():
// it is read once. The date is another clock (Date.now()).
// last: a word that all the app's threads share (a BigInt64Array of 1), or none. A browser rounds each thread's clock by
// itself: in Chrome one thread's was 5 us, one of its steps, behind another's, so a thread could read a time before one that
// another had already read. With the word, the latest time told is told again until the thread's own clock is past it.
export function appClock(t0, last = null, perf = performance) {
  const origin = perf.timeOrigin - t0;
  if (!last) return () => (origin + perf.now()) * 1000;
  return () => {
    const now = Math.round((origin + perf.now()) * 1000);
    for (let was = Number(Atomics.load(last, 0)); ;) {
      if (now <= was) return was;
      const w = Number(Atomics.compareExchange(last, 0, BigInt(was), BigInt(now))); if (w === was) return now; was = w;
    }
  };
}
