// SPDX-License-Identifier: GPL-2.0-or-later
// tests/refresh.mjs: a present that waits for the display, on displays of several rates: web/gpu/refresh.js as the
// page uses it, with the app's side as rt/gpu_ring.c's rt_gpu_refresh_wait and rt/clock.c's rt_clock_vblank_wait
// have it (the same rules, written again here: the C is run by tests/gfx/d3d9-interval.sh in a browser. The one
// both sides must decide alike, whether a frame is a whole number of refreshes, is read from the C and compared).
// And the words of the ring's header they talk through each have a place of their own (rt/d3d12_cmd.h).
// An app's frames take it some milliseconds each. The page comes to a frame's present a little after it was made,
// or once its own work for the frame is done, and gives it a refresh (Refreshes.arrive): the frame is on the display
// at that one, and the app's present returns at the one the page says. Where a frame is not a whole number of the
// display's refreshes the app waits by its clock instead. For each case: the refreshes from one frame on the
// display to the next, the frames never on it (a later one came before the refresh), the presents the page held
// for a later refresh, what a frame took the app, and how long after the app began a frame it was on the display,
// in refreshes.
// No clock is read: the times are the test's own, in milliseconds.
import { readFileSync } from 'node:fs';
import { Refreshes, whole } from '../web/gpu/refresh.js';

let seed = 1;
const rnd = (below) => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return ((seed >>> 8) % 100000) / 100000 * below; };

