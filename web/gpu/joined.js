// SPDX-License-Identifier: GPL-2.0-or-later
// Command buffers that follow each other, submitted together. Unreal Engine 5 records a frame in some 70 lists, each its own
// submit here, and a browser's GPU process pays for each. So a submit waits until `most` command buffers have come, or until
// something needs them to be on their way: a write by the queue (which goes before all submitted later, and after these), the
// question when the GPU is done, a buffer mapped or destroyed. `most` 1: nothing waits.
export function joinedSubmits(device, most) {
  const q = device.queue, stats = { asked: 0, sent: 0, for: {} }; let held = [];
  const submit = q.submit.bind(q), send = (why) => { if (!held.length) return; const l = held; held = []; stats.sent++; stats.for[why] = (stats.for[why] || 0) + 1; submit(l); };
  if (!(most > 1)) return { stats, send() {} };
  q.submit = (l) => { stats.asked++; for (const c of l) held.push(c); if (held.length >= most) send('full'); };
  for (const m of ['writeBuffer', 'writeTexture', 'onSubmittedWorkDone', 'copyExternalImageToTexture']) { const f = q[m].bind(q); q[m] = (...a) => { send(m); return f(...a); }; }
  const made = device.createBuffer.bind(device);
  device.createBuffer = (d) => {
    const b = made(d);
    if (d.usage & (GPUBufferUsage.MAP_READ | GPUBufferUsage.MAP_WRITE)) { const f = b.mapAsync.bind(b); b.mapAsync = (...a) => { send('mapAsync'); return f(...a); }; }
    const x = b.destroy.bind(b); b.destroy = () => { send('destroy'); x(); };
    return b;
  };
  const tex = device.createTexture.bind(device); device.createTexture = (d) => { const t = tex(d), x = t.destroy.bind(t); t.destroy = () => { send('destroy'); x(); }; return t; };
  return { stats, send };
}
