// SPDX-License-Identifier: GPL-2.0-or-later
// A GPU capture (web/gpu/capture.js) drawn again by the page's back end: replay.html?cap=<the capture folder's URL>
// (tools/run-chrome.mjs <capture folder>; tools/gpu-replay.mjs --chrome). For each of its frames: how long the page
// took to handle its records and the GPU to finish its work, what was sent to the GPU, the pipelines made and the
// draws; then the last frame read back and sent to the server as the shot gpu-replay (with a checksum of its pixels).
// Settings as the app's page takes them: &SW_GPU_VERIFY=1, &floatscan=0 (from the first frame on).
import { startBackend } from '../gpu/backend.js';
import { replay, replayMemory } from '../gpu/replay.js';
import { openDevice } from './gpu-device.js';

const q = new URLSearchParams(location.search), out = document.getElementById('out'), canvas = document.getElementById('screen');
const log = (s) => { console.log(s); out.textContent += s + '\n'; };
// a checksum of a frame's pixels (FNV-1a over its bytes)
const checksum = (px) => { let h = 0x811c9dc5; for (let i = 0; i < px.length; i++) h = Math.imul(h ^ px[i], 0x01000193); return (h >>> 0).toString(16).padStart(8, '0'); };
let code = 1;
try {
  const cap = q.get('cap') || './';
  const meta = await (await fetch(cap + 'capture.json')).json();
  const data = new Uint8Array(await (await fetch(cap + 'gpu.cap')).arrayBuffer());
  const adapter = navigator.gpu ? await navigator.gpu.requestAdapter() : null;
  if (!adapter) throw new Error('no WebGPU adapter');
  const { device } = await openDevice(adapter);
  const { memory, ring } = replayMemory(meta);
  log(`replay: ${meta.captured} frame${meta.captured === 1 ? '' : 's'} after present ${meta.from}, captured by the ${meta.host} host; ${(data.length / 1048576).toFixed(1)} MiB; ${adapter.info?.vendor || ''} ${adapter.info?.architecture || ''} ${adapter.info?.description || ''}`.trim());
  let shot = null;
  const s = await startBackend({ memory, ring, wide: meta.wide, device, canvas, dir: cap, log, aniso: q.get('aniso') || 0, floatScan: q.get('floatscan'), verify: !!q.get('SW_GPU_VERIFY') && q.get('SW_GPU_VERIFY') !== '0',
    onShot: async (f) => {
      shot = `${f.width}x${f.height} checksum ${checksum(f.pixels)}`;
      const reply = await fetch('/capture/shot', { method: 'POST', body: f.pixels, headers: { 'x-shot': JSON.stringify({ name: f.name, width: f.width, height: f.height, format: f.format }) } }).then((r) => r.text()).catch((e) => e.message);
      log(`replay picture: the last frame, ${shot}, ${reply}`);
    } });
  const pipelines = () => s.pipes.made, draws = () => s.draws + (s.explicit?.draws || 0);
  const frames = []; let t = 0, p0 = 0, d0 = 0, before = 0;
  const mark = () => { t = performance.now(); p0 = pipelines(); d0 = draws(); };
  await replay({ memory, ring, data, shot: 'gpu-replay',
    onWindow: async () => { await s.explicit?.ready?.(); await device.queue.onSubmittedWorkDone(); before = pipelines(); mark(); },
    onPresent: async (inWindow) => {
      if (!inWindow) return;
      await device.queue.onSubmittedWorkDone();
      const f = s.sent.last || { bytes: 0, writes: 0 }, ms = performance.now() - t;
      frames.push({ ms, bytes: f.bytes, pipelines: pipelines() - p0, draws: draws() - d0 });
      log(`replay frame ${frames.length}: ${ms.toFixed(1)} ms, sent ${(f.bytes / 1024).toFixed(1)} KiB in ${f.writes} writes, ${pipelines() - p0} pipelines made, ${draws() - d0} draws`);
      mark();
    } });
  await s.settled();
  const sum = (k) => frames.reduce((n, f) => n + f[k], 0), ms = frames.map((f) => f.ms).sort((a, b) => a - b);
  log(`replay: ${frames.length} frames, ${ms.length ? ms[ms.length >> 1].toFixed(1) : 0} ms a frame (median), sent ${(sum('bytes') / 1024 / Math.max(1, frames.length)).toFixed(1)} KiB a frame, ${sum('pipelines')} pipelines made (${before} before the window), ${sum('draws')} draws; ${s.errors.count} WebGPU errors${s.sent.verify ? `, ${s.sent.verify.missed} writes not reported` : ''}; picture: ${shot ?? 'none'}`);
  code = s.errors.count || frames.length !== meta.captured || !shot ? 1 : 0;
} catch (e) { log(`replay: ${e.stack || e.message}`); }
console.log(`pisco exit ${code}`);
