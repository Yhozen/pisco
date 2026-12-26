// SPDX-License-Identifier: GPL-2.0-or-later
// tests/refresh.mjs: a present that waits for the display, on displays of several rates. Three things run beside each
// other, in time of the test's own (no clock is read):
// - the display, whose refreshes are evenly apart, and the page's callback for each (requestAnimationFrame): a little
//   after its refresh, after what the page's thread is busy with, or never (the browser leaves some out);
// - the page, one thread: it comes to a frame when its present is there, works on it, gives it a refresh by
//   web/gpu/refresh.js and holds it as web/gpu/backend.js does, and draws it. What was drawn last when a callback
//   runs is on the display from that refresh;
// - the app: it draws a frame, presents it, waits while three are in flight, then for the display, by rt/clock.c's
//   own vblank_due (its C read as JavaScript over whole numbers of any size).
// Read for each case: the refreshes from one frame on the display to the next, the frames never on it, what a frame
// took the app, how long after the app began a frame it was on the display (in refreshes), and the longest a present
// took. Each case also runs with the wait by the clock alone (&pace=clock, or no refreshes seen), to compare.
// Then: the page's rule for a whole number of refreshes is the runtime's; and the ring header's words.
// node tests/refresh.mjs [part of a case's name]: only those, with both rows
import { readFileSync } from 'node:fs';
import { Refreshes, whole } from '../web/gpu/refresh.js';

const source = (path) => readFileSync(new URL(`../${path}`, import.meta.url), 'utf8');
let fails = 0; const say = (good, line) => { console.log(`${good ? 'ok  ' : 'FAIL'} ${line}`); if (!good) fails++; };
// a static function of rt/clock.c, of plain arithmetic, as JavaScript
const clock = source('rt/clock.c'), known = {};
for (const name of ['refreshes_a_frame', 'vblank_due']) {
  const m = new RegExp(`^static u64 ${name}\\(([^)]*)\\) \\{\\n([\\s\\S]*?)\\n\\}`, 'm').exec(clock);
  try { known[name] = new Function('refreshes_a_frame', ...m[1].split(',').map((a) => a.trim().replace(/^u64 /, '')), m[2].replace(/\bu64 /g, 'let ').replace(/\b(\d+)\b/g, '$1n')).bind(null, known.refreshes_a_frame); known[name](1n, 1n, 1n, 1n, 1n); }
  catch (e) { console.log(`FAIL rt/clock.c's ${name} was not found, or can no longer be read as JavaScript: ${e.message}`); process.exit(1); }
}
const due = (...us) => Number(known.vblank_due(...us.map((x) => BigInt(x))));

