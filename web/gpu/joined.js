// SPDX-License-Identifier: GPL-2.0-or-later
// Command buffers that follow each other, submitted together. Unreal Engine 5 records a frame in some 70 lists, each its own
// submit here, and a browser's GPU process pays for each. So while join(true) says so a submit waits until `most` command buffers have come, or until
// something needs them to be on their way: a write by the queue (which goes before all submitted later, and after these), the
// question when the GPU is done, a buffer mapped or destroyed. What is asked only so that something can be used again or let go
// waits with them: later(f) calls f when they have gone, at once when none wait. They go after SOON ms in any case: an app may
// wait for a fence behind them and send nothing more; at once in a hidden tab, whose timers a browser slows to a second. `most` 1: nothing waits.
// WebGPU refuses a submit as a whole when one of its command buffers is wrong, and the others, with what they upload, are lost with it.
// So from the first that is refused (apart) each goes alone again, as it did before, and loses only itself.
// join(on): whether to, off at first. An app of a few lists a frame gains nothing and would wait SOON ms for a fence, and a list in pieces
// (pieces.js) is in pieces so that each is a submit of its own: backend.js says it after a frame of many lists only, and of no pieces.
const SOON = 2;
export function joinedSubmits(device, most) {
  const q = device.queue, stats = { asked: 0, sent: 0, for: {} }; let held = [], after = [], timer = 0, before = null, on = false;   // (before: what must be done before they go: the upload buffers unmapped)
  const submit = q.submit.bind(q), send = (why) => { if (!held.length) return; const l = held; held = []; before?.(); stats.sent++; stats.for[why] = (stats.for[why] || 0) + 1; submit(l); const t = after; after = []; for (const f of t) f(); };
  if (!(most > 1)) return { stats, send() {}, apart() {}, join() {}, holds: () => false, later: (f) => f() };
  q.submit = (l) => { stats.asked++; for (const c of l) held.push(c); if (!on || held.length >= most || globalThis.document?.hidden) send(on ? 'full' : 'alone'); else if (!timer) timer = setTimeout(() => { timer = 0; send('time'); }, SOON); };
  for (const m of ['writeBuffer', 'writeTexture', 'onSubmittedWorkDone', 'copyExternalImageToTexture']) if (q[m]) { const f = q[m].bind(q); q[m] = (...a) => { send(m); return f(...a); }; }
  const made = device.createBuffer.bind(device);
  device.createBuffer = (d) => {
    const b = made(d);
    if (d.usage & (GPUBufferUsage.MAP_READ | GPUBufferUsage.MAP_WRITE)) { const f = b.mapAsync.bind(b); b.mapAsync = (...a) => { send('mapAsync'); return f(...a); }; }
    const x = b.destroy.bind(b); b.destroy = () => { send('destroy'); x(); };
    return b;
  };
  const tex = device.createTexture.bind(device); device.createTexture = (d) => { const t = tex(d), x = t.destroy.bind(t); t.destroy = () => { send('destroy'); x(); }; return t; };
  return { stats, send, join(yes) { yes = yes && most > 1; if (on && !yes) send('alone'); on = yes; }, apart() { most = 1; on = false; const l = held; held = []; before?.(); for (const c of l) submit([c]); const t = after; after = []; for (const f of t) f(); }, first(f) { before = f; }, holds: () => held.length > 0, later(f, going = false) { if (going || held.length) after.push(f); else f(); } };
}
