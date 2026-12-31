// SPDX-License-Identifier: GPL-2.0-or-later
// The display's refreshes, counted for the app: a present with a sync interval waits for the count to grow
// (rt/gpu_ring.c rt_gpu_refresh). A game is told of a display of 60 Hz and may move a step a frame, so on a faster one not
// every refresh counts: every second at 120 Hz, and about 62 a second at most at any other rate.
const PERIOD = 1000 / 62, EARLY = 2, BEHIND = 4;   // (ms: a refresh this much before its time counts; the time falls at most this much behind)
export function counter() {
  let due = -Infinity;
  return (t) => { if (t < due - EARLY) return false; due = Math.max(due + PERIOD, t + PERIOD - BEHIND); return true; };
}
// runs until the page goes. (A page that is not seen gets no frames: the count stands still, and the app goes by its clock)
export function countRefreshes(ring, word, frame = requestAnimationFrame) {
  const counts = counter(); let n = 0;
  const each = (t) => { if (counts(t)) ring.set(word, n = (n + 1) >>> 0 || 1); frame(each); };
  frame(each);
}
