// SPDX-License-Identifier: GPL-2.0-or-later
// The builder's compilers (docs/folded.md#bp2-builder-in-a-page): a pool of clang workers (clang-worker.mjs), each
// given clang's modules compiled once by the build's worker. A batch of jobs runs the largest piece first, as X0's
// page did, so that the longest one does not start last. Every worker is ended by `end()`, before the build says
// `done`, so that the player has the memory.

// How many compilers: min(4, the cores less one), one where navigator.deviceMemory says under 8 GB (only Chrome
// says it; where it says nothing, nothing is refused). At least one
export function compilers(nav = globalThis.navigator) {
  const cores = nav?.hardwareConcurrency || 2;
  let n = Math.max(1, Math.min(4, cores - 1));
  if (nav?.deviceMemory !== undefined && nav.deviceMemory < 8) n = 1;
  return n;
}

// spawn(): a worker of clang-worker.mjs, as { post(msg, transfer), on(fn), end() } (build.mjs makes one for a page
// and one for Node). init: what each is sent first (clang-worker.mjs)
export class Pool {
  constructor({ spawn, count, init }) { this.spawn = spawn; this.count = count; this.init = init; this.workers = []; this.version = null; }
  // the workers started, each with its clang ready; the seconds the slowest took
  async start() {
    const t = performance.now();
    this.started = [];
    this.workers = await Promise.all(Array.from({ length: this.count }, () => new Promise((resolve, reject) => {
      const w = this.spawn(); w.busy = null; this.started.push(w);
      w.on((m) => {
        if (m.started) w.post({ init: this.init });
        else if (m.ready) { this.version = m.version; resolve(w); }
        else if (w.busy) { const b = w.busy; w.busy = null; b(m); }
      }, (e) => (w.busy ? w.busy({ ok: false, log: String(e?.message || e) }) : reject(e)));
    })));
    return (performance.now() - t) / 1000;
  }
  // tasks: [{ size, msg }] (msg as clang-worker.mjs takes it). Each is run on the first worker free, largest first;
  // each(task, answer) as each ends. A failure ends the batch: the rest are not started, those running are waited for
  async run(tasks, each) {
    const todo = [...tasks].sort((a, b) => b.size - a.size);
    let failed = null, id = 0;
    const one = async (w) => {
      for (let t; !failed && (t = todo.shift());) {
        const answer = await new Promise((resolve) => { w.busy = resolve; w.post({ ...t.msg, id: id++ }); });
        if (!answer.ok) { failed ??= Object.assign(new Error(answer.log), { task: t }); break; }
        try { await each(t, answer); } catch (e) { failed ??= e; }
      }
    };
    await Promise.all(this.workers.map(one));
    if (failed) throw failed;
  }
  // every worker ended: a promise of their ends (in Node each ends after the job it has, then exits: node.mjs)
  end() { const all = (this.started || []).map((w) => w.end()); this.workers = []; this.started = []; return Promise.all(all); }
}
