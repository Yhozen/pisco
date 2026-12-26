// SPDX-License-Identifier: GPL-2.0-or-later
// The display's refreshes as a page sees them (requestAnimationFrame), and which of them each frame of an app that
// waits for the display is shown at (GPU_R_PRESENT's period, rt/d3d12_cmd.h: Direct3D 9's presentation interval,
// DXGI's sync interval).
// What a page draws is on the display from the refresh after, wherever between two refreshes it drew it. Of two
// frames drawn between the same two refreshes only the second is ever seen, and when none is drawn the one before
// stays a refresh longer. The app's own wait ends at a refresh (rt/clock.c vblank_due), but what it and the page
// take after that is not the same each frame, so frames come to the page unevenly. The page therefore holds one back,
// for a refresh at most as a rule, where drawing it at once would lose the frame before or show this one early:
// - on a display a whole number of times as fast as the app asks (60 Hz for 60 frames a second, 120 Hz, 240 Hz; 60 Hz
//   for 30; 2 % allowed, so 59.94 Hz is 60) each frame has the refresh that many after the frame before; on one
//   faster by another factor (75, 90, 144 Hz for 60), the next one no frame has;
// - a frame that comes after its refresh is shown at the next, and the frames after it are counted from there;
// - when TAKE_BACK frames in a row came earlier than they had to, the frames are a refresh or more behind the app for
//   nothing: they move forward by what the least early of them had to spare, and one frame is not seen for it;
// - on a display slower than the app asks (50 Hz for 60), or when no refreshes are seen, none is held, and some
//   frames are never seen.
// The app does not wait for any of this. backend.js never holds a frame when the app's next is there already.
// Nothing here reads a clock or waits: backend.js gives the times, and tests/refresh.mjs runs this against displays
// of other rates.
// The refreshes a frame of `period` us takes on a display whose refresh takes `refresh` us, where that is a whole
// number (2 % of the period allowed); else 0. rt/clock.c refreshes_a_frame is the same rule.
export const whole = (period, refresh) => {
  if (!refresh) return 0;
  const n = Math.floor((2 * period + refresh) / (2 * refresh));
  return Math.abs(n * refresh - period) * 50 <= period ? n : 0;
};
const TAKE_BACK = 32;   // half a second at 60 Hz: a spell of slow frames is over by then
export class Refreshes {
  constructor() {
    this.count = 0;      // the callbacks so far
    this.index = 0;      // the display's refreshes so far, by the callbacks' times: a page's thread is busy at some
    this.at = 0;         // the time of the last callback's refresh, ms
    this.ms = 0;         // what a refresh takes, ms (0: not known, fewer than 9 seen since they began)
    this.gaps = [];
    this.lates = [];     // how long after their refresh the last 32 callbacks ran, ms
    this.long = 0;       // callbacks in a row 100 ms and more apart
    this.paced = false;  // the last present has a refresh of its own:
    this.slot = 0;       // this one
    this.drawn = -1;     // `count` when a frame was drawn last: the same now, that frame is not on the display yet
    this.early = 0; this.least = 0; this.over = false;   // the frames in a row that came early, the least any had to spare; take it back now
  }
  // a callback, for the refresh at `ts` ms, that runs at `now`
  refresh(ts, now) {
    this.lates.push(Math.max(0, now - ts)); if (this.lates.length > 32) this.lates.shift();
    const gap = this.count ? ts - this.at : 0; this.at = ts; this.count++;
    this.index += this.ms && gap > 0 ? Math.max(1, Math.round(gap / this.ms)) : 1;
    // (100 ms or more: the page was not shown, or its thread was held; that is not what a refresh takes. Three in a
    // row, and it is not known any more: a page throttled to a few callbacks a second)
    if (!(gap > 0 && gap < 100)) { if (gap >= 100 && ++this.long >= 3) this.stopped(); return; }
    this.long = 0;
    this.gaps.push(gap); if (this.gaps.length > 32) this.gaps.shift();
    if (this.gaps.length < 8) return;
    // the mean of the last 32, without those far from their median (a refresh the page did not see is two). Not the
    // median itself: where the times come in whole milliseconds a 60 Hz display's are 17, 17, 16, and 17 ms is not 60 Hz
    const mid = [...this.gaps].sort((a, b) => a - b)[this.gaps.length >> 1]; let sum = 0, n = 0;
    for (const g of this.gaps) if (Math.abs(g - mid) <= mid / 2) { sum += g; n++; }
    this.ms = sum / n;
  }
  // they stopped (the page is not shown): what one takes is not known until 9 more have come
  stopped() { this.gaps.length = 0; this.ms = 0; this.long = 0; }
  // How long after its refresh a callback may still come: a little more than the latest of the last 32 did, at most
  // 0.4 of a refresh. What is drawn before it is on the display from that refresh; and one that has not come by then
  // was left out by the browser
  late() { return Math.min(Math.max(0, ...this.lates) + 0.05 * this.ms, 0.4 * this.ms); }
  // the refresh a frame drawn at `now` is on the display at
  next(now) { return this.index + 1 + (this.ms ? Math.max(0, Math.floor((now - this.at - this.late()) / this.ms)) : 0); }
  // a present has come, of an app that asks for a frame every `period` us (0: it does not wait for the display). A
  // callback that is due has run first: backend.js lets its thread go before it asks
  arrive(period, now) {
    const us = Math.round(this.ms * 1000), n = period ? whole(period, us) : 0, next = this.next(now);
    this.paced = !!us && (n > 0 || us < period); this.over = false;
    if (!this.paced) { this.slot = next; this.early = 0; return; }
    let turn = this.slot + (n || 1); const spare = turn - next;
    if (spare > 0) {
      this.least = this.early++ ? Math.min(this.least, spare) : spare;
      if (this.early >= TAKE_BACK) { turn -= this.least; this.early = 0; this.over = true; }
    } else this.early = 0;
    this.slot = Math.max(turn, next);
  }
  // how many ms from `now` the present that came last is still to be held at most, before it is asked again (0: draw
  // it). A callback may come first: ask again then
  hold(now) {
    if (!this.paced || !this.ms) return 0;
    // the frame before is not on the display yet: until its callback, or until that does not come any more
    const due = this.at + this.ms + this.late() - now;
    if (!this.over && this.drawn === this.count && due > 0) return due;
    // the refresh before its own has not come
    return this.next(now) < this.slot ? Math.max(due + (this.slot - 2 - this.index) * this.ms, 0.1) : 0;
  }
  // it is drawn (before its refresh: what the app asked no longer stands, or the app's next frame is there)
  draw(now) { this.drawn = this.count; if (this.paced) this.slot = Math.min(this.slot, this.next(now)); }
}
