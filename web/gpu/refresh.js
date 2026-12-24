// SPDX-License-Identifier: GPL-2.0-or-later
// The display's refreshes as a page sees them (requestAnimationFrame), and the presents that wait for the display
// (GPU_R_PRESENT's period, rt/d3d12_cmd.h: Direct3D 9's presentation interval, DXGI's sync interval).
// What a page draws is on the display from the refresh after, wherever between two refreshes it drew it. Of two
// frames drawn between the same two refreshes only the second is ever seen, and when none is drawn the one before
// stays a refresh longer. An app that waits by a clock, however exact, drifts through the display's refreshes and
// does both now and then. So each such present is given the refresh it is on the display at, no two the same one,
// and the app's present returns at that refresh (rt/gpu_ring.c rt_gpu_refresh_wait): it draws its next frame for
// the one after. Which refresh:
// - on a display a whole number of times as fast as the app asks (60 Hz for 60 frames a second, 120 Hz, 240 Hz; 60 Hz
//   for 30; 2 % allowed, so 59.94 Hz is 60): that many after the frame before, so every one, every second, every
//   fourth;
// - on another faster one (144 Hz for 60: 2.4 refreshes a frame): the one nearest the frame's time, so two refreshes
//   and three in turn, 60 frames a second on average;
// - the next one, when that is later: the frame came after its refresh (an app, or a page, slower than the display).
//   The app's present then does not wait for it;
// - on a display slower than the app asks (50 Hz for 60), or when no refreshes are seen: none. The frame is drawn at
//   once, the app waits by its clock (rt/clock.c), and some frames are never seen.
// Nothing here reads a clock or waits: backend.js gives the refreshes, and tests/refresh.mjs runs this against
// displays of other rates.
export class Refreshes {
  constructor() {
    this.count = 0;      // the refreshes so far: a frame drawn now is on the display at refresh count + 1
    this.at = 0;         // the time of the last, ms
    this.ms = 0;         // what one takes: the median of the last 32 (0: fewer than 8 seen since they began, not known)
    this.gaps = [];
    this.slot = 0;       // the refresh the last present that waits for the display is on the display at
    this.due = 0;        // the time the next one is for, ms (a display that is not a whole number of times as fast)
  }
  // a refresh, at `ts` ms
  refresh(ts) {
    const gap = this.count ? ts - this.at : 0; this.at = ts; this.count++;
    // (100 ms or more: the page was not shown, or its thread was held; that is not what a refresh takes)
    if (!(gap > 0 && gap < 100)) return;
    this.gaps.push(gap); if (this.gaps.length > 32) this.gaps.shift();
    if (this.gaps.length >= 8) this.ms = [...this.gaps].sort((a, b) => a - b)[this.gaps.length >> 1];
  }
  // they stopped (the page is not shown): what one takes is not known until 8 more have come
  stopped() { this.gaps.length = 0; this.ms = 0; }
  // A present of `period` ms a frame has come. slot: the refresh it is on the display at (the page draws it once
  // count + 1 is that); wake: the refresh its app's present returns at, the same one, or this one (no wait) when the
  // frame came after its refresh.
  arrive(period) {
    const next = this.count + 1;
    // (slower than asked: in whole microseconds, as the app's side reads it from the ring and decides the same)
    if (!this.ms || Math.round(this.ms * 1000) * 100 > Math.round(period * 1000) * 102) { this.slot = next; return { slot: next, wake: this.count }; }
    const n = Math.round(period / this.ms); let turn;   // turn: the refresh that was this frame's
    if (Math.abs(period - n * this.ms) <= 0.02 * period) turn = this.slot + n;
    else {
      turn = Math.max(this.slot + 1, this.count + Math.ceil((this.due - this.ms / 2 - this.at) / this.ms));
      this.due = (turn < next ? this.at + this.ms : this.due) + period;
    }
    this.slot = Math.max(turn, next);
    return { slot: this.slot, wake: turn < next ? this.count : this.slot };
  }
}
