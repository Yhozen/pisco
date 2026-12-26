// SPDX-License-Identifier: GPL-2.0-or-later
// The host's clock, written to a word of the app's memory (rt/clock.c, rt_host_us): an engine reads its clock millions
// of times a second, and each read of the host's (`now_us`) is a call into JavaScript. Once a thread of the app reads
// it that often the runtime asks for this ticker (`clock_ticker`, docs/spec/host.md): a thread of its own that writes
// the host's clock in microseconds, as `now_us` gives it, every PERIOD ms or so; the app's reads are then a load of
// that word. It raises the word, never lowers it: a reader that found it standing may have raised it already.
// The page starts this file as a worker (web/browser/main.js) and posts it { memory, word, t0 }, t0 being the
// performance.timeOrigin `now_us` counts from; Node's host (web/run-node.mjs) runs tick() in a worker of its own file,
// which the Bun host (tools/build-host.sh) carries in its one program, where a worker of another file is not.
const PERIOD = 0.1;
export function tick(memory, word, t0) {
  const at = new BigUint64Array(memory.buffer, Number(word), 1), sleeper = new Int32Array(new SharedArrayBuffer(4));
  for (;;) {
    const now = BigInt(Math.round((performance.timeOrigin + performance.now() - t0) * 1000));
    for (let w = Atomics.load(at, 0); w < now;) { const was = Atomics.compareExchange(at, 0, w, now); if (was === w) break; w = was; }
    Atomics.wait(sleeper, 0, 0, PERIOD);
  }
}
if (!globalThis.process?.versions?.node) onmessage = (e) => tick(e.data.memory, e.data.word, e.data.t0);
