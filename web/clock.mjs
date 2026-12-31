// SPDX-License-Identifier: GPL-2.0-or-later
// The app's monotonic clock for one of its threads (`now_us`, docs/spec/host.md): microseconds since t0, a
// performance.timeOrigin, so that the workers, whose performance.now() each counts from its own start, read one clock.
// Asking for timeOrigin costs as much as now(), so it is read once. The date is another clock (Date.now()).
// words: what a page's threads share (clockWords()), or none. A browser rounds each worker's clock by itself: in Chrome
// one thread's was 5 us, one of its steps, behind another's, so a thread could read a time before one that another had
// already read. With a word, the latest time told is told again until the thread's own clock is past it.
// Only for clocks that nearly agree: a thread more than NEAR behind its word leaves it for the next one, for good. So the
// threads that agree meet at one word, one whose clock is seconds off has another, nobody is held up for more than NEAR,
// and past the last word a thread has its own clock alone. (WebKit's source makes timeOrigin from the date of the moment: a worker
// started after the date was set would be such a thread.) The word is read before the clock: a thread that is put to
// sleep between the two is ahead of it then, not behind.
const NEAR = 1000, WORDS = 4, APART = 8;   // (us; how many; each on a cache line of its own)
export const clockWords = () => new BigInt64Array(new SharedArrayBuffer(8 * WORDS * APART)).fill(-(2n ** 53n));   // (no time told yet)
export function appClock(t0, words = null, perf = performance) {
  const origin = perf.timeOrigin - t0;
  if (!words) return () => (origin + perf.now()) * 1000;
  let at = 0, told = -Infinity;   // (told: a thread's own time never goes back, when it leaves a word either)
  return () => {
    while (at < words.length) {
      let was = Number(Atomics.load(words, at)); const now = Math.round((origin + perf.now()) * 1000);
      if (was - now > NEAR) { at += APART; continue; }
      while (now > was) { const w = Number(Atomics.compareExchange(words, at, BigInt(was), BigInt(now))); if (w === was) break; was = w; if (w >= now) was = now; }
      return told = Math.max(told, was, now);
    }
    return told = Math.max(told, Math.round((origin + perf.now()) * 1000));
  };
}
// the page's threads' clock: without the words it would be wrong and nobody would see it
export function pageClock(t0, words) { if (!words) throw new Error('a thread of the page without the words its clock shares (web/clock.mjs)'); return appClock(t0, words); }