// hz: the display's refreshes a second; period: what the app asks, microseconds a frame; work: [least, most] ms a
// frame takes it; page: [least, most] ms the page needs for a frame's records, its thread let go meanwhile (so that
// it counts the refreshes on time), 0: next to none; skip: one refresh in this many the page does not see (its
// thread was busy: nothing new is shown at it); stamp: the page's times of the refreshes come in whole multiples of
// this, ms; jitter: and this far off, ms; stop: every this many frames the refreshes stop (a page not shown) and
// begin again; hiccup: one frame in this many takes the app 20 ms and the page 36; frames
function run({ hz, period, work, page: cost = 0, skip = 0, stamp = 0, jitter = 0, stop = 0, hiccup = 0, frames }) {
  const T = 1000 / hz, P = period / 1000, last = Math.ceil((frames * Math.max(P, work[1], cost ? cost[1] : 0) * 1.5 + 3000) / T);
  // the refreshes the page sees, in order: ran[c] is the display's refresh that the page counts as c + 1
  const ran = []; for (let j = 1; j <= last; j++) if (!(skip && j % skip === 0)) ran.push(j);
  let seenTo = 0; const countAt = (t) => { while (seenTo < ran.length && ran[seenTo] * T <= t) seenTo++; return seenTo; };   // (t only grows)
  const timeOf = (count) => ran[count - 1] * T;
  // the page: its own count of the refreshes, up to the time it is at, and the time it has for each
  const page = new Refreshes(); let fed = 0;
  const stamped = (x) => { const y = x + (jitter ? rnd(2 * jitter) - jitter : 0); return stamp ? Math.round(y / stamp) * stamp : y; };
  const feed = (t) => { while (fed < ran.length && ran[fed] * T <= t) page.refresh(stamped(ran[fed++] * T)); };
  const out = { gaps: new Array(9).fill(0), unseen: 0, held: 0, waits: 0, clock: 0, mean: 0, lag: 0 };
  let t = 1000 + rnd(T), free = 0, before = 0, next = 0, onDisplay = -1, start = 0, lagged = 0;
  for (let k = 0; k < frames; k++) {
    const began = t;
    if (stop && k && k % stop === 0) { feed(t); page.stopped(); }
    const slow = hiccup && k % hiccup === 0;
    t += slow ? 20 : work[0] + rnd(work[1] - work[0]);
    feed(t);
    // what the app reads when it has made the present: the refreshes so far, and what one takes
    const now = countAt(t), n = whole(period, Math.round(page.ms * 1000));
    // the page comes to the present 0.2 to 1 ms after it was made, and not before it has shown the one before, nor
    // before its own work for the frame is done (begun when the app began the frame, or when the page was free)
    let at = Math.max(t + 0.2 + rnd(0.8), free, slow ? Math.max(began, free) + 36 : cost ? Math.max(began, free) + cost[0] + rnd(cost[1] - cost[0]) : 0);
    feed(at);
    const { slot, wake } = page.arrive(period), said = at;
    // (a rule gone wrong gives refreshes far ahead: said, not waited for without end)
    if (!(slot > 0 && slot <= page.count + 64 && wake <= slot && slot <= ran.length)) return { ...out, broken: `frame ${k} was given refresh ${slot} and its present ${wake}, the page at ${page.count}` };
    if (page.count + 1 < slot) { out.held++; while (page.count + 1 < slot) { at = timeOf(page.count + 1) + 0.05; feed(at); } }
    free = at;
    const shown = ran[slot - 1];   // the display's refresh it is on the display at
    if (k > 100) { if (shown === onDisplay) out.unseen++; else out.gaps[Math.min(shown - onDisplay, 9) - 1]++; lagged += (shown * T - began) / T; }
    onDisplay = shown;
    if (n) {
      // the app's wait, as rt_gpu_refresh_wait: none when as many refreshes as a frame takes have passed since the
      // last present returned; else until the page has come to the present; none again when they have passed by
      // then and the frame is on the display at the next refresh; else for the refresh the page says
      const was = t;
      if (now - before >= n) before = now;
      else {
        t = Math.max(t, said);
        const then = countAt(t);
        if (wake - then <= 1 && then - before >= n) before = then;
        else { t = Math.max(t, timeOf(wake) + 0.05); before = countAt(t); }
      }
      if (t > was + 1.1) out.waits++;
    } else {   // ... and by the clock where a frame is not a whole number of refreshes, as rt_clock_vblank_wait
      out.clock++;
      if (!next) next = t;
      next += P;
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
  const o = run(c), good = !o.broken && ok(o);
  const gaps = o.gaps.map((g, i) => (g ? `${i + 1}${i === 8 ? '+' : ''}: ${g}` : '')).filter(Boolean).join(', ') || '-';
  console.log(`${good ? 'ok  ' : 'FAIL'} ${name}: ${c.frames} frames, ${o.mean.toFixed(3)} ms each; on the display after ${gaps} refreshes, ${o.lag.toFixed(2)} after the app began them; ${o.unseen} never; ${o.held} held by the page, ${o.waits} presents waited${o.clock ? `, ${o.clock} by the clock` : ''}${o.broken ? `; ${o.broken}` : ''}${good ? '' : `: wanted ${want}`}`);
  if (!good) fails++;
}

// (what the two callers ask for 60 frames a second: Direct3D 9, rt/clock.c rt_clock_vblank_period; DXGI, rt/windows/dxgi_swapchain.c)
const P60 = 16667, P9 = 16666, P30 = 33333, quick = [3, 12], N = 20000;
for (let phase = 0; phase < 8; phase++) {   // eight starts: the app's first frame anywhere between two refreshes
  seed = 7919 * (phase + 1);
  // (a frame at every n-th refresh, none unseen, each on the display n refreshes after the app began it)
  const every = (n, hz) => (o) => only(o, n) && !o.unseen && !o.clock && near(o.mean, n * 1000 / hz, 0.0005) && near(o.lag, n, 0.01);
  check('a 60 Hz display', { hz: 60, period: P60, work: quick, frames: N }, (o) => every(1, 60)(o) && o.held <= 4, 'a frame at every refresh, shown at the one after the app began it');
  check('a 60 Hz display, Direct3D 9', { hz: 60, period: P9, work: quick, frames: N }, (o) => every(1, 60)(o) && o.held <= 4, 'a frame at every refresh');
  check('a 59.94 Hz display', { hz: 59.94, period: P60, work: quick, frames: N }, (o) => every(1, 59.94)(o) && o.held <= 4, 'a frame at every refresh for 333 s');
  check('a 59.94 Hz display, Direct3D 9', { hz: 59.94, period: P9, work: quick, frames: N }, (o) => every(1, 59.94)(o) && o.held <= 4, 'a frame at every refresh for 333 s');
  check('a 60.06 Hz display', { hz: 60.06, period: P60, work: quick, frames: N }, (o) => every(1, 60.06)(o) && o.held <= 4, 'a frame at every refresh for 333 s');
  check('a 120 Hz display', { hz: 120, period: P60, work: quick, frames: N }, every(2, 120), 'a frame at every second refresh');
  check('a 119.88 Hz display', { hz: 119.88, period: P60, work: quick, frames: N }, every(2, 119.88), 'a frame at every second refresh');
  check('a 240 Hz display', { hz: 240, period: P60, work: quick, frames: N }, every(4, 240), 'a frame at every fourth refresh');
  check('a 60 Hz display, 30 frames a second asked for', { hz: 60, period: P30, work: quick, frames: N / 2 }, every(2, 60), 'a frame at every second refresh');
  check('a 120 Hz display, 30 frames a second asked for', { hz: 120, period: P30, work: quick, frames: N / 2 }, every(4, 120), 'a frame at every fourth refresh');
  check('a 60 Hz display, Direct3D 9 with FOUR', { hz: 60, period: 4 * P9, work: quick, frames: N / 4 }, every(4, 60), 'a frame at every fourth refresh');
  // the edges of the 2 % allowed: 58.83 and 61.2 Hz are 60, at the display's own rate
  check('a 58.83 Hz display', { hz: 58.83, period: P60, work: quick, frames: N }, every(1, 58.83), 'a frame at every refresh');
  check('a 61.2 Hz display', { hz: 61.2, period: P60, work: quick, frames: N }, every(1, 61.2), 'a frame at every refresh');
  // the page's times of the refreshes in whole milliseconds (17, 17, 16 at 60 Hz), and a third of a millisecond off
  check('a 60 Hz display, its times in whole milliseconds', { hz: 60, period: P60, work: quick, stamp: 1, frames: N }, every(1, 60), 'a frame at every refresh');
  check('a 60 Hz display, its times in whole milliseconds, Direct3D 9', { hz: 60, period: P9, work: quick, stamp: 1, frames: N }, every(1, 60), 'a frame at every refresh');
  check('a 59.94 Hz display, its times in whole milliseconds, Direct3D 9', { hz: 59.94, period: P9, work: quick, stamp: 1, frames: N }, every(1, 59.94), 'a frame at every refresh');
  check('a 120 Hz display, its times in whole milliseconds', { hz: 120, period: P60, work: quick, stamp: 1, frames: N }, every(2, 120), 'a frame at every second refresh');
  check('a 240 Hz display, its times in whole milliseconds', { hz: 240, period: P60, work: quick, stamp: 1, frames: N }, every(4, 240), 'a frame at every fourth refresh');
  check('a 60 Hz display, its times up to 0.3 ms off', { hz: 60, period: P60, work: quick, jitter: 0.3, frames: N }, every(1, 60), 'a frame at every refresh');
  check('a 120 Hz display, its times up to 0.3 ms off', { hz: 120, period: P60, work: quick, jitter: 0.3, frames: N }, every(2, 120), 'a frame at every second refresh');
  // (a millisecond and a half off: what one takes is the mean of 32, and still within the 2 % of 60 Hz)
  check('a 60 Hz display, its times up to 1.5 ms off', { hz: 60, period: P60, work: quick, jitter: 1.5, frames: N }, every(1, 60), 'a frame at every refresh');
  // displays faster by a factor that is not a whole number: no number of refreshes is a frame. The app waits by its
  // clock and has the whole period for a frame, whatever the frame takes it within the period; the page gives each
  // frame the next refresh no frame has, and none is unseen
  for (const hz of [75, 90, 100, 144, 165, 61.3]) for (const work of [[3, 9], quick, [14, 16]]) {
    const most = Math.ceil(hz / 60 + (work[1] - work[0]) * hz / 1000) + 1;
    check(`a ${hz} Hz display, frames of ${work[0]} to ${work[1]} ms`, { hz, period: P60, work, frames: N }, (o) => o.clock === N && !o.unseen && near(o.mean, P60 / 1000, 0.0005) && o.gaps.every((g, i) => !g || i < most) && o.lag < hz / 60 + 1.6,
      `16.667 ms a frame by the clock, none unseen, ${most} refreshes apart at most`);
  }
  // ... and an app slower than it asks (17 to 20 ms) never waits there either
  for (const hz of [75, 100, 144]) check(`a ${hz} Hz display, frames of 17 to 20 ms`, { hz, period: P60, work: [17, 20], frames: N }, (o) => !o.unseen && o.waits <= 1 && !o.held && near(o.mean, 18.5, 0.01), 'no present after the first waits or is held, 18.5 ms a frame');
  // a display slower than the app asks: the app keeps its 60 a second by its clock, nothing is held, and a frame in
  // six is never seen (some more: the frames come as the app has drawn them, not evenly)
  check('a 50 Hz display', { hz: 50, period: P60, work: quick, frames: N }, (o) => !o.held && o.clock === N && near(o.mean, P60 / 1000, 0.0005) && o.unseen > N / 6.2 && o.unseen < N / 5 && only(o, 1, 2) && o.gaps[0] > 30 * o.gaps[1], '16.667 ms a frame, a frame in six never seen');
  check('a 58.8 Hz display', { hz: 58.8, period: P60, work: quick, frames: N }, (o) => !o.held && o.clock === N && near(o.mean, P60 / 1000, 0.0005) && o.unseen > N / 50 && o.unseen < N / 6, '16.667 ms a frame by the clock, a frame in fifty and more never seen');
  // an app that is late now and then (3 to 18 ms; one frame in eleven is longer than a refresh): a refresh shows no
  // new frame, none shows two, and the frames after are again on the display at the refresh after the app began them
  check('a 60 Hz display, frames up to 18 ms', { hz: 60, period: P60, work: [3, 18], frames: N }, (o) => only(o, 1, 2) && !o.unseen && o.gaps[1] > N / 12 && o.gaps[1] < N / 8 && o.lag < 1.3, 'frames one or two refreshes apart, none unseen');
  // an app slower than the display (a game's own limiter): nothing waits, and nothing is held
  check('a 60 Hz display, frames of 38 to 40 ms', { hz: 60, period: P60, work: [38, 40], frames: N / 4 }, (o) => only(o, 2, 3) && !o.unseen && !o.held && !o.waits && near(o.mean, 39, 0.01), 'no present waits or is held, 39 ms a frame');
  // ... and a little slower than it (17 to 20 ms): it does not wait for a refresh more after every frame
  check('a 60 Hz display, frames of 17 to 20 ms', { hz: 60, period: P60, work: [17, 20], frames: N }, (o) => only(o, 1, 2) && !o.unseen && !o.waits && near(o.mean, 18.5, 0.01), 'no present waits, 18.5 ms a frame');
  // a page slower than the display, an app that is not (the page needs 17 to 18 ms for a frame, or 19 to 23, and
  // counts its refreshes on time): the app has the page's rate, not two frames in three refreshes
  check('a 60 Hz display, a page of 17 to 18 ms a frame', { hz: 60, period: P60, work: [8, 10], page: [17, 18], frames: N }, (o) => only(o, 1, 2) && !o.unseen && near(o.mean, 17.5, 0.02), '17.5 ms a frame, none unseen');
  check('a 60 Hz display, a page of 19 to 23 ms a frame', { hz: 60, period: P60, work: [8, 10], page: [19, 23], frames: N }, (o) => only(o, 1, 2) && !o.unseen && near(o.mean, 21, 0.02), '21 ms a frame, none unseen');
  check('a 120 Hz display, a page of 17 to 18 ms a frame', { hz: 120, period: P60, work: [8, 10], page: [17, 18], frames: N }, (o) => only(o, 2, 3) && !o.unseen && near(o.mean, 17.5, 0.02), '17.5 ms a frame, none unseen');
  // one frame in 200 takes the app 20 ms and the page 36: the frames after it are again on the display at the refresh
  // after the app began them, not a refresh or two later for good (the app a frame ahead of a page that holds each)
  for (const [hz, n, work] of [[60, 1, quick], [120, 2, [3, 5]]]) check(`a ${hz} Hz display, a slow frame in 200`, { hz, period: P60, work, hiccup: 200, frames: N },
    (o) => !o.unseen && o.lag < n + 0.05 && o.held < (n === 1 ? N / 50 : N) && near(o.mean, n * 1000 / hz, 0.01), `each frame on the display ${n === 1 ? 'one refresh' : 'two refreshes'} after the app began it but for the slow ones`);
  // the page does not see one refresh in twenty: nothing new is shown at it, and no frame is lost
  check('a 60 Hz display, a refresh in twenty not seen by the page', { hz: 60, period: P60, work: quick, skip: 20, frames: N }, (o) => only(o, 1, 2) && !o.unseen && near(o.gaps[1], o.gaps[0] / 18, 0.1), 'a frame at every refresh the page sees');
  // the refreshes stop and begin again every 500 frames (the page was not shown): eight frames by the clock each
  // time, then a frame at every refresh again
  for (const [hz, n] of [[60, 1], [120, 2]]) check(`a ${hz} Hz display, the refreshes stopped every 500 frames`, { hz, period: P60, work: quick, stop: 500, frames: N },
    (o) => o.clock >= 3 * 39 && o.clock <= 12 * 39 && o.unseen <= 3 * 39 && near(o.mean, n * 1000 / hz, 0.002) && o.gaps.reduce((a, g, i) => a + (i + 1 === n ? 0 : g), 0) <= 4 * 39, `at most 12 frames by the clock after each stop, then a frame at every ${n === 1 ? '' : 'second '}refresh`);
}
// whether a frame is a whole number of refreshes: the page's rule and the runtime's are the same for every period
// and refresh (rt/gpu_ring.c's, its C read as JavaScript over whole numbers of any size)
{
  const c = /static u32 refreshes_a_frame\(u32 period, u32 refresh\) \{\n([\s\S]*?)\n\}/.exec(readFileSync(new URL('../rt/gpu_ring.c', import.meta.url), 'utf8'))?.[1];
  let inC = null, bad = 0, n = 0, first = '';
  try { inC = new Function('period', 'refresh', c.replace(/\((u64|u32)\)/g, '').replace(/\bu64 /g, 'let ').replace(/\b(\d+)\b/g, '$1n')); } catch { /* (said below) */ }
  const known = [[16666, 16683, 1], [16667, 16667, 1], [16667, 16998, 1], [16667, 17007, 0], [16667, 16340, 1], [16667, 16313, 0], [16666, 8333, 2], [16666, 6944, 0], [16666, 4167, 4], [16666, 20000, 0],
    [16667, 13333, 0], [33333, 16667, 2], [66664, 16683, 4], [16666, 0, 0], [16666, 40000, 0], [50000, 16667, 3], [16667, 2083, 8]];
  for (const [period, refresh, want] of known) { n++; if (whole(period, refresh) !== want) { bad++; first ||= `whole(${period}, ${refresh}) is ${whole(period, refresh)}, not ${want}`; } }
  if (inC) for (const period of [16666, 16667, 33333, 33334, 49998, 50001, 66664, 66668, 1000, 4000000]) for (let refresh = 0; refresh <= 70000; refresh += refresh < 2200 ? 1 : 7) {
    n++; const a = whole(period, refresh), b = Number(inC(BigInt(period), BigInt(refresh)));
    if (a !== b) { bad++; first ||= `a period of ${period} us, a refresh of ${refresh}: the page says ${a}, the runtime ${b}`; }
  }
  const good = inC && !bad;
  console.log(`${good ? 'ok  ' : 'FAIL'} a whole number of refreshes: the page and the runtime say the same in ${n} cases${inC ? '' : ' (rt/gpu_ring.c refreshes_a_frame was not found, or is no longer read as JavaScript)'}${first ? `; ${first}` : ''}`);
  if (!good) fails++;
}
// what a refresh takes is not known before eight were seen, nor after they stopped: nothing is held, and nothing waits
{
  const r = new Refreshes();
  for (let i = 1; i <= 8; i++) r.refresh(i * 10);
  const before = r.ms, unknown = r.arrive(20000);
  r.refresh(90);
  const known = r.ms, first = r.arrive(20000), second = r.arrive(20000), slower = r.arrive(9000);
  // (15 ms a frame is one refresh and a half: the next refresh no frame has, and the app's present waits for none)
  const other = r.arrive(15000), again = r.arrive(15000);
  r.stopped();
  const after = r.arrive(20000);
  const good = before === 0 && unknown.slot === 9 && unknown.wake === 8 && known === 10 && first.slot === 11 && first.wake === 11 && second.slot === 13 && second.wake === 13
    && slower.slot === 10 && slower.wake === 9 && other.slot === 11 && other.wake === 9 && again.slot === 12 && again.wake === 9 && r.ms === 0 && after.slot === 10 && after.wake === 9;
  console.log(`${good ? 'ok  ' : 'FAIL'} what a refresh takes: not known for the first eight, then ${known} ms: frames of 20 ms are two refreshes apart (${first.slot}, ${second.slot}), one of 9 ms is not held, those of 15 ms have a refresh each (${other.slot}, ${again.slot}) and their presents do not wait; not known again once they stopped`);
  if (!good) fails++;
}
// a refresh the page did not see is not what one takes: 32 of 10 ms with four of 20 among them are 10 ms
{
  const r = new Refreshes(); let t = 0;
  for (let i = 0; i < 40; i++) { t += i % 8 === 7 ? 20 : 10; r.refresh(t); }
  const good = Math.abs(r.ms - 10) < 1e-9;
  console.log(`${good ? 'ok  ' : 'FAIL'} what a refresh takes, one in eight not seen: ${r.ms} ms`);
  if (!good) fails++;
}
// The words of the ring's header the two sides talk through (rt/d3d12_cmd.h's GPU_H_*): each has a place of its own,
// inside the header. (Two branches each gave a new word the next free place, the same one, and the merge said
// nothing: the runtime read what the back end's device can do as what a refresh takes, a microsecond, and every
// present that waits for the display waited a quarter of a second.)
{
  const words = [...readFileSync(new URL('../rt/d3d12_cmd.h', import.meta.url), 'utf8').matchAll(/^#define GPU_H_(\w+) (\d+)$/gm)].map((m) => [m[1], +m[2]]);
  const size = words.find(([n]) => n === 'WORDS')?.[1], places = words.filter(([n]) => n !== 'WORDS');
  const shared = places.filter(([n, at]) => places.some(([m, other]) => m !== n && other === at)).map(([n, at]) => `${n} ${at}`);
  const outside = places.filter(([, at]) => !(at < size)).map(([n, at]) => `${n} ${at}`);
  const good = places.length >= 15 && !shared.length && !outside.length && ['REFRESH_US', 'REFRESHES', 'PACED', 'PACED_AT'].every((n) => places.some(([m]) => m === n));
  console.log(`${good ? 'ok  ' : 'FAIL'} the ring's header: ${places.length} words, each at a place of its own below ${size}${shared.length ? `; at the same place: ${shared.join(', ')}` : ''}${outside.length ? `; outside it: ${outside.join(', ')}` : ''}`);
  if (!good) fails++;
}
console.log(fails ? `FAIL: ${fails} cases` : 'PASS');
process.exit(fails ? 1 : 0);
