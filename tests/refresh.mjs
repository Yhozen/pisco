// SPDX-License-Identifier: GPL-2.0-or-later
// tests/refresh.mjs: a present that waits for the display, on displays of several rates: web/gpu/refresh.js as the
// page uses it, with the app's side as rt/gpu_ring.c's rt_gpu_refresh_wait and rt/clock.c's rt_clock_vblank_wait
// have it (the same rules, written again here: the C is run by tests/gfx/d3d9-interval.sh in a browser).
// An app's frames take it some milliseconds each. The page comes to a frame's present a little after it was made,
// and gives it a refresh (Refreshes.arrive): the frame is on the display at that one, and the app's present returns
// at the one the page says. On a display slower than the app asks the app waits by its clock instead. For each
// case: the refreshes from one frame on the display to the next, the frames never on it (a later one came before
// the refresh), the presents the page held for a later refresh, what a frame took the app, and how long after the
// app began a frame it was on the display, in refreshes.
// No clock is read: the times are the test's own, in milliseconds.
import { Refreshes } from '../web/gpu/refresh.js';

let seed = 1;
const rnd = (below) => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return ((seed >>> 8) % 100000) / 100000 * below; };

// hz: the display's refreshes a second; period: what the app asks, ms a frame; work: [least, most] ms a frame takes
// it; skip: one refresh in this many the page does not see (its thread was busy: nothing new is shown at it); frames
function run({ hz, period, work, skip = 0, frames }) {
  const T = 1000 / hz, last = Math.ceil((frames * Math.max(period, work[1]) * 1.5 + 3000) / T);
  // the refreshes the page sees, in order: ran[c] is the display's refresh that the page counts as c + 1
  const ran = []; for (let j = 1; j <= last; j++) if (!(skip && j % skip === 0)) ran.push(j);
  let seenTo = 0; const countAt = (t) => { while (seenTo < ran.length && ran[seenTo] * T <= t) seenTo++; return seenTo; };   // (t only grows)
  const timeOf = (count) => ran[count - 1] * T;
  // the page: its own count of the refreshes, up to the time it is at
  const page = new Refreshes(); let fed = 0;
  const feed = (t) => { while (fed < ran.length && ran[fed] * T <= t) page.refresh(ran[fed++] * T); };
  const out = { gaps: new Array(9).fill(0), unseen: 0, held: 0, waits: 0, mean: 0, lag: 0 };
  let t = 1000 + rnd(T), free = 0, before = 0, next = 0, onDisplay = -1, start = 0, lagged = 0;
  for (let k = 0; k < frames; k++) {
    const began = t;
    t += work[0] + rnd(work[1] - work[0]);
    const now = countAt(t);   // (the refreshes the app sees when it has made the present)
    // the page comes to the present 0.2 to 1 ms after it was made, and not before it has shown the one before
    let at = Math.max(t + 0.2 + rnd(0.8), free);
    feed(at);
    const { slot, wake } = page.arrive(period), said = at;
    if (page.count + 1 < slot) { out.held++; while (page.count + 1 < slot) { at = timeOf(page.count + 1) + 0.05; feed(at); } }
    free = at;
    const shown = ran[slot - 1];   // the display's refresh it is on the display at
    if (k > 100) { if (shown === onDisplay) out.unseen++; else out.gaps[Math.min(shown - onDisplay, 9) - 1]++; lagged += (shown * T - began) / T; }
    onDisplay = shown;
    if (T <= period * 1.02) {
      // the app's wait, as rt_gpu_refresh_wait: none when as many refreshes as a frame takes have passed since the
      // last present returned; else until the page has come to the present, and then for the refresh it says
      const n = Math.max(1, Math.ceil(period * 0.98 / T));
      if (now - before >= n) before = now;
      else { const was = t; t = Math.max(t, said, timeOf(wake) + 0.05); if (t > was + 1.1) out.waits++; before = countAt(t); }
    } else {   // ... and by the clock on a slower display, as rt_clock_vblank_wait
      if (!next) next = t;
      next += period;
      if (next > t) { out.waits++; t = next; } else next = t;
    }
    if (k === 100) start = t;
    if (k === frames - 1) { out.mean = (t - start) / (k - 100); out.lag = lagged / (k - 100); }
  }
  return out;
}

let fails = 0;
const only = (o, ...ns) => o.gaps.every((g, i) => !g || ns.includes(i + 1));
const near = (x, want, part) => Math.abs(x - want) <= want * part;
function check(name, c, ok, want) {
  const o = run(c), good = ok(o);
  const gaps = o.gaps.map((g, i) => (g ? `${i + 1}${i === 8 ? '+' : ''}: ${g}` : '')).filter(Boolean).join(', ') || '-';
  console.log(`${good ? 'ok  ' : 'FAIL'} ${name}: ${c.frames} frames, ${o.mean.toFixed(3)} ms each; on the display after ${gaps} refreshes, ${o.lag.toFixed(2)} after the app began them; ${o.unseen} never; ${o.held} held by the page${good ? '' : `: wanted ${want}`}`);
  if (!good) fails++;
}

