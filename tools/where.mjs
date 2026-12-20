// SPDX-License-Identifier: GPL-2.0-or-later
// Where an app that tools/run-chrome.mjs has open is, now: node tools/where.mjs <port> [seconds]
// <port> is Chrome's DevTools port: STEER=1 node tools/run-chrome.mjs ... prints it ("steer: DevTools port <n>").
// Each of the page's workers (the app's threads) is sampled for that long (default 2 s, V8's sampler, once a
// millisecond), and for each the three stacks with the most samples are printed, the innermost function first. For an
// app that has stopped answering: a thread that spins shows its loop, a thread that waits shows the host function it
// waits in. CPU_PROFILE of tools/run-chrome.mjs does the same at times chosen before the run; this asks a live one.
const [port, secs = '2'] = process.argv.slice(2);
if (!+port || !(+secs > 0)) { console.error('usage: node tools/where.mjs <DevTools port> [seconds]'); process.exit(2); }
let list;
try { list = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json(); } catch (e) { console.error(`where: no Chrome answers on DevTools port ${port} (${e.cause?.code || e.message})`); process.exit(1); }
const page = list.find((t) => t.type === 'page');
if (!page) { console.error(`where: Chrome on port ${port} has no page`); process.exit(1); }
const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((ok, no) => { ws.addEventListener('open', ok); ws.addEventListener('error', () => no(new Error('the page did not take the connection'))); });
let id = 0; const waiting = new Map(), workers = [];
ws.addEventListener('message', (m) => {
  const d = JSON.parse(m.data);
  if (d.method === 'Target.attachedToTarget') workers.push([d.params.sessionId, d.params.targetInfo.url]);
  if (d.id && waiting.has(d.id)) { waiting.get(d.id)(d); waiting.delete(d.id); }
});
const ask = (method, params = {}, sessionId) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params, ...(sessionId ? { sessionId } : {}) })); });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
await ask('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true });
await sleep(500);
console.log(`${workers.length} workers, sampled for ${+secs} s`);
for (const [sid] of workers) { await ask('Profiler.enable', {}, sid); await ask('Profiler.setSamplingInterval', { interval: 1000 }, sid); await ask('Profiler.start', {}, sid); }
await sleep(+secs * 1000);
for (const [sid, url] of workers) {
  // (a worker that never comes back to its event loop may not answer: it is named, and the others go on)
  const r = await Promise.race([ask('Profiler.stop', {}, sid), sleep(5000).then(() => null)]);
  const name = url.split('/').pop();
  if (!r?.result?.profile) { console.log(`worker ${name}: no profile`); continue; }
  const p = r.result.profile, byId = new Map(p.nodes.map((n) => [n.id, n])), parent = new Map();
  for (const n of p.nodes) for (const c of n.children || []) parent.set(c, n.id);
  const count = new Map(); for (const s of p.samples || []) count.set(s, (count.get(s) || 0) + 1);
  console.log(`worker ${name}: ${(p.samples || []).length} samples`);
  for (const [leaf, n] of [...count].sort((a, b) => b[1] - a[1]).slice(0, 3)) {
    const stack = []; for (let at = leaf; at; at = parent.get(at)) stack.push(byId.get(at).callFrame.functionName || '(anonymous)');
    console.log(`  ${n}: ${stack.slice(0, 70).join(' < ')}`);
  }
}
ws.close();
process.exit(0);
