// SPDX-License-Identifier: GPL-2.0-or-later
// prof.mjs <port> <seconds> <out.json>: V8's sampling profile of every worker of tabc's page, self time by function
const [port, secs, out] = process.argv.slice(2);
const v = await (await fetch(`http://127.0.0.1:${port}/json/version`)).json();
const ws = new WebSocket(v.webSocketDebuggerUrl);
await new Promise((r) => ws.onopen = r);
let id = 0; const wait = new Map(); const attached = [];
ws.onmessage = (m) => { const d = JSON.parse(m.data);
  if (wait.has(d.id)) { wait.get(d.id)(d); wait.delete(d.id); }
  if (d.method === 'Target.attachedToTarget') attached.push(d.params); };
const call = (method, params = {}, sessionId) => new Promise((r) => { wait.set(++id, r); ws.send(JSON.stringify({ id, method, params, sessionId })); });
const { result } = await call('Target.getTargets');
const page = result.targetInfos.find((t) => t.type === 'page');
const ps = (await call('Target.attachToTarget', { targetId: page.targetId, flatten: true })).result.sessionId;
await call('Target.setAutoAttach', { autoAttach: true, waitForDebuggerOnStart: false, flatten: true }, ps);
await new Promise((r) => setTimeout(r, 1000));
const sessions = attached.filter((a) => /worker/.test(a.targetInfo.type)).map((a) => [a.targetInfo, a.sessionId]);
console.log('workers:', sessions.map(([w]) => w.type + ' ' + w.url.slice(-40)).join(' | '));
for (const [, s] of sessions) { await call('Profiler.enable', {}, s); await call('Profiler.setSamplingInterval', { interval: 200 }, s); await call('Profiler.start', {}, s); }
await new Promise((r) => setTimeout(r, secs * 1000));
const res = {};
for (const [w, s] of sessions) {
  const p = (await call('Profiler.stop', {}, s)).result.profile;
  const self = new Map(); let total = 0;
  for (const n of p.nodes) { const k = (n.callFrame.functionName || '(anon)') + ' ' + n.callFrame.url.split('/').pop(); self.set(k, (self.get(k) || 0) + n.hitCount); total += n.hitCount; }
  const byUrl = new Map(); for (const n of p.nodes) { const u = n.callFrame.url.split('/').pop().replace(/[0-9a-f]{40,}.*wasm.*/, 'LIFTED').replace(/^[0-9a-f]{20,}.*/, 'LIFTED') || n.callFrame.functionName.replace(/^\(.*\)$/, '$&') || '?'; byUrl.set(u, (byUrl.get(u) || 0) + n.hitCount); }
  console.log('by module: ' + [...byUrl].sort((a, b) => b[1] - a[1]).slice(0, 14).map(([k, c]) => `${k} ${(100 * c / total).toFixed(1)}%`).join(', '));
  const top = [...self].sort((a, b) => b[1] - a[1]).slice(0, 40).map(([k, c]) => `${(100 * c / total).toFixed(1)}% ${k}`);
  res[w.url.slice(-40)] = { total, top };
  console.log(`== ${w.url.slice(-50)} samples ${total}\n` + top.slice(0, 25).join('\n'));
}
(await import('node:fs')).writeFileSync(out, JSON.stringify(res, null, 1));
ws.close();