let seed = 1;
const rnd = (below) => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return ((seed >>> 8) % 100000) / 100000 * below; };
const between = ([a, b]) => a + rnd(b - a);
// what is to happen, in the order of its time (a heap)
class Events {
  constructor() { this.now = 0; this.q = []; this.made = 0; }
  before(a, b) { return a.t < b.t || (a.t === b.t && a.n < b.n); }
  at(t, run) {
    const e = { t: Math.max(t, this.now), n: this.made++, run }, q = this.q; let i = q.push(e) - 1;
    for (let p; i > 0 && this.before(e, q[p = (i - 1) >> 1]); i = p) q[i] = q[p];
    q[i] = e; return e;
  }
  step() {
    const q = this.q, top = q[0], e = q.pop();
    if (q.length) {
      let i = 0;
      for (let c; (c = 2 * i + 1) < q.length; i = c) { if (c + 1 < q.length && this.before(q[c + 1], q[c])) c++; if (!this.before(q[c], e)) break; q[i] = q[c]; }
      q[i] = e;
    }
    this.now = top.t; if (!top.off) top.run();
  }
}
// hz: the display's refreshes a second; period: what the app asks, microseconds a frame; work: [least, most] ms a
// frame takes it; page: the same of the page, once the present is there (`alongside`: from when the app began it);
// gpu: ms until the GPU is done with it; late: how long after its refresh a callback runs; skip: the part of the
// callbacks that never come; stamp, jitter: the times of the refreshes come in whole multiples of the one, up to the
// other off, ms; hidden: [every, for] ms the page is not shown, 'silent' if it is not told; rare: a callback only
// every so many ms (a page the browser throttles); hiccup: one frame in this many takes the app 20 ms more and the
// page 36; byClock: the refreshes are not counted (&pace=clock)
const START = 100;   // (the frames before what is read)
function run({ hz, period, work, page = [0.3, 0.8], alongside = false, gpu = 1, late = [0.1, 1.5], skip = 0, stamp = 0, jitter = 0, hidden = null, rare = 0, hiccup = 0, frames }, byClock) {
  const T = 1000 / hz, ev = new Events(), first = rnd(T), refreshes = new Refreshes(), head = { us: 0, at: 0, made: 0, presents: 0 };
  const o = { gaps: new Array(9).fill(0), unseen: 0, held: 0, waits: 0, lag: 0, longest: 0, mean: 0, seen: 0 };
  const begun = [], seen = new Uint8Array(frames + 2);
  let finished = false, shown = 0, before = -1;                      // the display: the frame the page drew last, the refresh the last new one came at
  let busy = false, pending = -1, wakePage = null, wakeHold = null;  // the page's thread
  let wakeApp = null, away = false, lastRare = 0;
  // ---- the display and the callbacks
  const tick = (j) => {
    const at = first + j * T; let ts = at + (jitter ? rnd(2 * jitter) - jitter : 0); if (stamp) ts = Math.round(ts / stamp) * stamp;
    if (!byClock) { refreshes.refresh(ts, ev.now); head.us = Math.round(refreshes.ms * 1000); head.at = Math.round(ts * 1000); }
    if (shown && !seen[shown]) {
      seen[shown] = 1;
      if (shown > START) { o.seen++; if (before >= 0) o.gaps[Math.min(j - before, 9) - 1]++; o.lag += (at - begun[shown]) / T; }
      before = j;
    }
    if (wakeHold) { const w = wakeHold; wakeHold = null; w(); }
  };
  const refresh = (j) => {
    if (finished) return;
    ev.at(first + (j + 1) * T, () => refresh(j + 1));
    if (hidden) {
      const now = ev.now > hidden[0] && ev.now % hidden[0] < hidden[1];
      if (now !== away) { away = now; if (away && hidden[2] !== 'silent') { refreshes.stopped(); head.us = 0; } }
      if (away) return;
    }
    if (rare && ev.now > 3000) { if (ev.now - lastRare < rare) return; lastRare = ev.now; }
    if (skip && rnd(1) < skip) return;
    ev.at(ev.now + between(late), () => { if (busy) pending = j; else tick(j); });
  };
  ev.at(first, () => refresh(0));
  // (backend.js's look for refreshes that stopped)
  { let count = 0, idle = 0; const look = () => { if (finished) return; idle = refreshes.count === count ? idle + 1 : 0; count = refreshes.count; if (idle >= 2 && refreshes.ms) { refreshes.stopped(); head.us = 0; } ev.at(ev.now + 100, look); }; ev.at(100, look); }
  const free = () => { busy = false; if (pending >= 0) { const j = pending; pending = -1; tick(j); } };
  // ---- the page
  let k = 0, freeAt = 0;
  const read = () => {
    if (k >= frames) { finished = true; return; }
    if (head.made <= k) { wakePage = read; return; }
    k++;
    const cost = hiccup && k % hiccup === 0 ? 36 : between(page);
    ev.at(ev.now + 0.05 + rnd(0.25), () => { busy = true; ev.at(alongside ? Math.max(ev.now + 0.1, Math.max(begun[k], freeAt) + cost) : ev.now + cost, present); });
  };
  const present = () => {
    let was = false;
    const ask = () => {
      const ms = byClock || head.made > k ? 0 : refreshes.hold(ev.now);
      if (ms > 0) {
        was = true;
        const again = () => { busy = true; ask(); }, timer = ev.at(ev.now + ms + rnd(1), () => { wakeHold = null; again(); });
        wakeHold = () => { timer.off = true; ev.at(ev.now + 0.02, again); };
        free(); return;
      }
      if (was) o.held++;
      refreshes.draw(ev.now); shown = k; freeAt = ev.now;
      const f = k; ev.at(ev.now + gpu, () => { head.presents = f; if (wakeApp) { const w = wakeApp; wakeApp = null; w(); } });
      free(); ev.at(ev.now + 0.02, read);
    };
    if (byClock || !refreshes.ms) { if (!byClock) refreshes.arrive(period, ev.now); ask(); return; }
    free(); ev.at(ev.now + 0.05, () => { busy = true; refreshes.arrive(period, ev.now); ask(); });   // (a callback that is due runs first)
  };
  // ---- the app
  let n = 0, last = 0, start = 0, end = 0;
  const frame = () => {
    if (n >= frames) return;
    begun[++n] = ev.now; if (n === START) start = ev.now;
    ev.at(ev.now + (hiccup && n % hiccup === 0 ? 20 : 0) + between(work), () => {
      const made = ev.now; head.made = n; if (wakePage) { const p = wakePage; wakePage = null; ev.at(ev.now, p); }
      const returned = () => { o.longest = Math.max(o.longest, ev.now - made); end = ev.now; frame(); };
      const wait = () => {
        if (n - head.presents > 3) { wakeApp = wait; return; }
        const now = Math.round(ev.now * 1000); last ||= now; last = due(last, now, period, head.us, Math.min(head.at, now));
        if (last > now) { o.waits++; ev.at(last / 1000 + 0.05 + rnd(0.35), returned); } else returned();
      };
      wait();
    });
  };
  ev.at(20, frame); ev.at(20, read);
  let left = 200 * frames; while (!finished && ev.q.length && left--) ev.step();
  if (!finished) return { ...o, broken: `the page is at frame ${k} of ${frames}, the app at ${n}` };
  for (let f = START + 1; f < frames - 4; f++) if (!seen[f]) o.unseen++;
  o.hz = hz; o.mean = (end - start) / (frames - START + 1); o.lag /= o.seen || 1; return o;
}

