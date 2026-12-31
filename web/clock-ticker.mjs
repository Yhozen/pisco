// SPDX-License-Identifier: GPL-2.0-or-later
// The host's clock, written to a word of the app's memory (rt/clock.c, rt_host_us): an engine reads its clock millions
// of times a second, and each read of the host's (`now_us`) is a call into JavaScript. Once a thread of the app reads
// it that often the runtime asks for this ticker (`clock_ticker`, docs/spec/host.md): a thread of its own that writes
// the host's clock in microseconds, as `now_us` gives it, every PERIOD ms or so; the app's reads are then a load of
// that word. It raises the word, never lowers it: a reader that found it standing may have raised it already.
// The page runs tick() in a worker of web/browser/clock-ticker.js (started by main.js) with { memory, word, t0, stop },
// t0 being the performance.timeOrigin `now_us` counts from. Node's host (web/run-node.mjs) runs it in a worker of its
// own file, which the Bun host (tools/build-host.sh) carries in its one program, where a worker of another file is not.
// stop (an Int32Array of 2 on shared memory, or none): once its first word is not 0 the ticker writes no more and sets
// the second, so the memory may go to another process (the page's, after an execve or an exit: web/browser/main.js).
// Two i32 follow the word: the state (1 asked for, 2 at rest) and whether a thread has seen a new word. The ticker looks
// first how often it is woken: where that is later than LATE ms (Windows: every 15.6 ms) it writes nothing and ends, and
// the app reads the host's clock as before. When few of a second's ticks are read it writes 0 and rests until it is asked.
const PERIOD = 0.1, LATE = 0.5;
export function tick(memory, word, t0, stop = null) {
  const at = new BigUint64Array(memory.buffer, Number(word), 1), sleeper = new Int32Array(new SharedArrayBuffer(4));
  const told = new Int32Array(memory.buffer, Number(word) + 8, 2), nap = () => Atomics.wait(sleeper, 0, 0, PERIOD);
  const late = []; for (let i = 0; i < 9; i++) { const t = performance.now(); nap(); late.push(performance.now() - t); }
  if (late.sort((a, b) => a - b)[4] > LATE) return;
  let ticks = 0, read = 0, since = performance.now();
  for (;;) {
    if (stop && Atomics.load(stop, 0)) { Atomics.store(stop, 1, 1); Atomics.notify(stop, 1); return; }
    const now = BigInt(Math.round((performance.timeOrigin + performance.now() - t0) * 1000));
    for (let w = Atomics.load(at, 0); w < now;) { const was = Atomics.compareExchange(at, 0, w, now); if (was === w) break; w = was; }
    nap();
    ticks++; read += Atomics.exchange(told, 1, 0);
    if (performance.now() - since > 1000) {
      if (read < ticks / 20) { Atomics.store(told, 0, 2); Atomics.store(at, 0, 0n); while (Atomics.load(told, 0) === 2) Atomics.wait(told, 0, 2); }
      ticks = read = 0; since = performance.now();
    }
  }
}