const P60 = 1000 / 60, P30 = 1000 / 30, quick = [3, 12], N = 20000;
for (let phase = 0; phase < 8; phase++) {   // eight starts: the app's first frame anywhere between two refreshes
  seed = 7919 * (phase + 1);
  // (a frame at every n-th refresh, none unseen, each on the display n refreshes after the app began it)
  const every = (n, hz) => (o) => only(o, n) && !o.unseen && near(o.mean, n * 1000 / hz, 0.0005) && near(o.lag, n, 0.01);
  check('a 60 Hz display', { hz: 60, period: P60, work: quick, frames: N }, (o) => every(1, 60)(o) && o.held <= 4, 'a frame at every refresh, shown at the one after the app began it');
  check('a 59.94 Hz display', { hz: 59.94, period: P60, work: quick, frames: N }, (o) => every(1, 59.94)(o) && o.held <= 4, 'a frame at every refresh for 333 s');
  check('a 60.06 Hz display', { hz: 60.06, period: P60, work: quick, frames: N }, (o) => every(1, 60.06)(o) && o.held <= 4, 'a frame at every refresh for 333 s');
  check('a 120 Hz display', { hz: 120, period: P60, work: quick, frames: N }, every(2, 120), 'a frame at every second refresh');
  check('a 119.88 Hz display', { hz: 119.88, period: P60, work: quick, frames: N }, every(2, 119.88), 'a frame at every second refresh');
  check('a 240 Hz display', { hz: 240, period: P60, work: quick, frames: N }, every(4, 240), 'a frame at every fourth refresh');
  check('a 60 Hz display, 30 frames a second asked for', { hz: 60, period: P30, work: quick, frames: N / 2 }, every(2, 60), 'a frame at every second refresh');
  check('a 120 Hz display, 30 frames a second asked for', { hz: 120, period: P30, work: quick, frames: N / 2 }, every(4, 120), 'a frame at every fourth refresh');
  // displays that are not a whole number of times as fast: the refresh nearest the frame's time, 60 frames a second on average
  check('a 144 Hz display', { hz: 144, period: P60, work: [3, 9], frames: N }, (o) => only(o, 2, 3) && !o.unseen && near(o.mean, P60, 0.0005) && near(o.gaps[1] / o.gaps[2], 1.5, 0.02), 'frames two and three refreshes apart, three to two, 16.667 ms each');
  check('a 165 Hz display', { hz: 165, period: P60, work: [3, 9], frames: N }, (o) => only(o, 2, 3) && !o.unseen && near(o.mean, P60, 0.0005) && near(o.gaps[2] / o.gaps[1], 3, 0.02), 'frames two and three refreshes apart, one to three, 16.667 ms each');
  check('a 75 Hz display', { hz: 75, period: P60, work: [3, 9], frames: N }, (o) => only(o, 1, 2) && !o.unseen && near(o.mean, P60, 0.0005) && near(o.gaps[0] / o.gaps[1], 3, 0.02), 'frames one and two refreshes apart, three to one, 16.667 ms each');
  // a display slower than the app asks: the app keeps its 60 a second by its clock, nothing is held, and a frame in
  // six is never seen (some more: the frames come as the app has drawn them, not evenly)
  check('a 50 Hz display', { hz: 50, period: P60, work: quick, frames: N }, (o) => !o.held && near(o.mean, P60, 0.0005) && o.unseen > N / 6.2 && o.unseen < N / 5 && only(o, 1, 2) && o.gaps[0] > 30 * o.gaps[1], '16.667 ms a frame, a frame in six never seen');
  // an app that is late now and then (3 to 18 ms; one frame in eleven is longer than a refresh): a refresh shows no
  // new frame, none shows two, and the frames after are again on the display at the refresh after the app began them
  check('a 60 Hz display, frames up to 18 ms', { hz: 60, period: P60, work: [3, 18], frames: N }, (o) => only(o, 1, 2) && !o.unseen && o.gaps[1] > N / 12 && o.gaps[1] < N / 8 && o.lag < 1.3, 'frames one or two refreshes apart, none unseen, none a refresh behind for long');
  // an app slower than the display (a game's own limiter): nothing waits, and nothing is held
  check('a 60 Hz display, frames of 38 to 40 ms', { hz: 60, period: P60, work: [38, 40], frames: N / 4 }, (o) => only(o, 2, 3) && !o.unseen && !o.held && !o.waits && near(o.mean, 39, 0.01), 'no present waits or is held, 39 ms a frame');
  // ... and a little slower than it (17 to 20 ms): it does not wait for a refresh more after every frame
  check('a 60 Hz display, frames of 17 to 20 ms', { hz: 60, period: P60, work: [17, 20], frames: N }, (o) => only(o, 1, 2) && !o.unseen && !o.waits && near(o.mean, 18.5, 0.01), 'no present waits, 18.5 ms a frame');
  // the page does not see one refresh in twenty: nothing new is shown at it, and no frame is lost
  check('a 60 Hz display, a refresh in twenty not seen by the page', { hz: 60, period: P60, work: quick, skip: 20, frames: N }, (o) => only(o, 1, 2) && !o.unseen && near(o.gaps[1], o.gaps[0] / 18, 0.1), 'a frame at every refresh the page saw');
}
// what a refresh takes is not known before eight were seen, nor after they stopped: nothing is held, and nothing waits
{
  const r = new Refreshes();
  for (let i = 1; i <= 8; i++) r.refresh(i * 10);
  const before = r.ms, unknown = r.arrive(20);
  r.refresh(90);
  const known = r.ms, first = r.arrive(20), second = r.arrive(20), slower = r.arrive(9);
  r.stopped();
  const after = r.arrive(20);
  const good = before === 0 && unknown.slot === 9 && unknown.wake === 8 && known === 10 && first.slot === 11 && first.wake === 11 && second.slot === 13 && second.wake === 13
    && slower.slot === 10 && slower.wake === 9 && r.ms === 0 && after.slot === 10 && after.wake === 9;
  console.log(`${good ? 'ok  ' : 'FAIL'} what a refresh takes: not known for the first eight, then ${known} ms: frames of 20 ms are two refreshes apart (${first.slot}, ${second.slot}), one of 9 ms is not held; not known again once they stop`);
  if (!good) fails++;
}
console.log(fails ? `FAIL: ${fails} cases` : 'PASS');
process.exit(fails ? 1 : 0);