const only = process.argv[2], near = (x, want, part) => Math.abs(x - want) <= want * part;
const line = (o) => o.broken ?? `${o.mean.toFixed(2)} ms a frame; after ${o.gaps.map((g, i) => (g ? `${i + 1}${i === 8 ? '+' : ''}: ${g}` : '')).filter(Boolean).join(', ') || '-'} refreshes, ${o.lag.toFixed(2)} after the app began it; ${o.unseen} never; ${o.held} held, ${o.waits} waited, ${o.longest.toFixed(0)} ms the longest present`;
// `ok(o, c)`: o, on the display's refreshes; c, by the clock. For every case: no slower than by the clock (or than a
// display a little slower than the app asks), no more frames lost, and no present longer than the period, half a
// refresh once, as the wait goes from the clock's times to the display's, and what a sleep oversleeps (or, held up by
// a page or a GPU that is behind, than by the clock)
const N = 6000;
function check(name, c, ok, want, starts = 1) {
  if (only && !name.includes(only)) return;
  for (let i = 0; i < starts; i++) {
    const C = { frames: N, ...c }; seed = 7919 * (i + 1); const o = run(C, false); seed = 7919 * (i + 1); const by = run(C, true);
    const why = [o.broken && 'it did not come to its end', o.mean > Math.max(by.mean, Math.abs(1000 / c.hz / (c.period / 1000) - 1) < 0.02 ? 1000 / c.hz : 0) * 1.005 && 'slower than by the clock', o.unseen > by.unseen * 1.1 + N / 200 && 'more frames lost than by the clock',
      o.longest > Math.max(c.period / 1000 + 500 / c.hz, by.longest) + 1 && 'a present that took too long', !o.broken && !ok(o, by) && `not ${want}`].filter(Boolean);
    say(!why.length, `${name}: ${line(o)}${why.length ? ` (${why.join('; ')})` : ''}`);
    if (only || why.length) console.log(`       by the clock: ${line(by)}`);
    if (why.length) return;
  }
}
// ---- the cases
const P = 16666, quick = [3, 12], steady = [3, 5], part = (o, n) => o.gaps[n - 1] / o.gaps.reduce((a, b) => a + b, 0);
// a frame at every n-th refresh and none lost, but for `few` of them
const every = (n, few = 0) => (o) => part(o, n) >= 1 - few && o.unseen <= few * N && near(o.mean, n * 1000 / o.hz, 0.001);
check('60 Hz', { hz: 60, period: P, work: quick }, every(1), 'a frame at every refresh, none lost', 4);
check('59.94 Hz', { hz: 59.94, period: P, work: quick }, every(1), 'a frame at every refresh, none lost', 4);
check('60.06 Hz', { hz: 60.06, period: P, work: quick }, every(1), 'a frame at every refresh, none lost');
check('58.9 Hz, near the 2 % allowed', { hz: 58.9, period: P, work: quick }, every(1), 'a frame at every refresh, none lost');
check('120 Hz', { hz: 120, period: P, work: steady }, every(2, 0.005), 'a frame at every second refresh', 4);
check('240 Hz', { hz: 240, period: P, work: steady, late: [0.1, 0.8] }, every(4, 0.06), 'a frame at every fourth refresh');
check('60 Hz, 30 frames a second asked for', { hz: 60, period: 2 * P, work: quick }, every(2), 'a frame at every second refresh', 2);
check('60 Hz, 15 frames a second asked for, a page of 30 ms', { hz: 60, period: 4 * P, work: steady, page: [29, 31] }, every(4, 0.001), 'a frame at every fourth refresh');
check('60 Hz, its times in whole milliseconds', { hz: 60, period: P, work: quick, stamp: 1 }, every(1), 'a frame at every refresh, none lost');
check('120 Hz, its times in whole milliseconds', { hz: 120, period: P, work: steady, stamp: 1 }, every(2, 0.005), 'a frame at every second refresh');
check('60 Hz, its times up to 1.5 ms off', { hz: 60, period: P, work: quick, jitter: 1.5 }, every(1, 0.002), 'a frame at every refresh');
// callbacks up to 6 ms after their refresh, and none that never comes
check('60 Hz, callbacks up to 4 ms late', { hz: 60, period: P, work: quick, late: [0.5, 4] }, every(1, 0.001), 'a frame at every refresh', 2);
check('60 Hz, callbacks up to 6 ms late', { hz: 60, period: P, work: quick, late: [1, 6] }, every(1, 0.002), 'a frame at every refresh', 2);
// an app, or the page, that takes most of a refresh, or a little more now and then: together more than one
for (const app of [[4, 5], [11.5, 12.5]]) for (const page of [3, 6, 9, 12, 14]) check(`60 Hz, an app of ${app[1]} ms and a page of ${page}`, { hz: 60, period: P, work: app, page: [page - 0.5, page + 0.5] }, (o) => every(1, 0.002)(o) && o.lag < 2.01, 'a frame at every refresh, at most two after the app began it', 2);
check('60 Hz, an app of 3 to 18 ms', { hz: 60, period: P, work: [3, 18] }, every(1, 0.01), 'a frame at every refresh but one in a hundred', 2);
check('60 Hz, an app of 14 to 18 ms', { hz: 60, period: P, work: [14, 18] }, every(1, 0.01), 'a frame at every refresh but one in a hundred', 2);
check('60 Hz, an app of 15.5 to 16.5 ms', { hz: 60, period: P, work: [15.5, 16.5] }, every(1, 0.01), 'a frame at every refresh but one in a hundred');
// slower than the display: at its own rate, not at half the display's
check('60 Hz, an app of 17 to 20 ms', { hz: 60, period: P, work: [17, 20] }, (o) => near(o.mean, 18.5, 0.005) && !o.unseen && o.waits < 5, '18.5 ms a frame, no present waiting');
check('60 Hz, a page of 19 to 23 ms', { hz: 60, period: P, work: [8, 10], page: [19, 23] }, (o) => near(o.mean, 21.2, 0.01) && !o.unseen, 'the page\'s 21.2 ms a frame, none lost');
for (const hz of [60, 120]) check(`${hz} Hz, an app that holds itself to 25 frames a second`, { hz, period: P, work: [38, 40] }, (o) => near(o.mean, 39, 0.005) && !o.unseen && o.waits < 5, '39 ms a frame, no present waiting');
// one slow frame in 200: the frames after it are soon as close to the app as before it
check('60 Hz, a slow frame in 200', { hz: 60, period: P, work: quick, hiccup: 200 }, (o) => o.unseen < N / 80 && o.lag < 1.3 && part(o, 1) > 0.98, 'about two lost for each slow one, 1.3 refreshes after the app began it');
check('120 Hz, a slow frame in 200', { hz: 120, period: P, work: steady, hiccup: 200 }, (o) => o.unseen < N / 80 && o.lag < 1.8 && part(o, 2) > 0.94, 'about two lost for each slow one, 1.8 refreshes after the app began it');
// callbacks the browser leaves out: what comes between two is lost either way, and nothing waits for them
check('60 Hz, a callback in four left out', { hz: 60, period: P, work: quick, skip: 0.25 }, (o, by) => o.lag < 1.1 && o.unseen < 1.1 * by.unseen + 60, 'as many lost as by the clock, no more than 1.1 refreshes after the app began it');
check('60 Hz, a callback in fifty left out', { hz: 60, period: P, work: quick, skip: 0.02 }, (o) => o.lag < 1.1 && o.unseen < N / 40, 'the frames of those lost and no more');
// a frame is not a whole number of refreshes
for (const [hz, most] of [[75, 2], [90, 3], [144, 4], [165, 4]]) check(`${hz} Hz`, { hz, period: P, work: quick }, (o) => near(o.mean, 16.666, 0.001) && o.unseen <= 3 && o.gaps.slice(most).every((g) => g < N / 100), `16.67 ms a frame, none lost, ${most} refreshes apart at most`);
check('50 Hz', { hz: 50, period: P, work: quick }, (o) => near(o.mean, 16.666, 0.001) && !o.held && near(o.unseen, N / 6, 0.1), '16.67 ms a frame, one in six lost, none held');
// pages that are not shown, or hardly: no present waits for them
check('60 Hz, a page hidden for 3 s in 10', { hz: 60, period: P, work: quick, hidden: [10000, 3000] }, (o) => near(o.mean, 16.666, 0.002), '16.67 ms a frame');
check('60 Hz, a page out of sight for 3 s in 10, not told', { hz: 60, period: P, work: quick, hidden: [10000, 3000, 'silent'] }, (o) => near(o.mean, 16.666, 0.002), '16.67 ms a frame');
check('60 Hz, a callback every 150 ms', { hz: 60, period: P, work: quick, rare: 150 }, (o) => near(o.mean, 16.666, 0.002), '16.67 ms a frame');
if (only) process.exit(fails ? 1 : 0);
// ---- whether a frame is a whole number of refreshes: the page's rule and the runtime's are the same
{
  const told = [[16666, 16683, 1], [16667, 16667, 1], [16667, 16998, 1], [16667, 17007, 0], [16667, 16340, 1], [16667, 16313, 0], [16666, 8333, 2], [16666, 6944, 0], [16666, 4167, 4], [16666, 20000, 0],
    [16667, 13333, 0], [33333, 16667, 2], [66664, 16683, 4], [16666, 0, 0], [16666, 40000, 0], [50000, 16667, 3], [16667, 2083, 8]];
  let n = told.length, first = ''; for (const [period, refresh, want] of told) if (whole(period, refresh) !== want) first ||= `whole(${period}, ${refresh}) is ${whole(period, refresh)}, not ${want}`;
  for (const period of [16666, 16667, 33333, 49998, 66664, 66668, 1000]) for (let refresh = 0; refresh <= 70000; refresh += refresh < 2200 ? 7 : 31) {
    n++; const a = whole(period, refresh), b = Number(known.refreshes_a_frame(BigInt(period), BigInt(refresh))); if (a !== b) first ||= `a period of ${period} us, a refresh of ${refresh}: the page says ${a}, the runtime ${b}`;
  }
  say(!first, `a whole number of refreshes: the page and the runtime say the same in ${n} cases${first && `; ${first}`}`);
}
// ---- the app's wait: the time before it, its period, its refreshes (us), when it returns
{
  const told = [['by the clock, no refreshes seen', [1000000, 1005000, 16666, 0, 0], 1016666], ['late: no wait', [1000000, 1016666, 16666, 16667, 1016000], 1016666], ['at the refresh nearest its time, a little before', [1000000, 1005000, 16666, 16667, 999000], 1015667],
    ['a little after', [1000000, 1005000, 16666, 16667, 1001000], 1017667], ['the second at 120 Hz', [1000000, 1005000, 16666, 8333, 1000100], 1016766], ['at 75 Hz by the clock', [1000000, 1005000, 16666, 13333, 1000100], 1016666], ['the refresh nearest its time is over: at once', [1000000, 1016000, 16666, 16667, 999000], 1016000]];
  for (const [name, args, want] of told) { const got = due(...args); say(got === want, `the wait, ${name}: ${got}${got === want ? '' : `, not ${want}`}`); }
}
// ---- what a refresh takes: not known before nine were seen, nor once they stopped; and the clock's part of each frame
{
  const r = new Refreshes(), at = (i) => 1000 + i * 10; for (let i = 0; i < 8; i++) r.refresh(at(i), at(i) + 1);
  const before = r.ms; r.refresh(at(8), at(8) + 1); const known9 = r.ms;
  r.arrive(20000, at(8) + 2); const first = r.hold(at(8) + 2); r.draw(at(8) + 2);      // nothing before it: at once
  r.arrive(20000, at(8) + 3); const second = r.hold(at(8) + 3);                         // 20 ms a frame is two refreshes: held past the next one
  r.refresh(at(9), at(9) + 1); const third = r.hold(at(9) + 1);
  r.refresh(at(10), at(10) + 1); const fourth = r.hold(at(10) + 1); r.draw(at(10) + 1);
  r.arrive(0, at(10) + 2); const none = r.hold(at(10) + 2);                             // it does not wait for the display
  r.stopped(); r.arrive(20000, at(10) + 3); const after = r.hold(at(10) + 3);
  say(before === 0 && Math.abs(known9 - 10) < 1e-9 && first === 0 && second > 0 && third > 0 && fourth === 0 && none === 0 && after === 0 && r.ms === 0, `what a refresh takes: not known for the first eight, then ${known9} ms; the frames held: ${[first, second, third, fourth, none, after].map((x) => x.toFixed(1)).join(', ')} ms`);
  const missed = new Refreshes(); let t = 0; for (let i = 0; i < 40; i++) { t += i % 8 === 7 ? 20 : 10; missed.refresh(t, t); }
  say(Math.abs(missed.ms - 10) < 1e-9, `what a refresh takes, one in eight not seen: ${missed.ms} ms`);
}
// ---- the words of the ring's header (rt/d3d12_cmd.h's GPU_H_*): each has a place of its own, inside the header (two
// branches each gave a new word the next free place, the same one, and the merge said nothing); and the page's list,
// web/gpu/cmd.gen.js, is the header's
{
  const defines = [...source('rt/d3d12_cmd.h').matchAll(/^#define GPU_(\w+) (0x[0-9a-fA-F]+|\d+)u?\b/gm)].map((m) => [m[1], Number(m[2])]), words = defines.filter(([n]) => n.startsWith('H_') && n !== 'H_WORDS');
  const size = defines.find(([n]) => n === 'H_WORDS')?.[1], bad = words.filter(([n, at]) => !(at < size) || words.some(([m, other]) => m !== n && other === at)).map(([n, at]) => `${n} ${at}`);
  const { GPU } = await import('../web/gpu/cmd.gen.js'), stale = defines.filter(([n, v]) => GPU[n] !== v).map(([n]) => n);
  say(words.length >= 14 && !bad.length, `the ring's header: ${words.length} words, each at a place of its own below ${size}${bad.length ? `; not these: ${bad.join(', ')}` : ''}`);
  say(defines.length > 100 && !stale.length, `the page's list has the header's ${defines.length} numbers${stale.length ? `; not these: ${stale.slice(0, 5).join(', ')} (node tools/gen-cmd-js.mjs)` : ''}`);
}
console.log(fails ? `FAIL: ${fails} cases` : 'PASS');
process.exit(fails ? 1 : 0);
