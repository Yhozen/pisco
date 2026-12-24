// SPDX-License-Identifier: GPL-2.0-or-later
// The display's refreshes as a page sees them (requestAnimationFrame), and the presents that wait for the display
// (GPU_R_PRESENT's period, rt/d3d12_cmd.h: Direct3D 9's presentation interval, DXGI's sync interval).
// What a page draws is on the display from the refresh after, wherever between two refreshes it drew it. Of two
// frames drawn between the same two refreshes only the second is ever seen, and when none is drawn the one before
// stays a refresh longer. An app that waits by a clock, however exact, drifts through the display's refreshes and
// does both now and then. So each such present is given the refresh it is on the display at, no two the same one.
// Which refresh:
// - on a display a whole number of times as fast as the app asks (60 Hz for 60 frames a second, 120 Hz, 240 Hz; 60 Hz
//   for 30; 2 % allowed, so 59.94 Hz is 60): that many after the frame before, so every one, every second, every
//   fourth. The app's present returns at that refresh (rt/gpu_ring.c rt_gpu_refresh_wait) and it draws its next
//   frame for the one after;
// - the next one, when that is later: the frame came after its refresh (an app, or a page, slower than the display).
//   The app's present then does not wait for it;
// - on a display faster by another factor (75, 90, 144 Hz for 60): the next one no frame has. The app waits by its
//   clock (rt/clock.c), as it does where there is no display: no number of refreshes is a frame, so a present that
//   returned at one would leave the app less than the time it asked for;
// - on a display slower than the app asks (50 Hz for 60), or when no refreshes are seen: none. The frame is drawn at
//   once, the app waits by its clock, and some frames are never seen.
// whole() is the rule both sides decide by, in whole microseconds as rt/gpu_ring.c has it.
// Nothing here reads a clock or waits: backend.js gives the refreshes, and tests/refresh.mjs runs this against
// displays of other rates.
// The refreshes a frame of `period` us takes on a display whose refresh takes `refresh` us, where that is a whole
// number (2 % of the period allowed); else 0.
export const whole = (period, refresh) => {
  if (!refresh) return 0;
  const n = Math.floor((2 * period + refresh) / (2 * refresh));
  return Math.abs(n * refresh - period) * 50 <= period ? n : 0;
};
export class Refreshes {
  constructor() {
    this.count = 0;      // the refreshes so far: a frame drawn now is on the display at refresh count + 1
    this.at = 0;         // the time of the last, ms
    this.ms = 0;         // what one takes, ms (0: not known, fewer than 9 seen since they began: 8 times from one to the next)
    this.gaps = [];
    this.slot = 0;       // the refresh the last present that waits for the display is on the display at
  }
  // a refresh, at `ts` ms
  refresh(ts) {
    const gap = this.count ? ts - this.at : 0; this.at = ts; this.count++;
    // (100 ms or more: the page was not shown, or its thread was held; that is not what a refresh takes)
    if (!(gap > 0 && gap < 100)) return;
    this.gaps.push(gap); if (this.gaps.length > 32) this.gaps.shift();
    if (this.gaps.length < 8) return;
    // the mean of the last 32, without those far from their median (a refresh the page did not see is two). Not the
    // median itself: where the times come in whole milliseconds a 60 Hz display's are 17, 17, 16, and 17 ms is not 60 Hz
    const mid = [...this.gaps].sort((a, b) => a - b)[this.gaps.length >> 1]; let sum = 0, n = 0;
    for (const g of this.gaps) if (Math.abs(g - mid) <= mid / 2) { sum += g; n++; }
    this.ms = sum / n;
  }
  // they stopped (the page is not shown): what one takes is not known until 9 more have come
  stopped() { this.gaps.length = 0; this.ms = 0; }
  // A present of `period` us a frame has come. slot: the refresh it is on the display at (the page draws it once
  // count + 1 is that); wake: the refresh its app's present returns at, the same one, or this one (no wait) when the
  // frame came after its refresh, and always where the app waits by its clock.
  arrive(period) {
    const next = this.count + 1, us = Math.round(this.ms * 1000), n = whole(period, us);
    if (n) { const turn = this.slot + n; this.slot = Math.max(turn, next); return { slot: this.slot, wake: turn < next ? this.count : this.slot }; }
    this.slot = us && us < period ? Math.max(this.slot + 1, next) : next;
    return { slot: this.slot, wake: this.count };
  }
}
