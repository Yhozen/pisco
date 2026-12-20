// SPDX-License-Identifier: GPL-2.0-or-later
// What a Chrome trace's threads spent their time in: node tools/trace-top.mjs <trace.json> [rows a thread, default 25]
//   [--callers <function>]: instead, who calls that function, by its self time under each chain of four callers
// (a trace of tools/run-chrome.mjs's TRACE, or one saved from the Performance panel). For each thread with a CPU
// profile: its samples' time, and the functions by self time. A lifted function is f_<its address>; the runtime's and
// the page's have their names. Then the longest tasks' names by thread, from the timeline's events.
import fs from 'node:fs';
const argv = process.argv.slice(2), ci = argv.indexOf('--callers'), callee = ci >= 0 ? argv.splice(ci, 2)[1] : null;
const [file, rowsArg] = argv, rows = +(rowsArg || 25), depth = +(process.env.DEPTH || 4);   // DEPTH: the callers in a chain
const text = fs.readFileSync(file, 'utf8'), j = JSON.parse(text), evs = Array.isArray(j) ? j : j.traceEvents;
const names = new Map(), profiles = new Map(), tasks = new Map();
for (const e of evs) {
  if (e.ph === 'M' && e.name === 'thread_name') names.set(`${e.pid}/${e.tid}`, e.args.name);
  if (e.name === 'Profile') profiles.set(e.id, { thread: `${e.pid}/${e.tid}`, nodes: new Map(), parents: new Map(), self: new Map(), total: 0, begun: false });
  if (e.name === 'ProfileChunk') {
    const p = profiles.get(e.id); if (!p) continue;
    const c = e.args.data.cpuProfile || {};
    for (const n of c.nodes || []) { p.nodes.set(n.id, n.callFrame); p.parents.set(n.id, n.parent); }
    const s = c.samples || [], d = e.args.data.timeDeltas || [];
    // (a profile's first delta is from its start to its first sample, the profiler's own start, 1.0 to 1.5 s a thread in one trace: no
    // function's time)
    if (!p.begun && s.length) { p.begun = true; d[0] = 0; }
    for (let i = 0; i < s.length; i++) { p.self.set(s[i], (p.self.get(s[i]) || 0) + (d[i] || 0)); p.total += d[i] || 0; }
  }
  if (e.ph === 'X' && e.dur > 0 && e.cat && e.cat.includes('devtools.timeline')) {
    const k = `${e.pid}/${e.tid}`, t = tasks.get(k) || new Map(); t.set(e.name, (t.get(e.name) || 0) + e.dur); tasks.set(k, t);
  }
}
const ms = (us) => (us / 1000).toFixed(0).padStart(8);
if (callee) {
  for (const p of [...profiles.values()].sort((a, b) => b.total - a.total)) {
    const by = new Map(); let sum = 0;
    for (const [id, t] of p.self) {
      if (p.nodes.get(id)?.functionName !== callee) continue;
      const chain = []; for (let a = p.parents.get(id); a !== undefined && chain.length < depth; a = p.parents.get(a)) chain.push(p.nodes.get(a)?.functionName || '(anonymous)');
      const k = chain.join(' < '); by.set(k, (by.get(k) || 0) + t); sum += t;
    }
    if (sum < 50000) continue;
    console.log(`\n== ${names.get(p.thread) || 'thread'} (${p.thread}): ${callee} ${ms(sum).trim()} ms of ${ms(p.total).trim()} ms, called by`);
    for (const [k, t] of [...by].sort((a, b) => b[1] - a[1]).slice(0, rows)) console.log(`${ms(t)} ms ${(100 * t / sum).toFixed(1).padStart(5)} %  ${k}`);
  }
  process.exit(0);
}
for (const p of [...profiles.values()].sort((a, b) => b.total - a.total)) {
  if (p.total < 100000) continue;
  const by = new Map();
  for (const [id, t] of p.self) { const f = p.nodes.get(id); const k = f ? `${f.functionName || '(anonymous)'}${f.url ? ` ${f.url.split('/').pop()}${f.lineNumber >= 0 && !f.url.endsWith('.wasm') ? `:${f.lineNumber + 1}` : ''}` : ''}` : '?'; by.set(k, (by.get(k) || 0) + t); }
  console.log(`\n== ${names.get(p.thread) || 'thread'} (${p.thread}): ${ms(p.total).trim()} ms sampled`);
  for (const [k, t] of [...by].sort((a, b) => b[1] - a[1]).slice(0, rows)) console.log(`${ms(t)} ms ${(100 * t / p.total).toFixed(1).padStart(5)} %  ${k}`);
}
console.log('\n== timeline events by thread (inclusive)');
for (const [k, t] of tasks) { const top = [...t].sort((a, b) => b[1] - a[1]).slice(0, 6); if (top[0][1] > 200000) console.log(`${names.get(k) || k}: ${top.map(([n, d]) => `${n} ${ms(d).trim()} ms`).join(', ')}`); }
