// SPDX-License-Identifier: GPL-2.0-or-later
// The native host's graphics (SW_GPU=native, docs/native-host.md): the page's GPU back end (backend.js) in Node, on the
// WebGPU of native.mjs. run-node.mjs starts it where it starts the null back end otherwise. Frames go into a hidden
// canvas, and with SW_WINDOW into a window (window.mjs); a session's shots ("shot <name>") are PNG files in SW_SHOTS
// (default: shots/ beside the module).
//   SW_GPU_BACKEND=vulkan|dx12|metal, SW_GPU_NAME=<a part of its name>: which GPU (default: the first with ray queries)
//   SW_GPU_RAYS=0: no ray queries, as on a GPU without them
//   SW_GPU_PIPELINES=<file>: the record of the pipelines a run made (pipelines.js), kept there for the next run, which makes them as it starts
//   SW_SHADER_STORE=<folder>: what is translated while the app runs, kept there for the next run (default: the folder shaders-made beside SW_GPU_PIPELINES' file)
//   SW_GPU_LOAD=1: at each shot, how long a frame since the one before kept this thread, the add-on's and the GPU busy; 2: and the pipelines the GPU spent most of it on
//   SW_GPU_HITCHES=<ms>: each frame that took at least so long, in a line of the log, with what it waited for
//   SW_GPU_APART=<folder>[,<shot>[,<width>[,<targets>[,<shader>]]]]: the frame after that shot taken apart, a picture of what each part of it wrote, and all that shader's first dispatch is bound to (apart.js)
//   SW_DEBUG_RUN=<folder>, SW_DEBUG_TAGS: how the run went, as files (debug-run.mjs, docs/debug-runs.md)
//   SW_SHADER_DUMP=<folder>: the shaders the app makes that have no translation, as <digest>.dxbc, .spv or .rays (a raytracing pipeline) (tools/shader-prep.mjs reads them)
import { isPacked } from './rays-state.js';
import fs from 'node:fs'; import path from 'node:path';
import { startBackend } from './backend.js'; import { statsLine } from './pipelines.js'; import { frameApart } from './apart.js';
import { translateDxil } from './dxil-translate.js'; import { shaderStoreIn, translatorIs } from './shader-store.mjs';
import { openDevice } from '../browser/gpu-device.js'; import { install, HiddenCanvas, dxilPath } from './native.mjs'; import { openWindow, windowSize } from './window.mjs';

// an app's file as a fetch's answer (the back end asks for its shaders): `read` gives its bytes, or null
// (64 at a time: an app may make 32,000 shaders in one go, and a process has only so many files open)
const answer = (read) => {
  let busy = 0; const waiting = [];
  return async (name) => {
    if (busy >= 64) await new Promise((go) => waiting.push(go)); else busy++;
    let b = null; try { b = await read(name); } catch { /* (not there) */ } finally { if (waiting.length) waiting.shift()(); else busy--; }
    return b ? new Response(b) : new Response('', { status: 404 });
  };
};
const dump = (dir) => dir && ((digest, bytes) => { fs.mkdirSync(dir, { recursive: true }); fs.writeFileSync(path.join(dir, `${digest}.${isPacked(bytes) ? 'rays' : bytes[0] === 0x44 ? 'dxbc' : 'spv'}`), Uint8Array.from(bytes)); });
const apart = (text, png) => {
  if (!text) return null; const [dir, shot, width, each, shader] = text.split(',');
  return (on) => { fs.mkdirSync(dir, { recursive: true }); return frameApart({ ...on, shot, width: +width || 320, each: +each || Infinity, shader, keep: (name, bytes) => fs.writeFileSync(path.join(dir, name), bytes), save: (name, w, h, px) => png(path.join(dir, name), px, w, h), text: (name, lines) => fs.writeFileSync(path.join(dir, name), lines.join('\n') + '\n') }); };
};
// (the record beside the file and renamed over it: a run stopped as it writes leaves the one before)
const pipelines = (file) => (file ? { records: fs.existsSync(file) ? [fs.readFileSync(file, 'utf8')] : [], savePipelines: (text) => { fs.mkdirSync(path.dirname(file), { recursive: true }); fs.writeFileSync(`${file}.part`, text); fs.renameSync(`${file}.part`, file); } } : {});
const store = (folder) => (folder ? shaderStoreIn(folder, translatorIs([dxilPath()])) : null);
// SW_GPU_LOAD's lines: what a frame took of each since the last
const loads = (device, frames) => {
  let was = JSON.parse(device.native.load()), loop = performance.eventLoopUtilization(), at = frames(), then = performance.now();
  return () => {
    const is = JSON.parse(device.native.load()), n = Math.max(1, frames() - at), ms = (x) => (x / n).toFixed(2), t = performance.eventLoopUtilization(loop), now = performance.now(), t0 = was.thread, spans = Object.entries(is.thread).map(([k, v]) => `${k} ${ms(v - t0[k])}`);
    const lines = [`load: ${n} frames of ${ms(now - then)} ms; this thread ${ms(t.active)}; the add-on's: ${spans.join(', ')}${is.gpu ? `; the GPU ${ms(is.gpu.busy - was.gpu.busy)} in ${ms(is.gpu.submissions - was.gpu.submissions)} submissions` : ''}`];
    if (device.named && is.gpu) { const before = new Map(was.gpu.by.map(([k, c, v]) => [k, [c, v]])); for (const [k, c, v] of is.gpu.by.map(([k, c, v]) => [k, c - (before.get(k)?.[0] ?? 0), v - (before.get(k)?.[1] ?? 0)]).sort((x, y) => y[2] - x[2]).slice(0, 40)) lines.push(`load:   ${ms(v)} ms, ${ms(c)} times: ${k ? device.named.get(k) : 'between passes'}`); }
    was = is; loop = performance.eventLoopUtilization(); at = frames(); then = now; return lines;
  };
};
const rgba = (f) => { const p = Uint8Array.from(f.pixels); if (f.format === 'rgb10a2unorm') { const w = new Uint32Array(p.slice().buffer); for (let i = 0; i < w.length; i++) for (let k = 0; k < 3; k++) p[4 * i + k] = Math.round((w[i] >>> 10 * k & 1023) * 255 / 1023); } if (f.format.startsWith('bgra')) for (let i = 0; i < p.length; i += 4) { const b = p[i]; p[i] = p[i + 2]; p[i + 2] = b; } for (let i = 3; i < p.length; i += 4) p[i] = 255; return p; };

// What needs no app yet: the GPU chosen (memory: its own, in MiB), and the window (`window`: SW_WINDOW's text), so that it is there while the app starts
export async function prepareNative({ window = null, title, log, ended }) {
  const gpu = install(), adapter = await gpu.requestAdapter();
  return { adapter, memory: adapter.memory, window: window ? openWindow({ gpu, size: windowSize(window), title, log, ended }) : null };
}
// `read(name)`: the bytes of a file of the app's folder (on this machine, or on its image's drive), or null
export async function startNative({ memory, ring, wide, read, log, capture = null, shots, png, ready = null, run = null }) {
  const { adapter, window } = await (ready ?? prepareNative({})), { device, features } = await openDevice(adapter), canvas = window?.canvas ?? new HiddenCanvas();
  log(`gpu: ${adapter.info.description}; ray queries: ${device.rays ? 'yes' : 'no'}`);
  const began = performance.now(); let last = began, at = 0, frames = 0; const load = +process.env.SW_GPU_LOAD ? loads(device, () => frames) : null, tools = globalThis.navigator.gpu.tools;
  const made = process.env.SW_SHADER_STORE || (process.env.SW_GPU_PIPELINES && path.join(path.dirname(process.env.SW_GPU_PIPELINES), 'shaders-made'));
  const s = await startBackend({ memory, ring, wide, device, canvas, displaySize: window && ((w, h) => window.fit(w, h)), onPresent: (window || run) && (() => { window?.present(); run?.frame(); }), dir: (name) => name, log, capture, fetchFile: answer(read), shaderStore: store(made), translator: tools && ((bytes, geometry) => translateDxil(bytes, geometry, tools)), ...pipelines(process.env.SW_GPU_PIPELINES), hitches: Math.max(0, +(process.env.SW_GPU_HITCHES ?? run?.long) || 0), apart: apart(process.env.SW_GPU_APART, png), onUntranslated: dump(process.env.SW_SHADER_DUMP),
    onShot: async (f) => {
      const now = performance.now(); fs.mkdirSync(shots, { recursive: true }); png(path.join(shots, `${f.name}.png`), rgba(f), f.width, f.height);
      log(`shot ${f.name}: frame ${f.index + 1} at ${((now - began) / 1000).toFixed(1)} s; ${f.index + 1 - at} frames since the last in ${((now - last) / 1000).toFixed(1)} s (${(1000 * (f.index + 1 - at) / (now - last)).toFixed(1)} a second)`);
      frames = f.index + 1; for (const l of load?.() ?? []) log(l);
      at = f.index + 1; last = performance.now();
    } });
  // (with SW_GPU_LOAD a debug run keeps how busy the GPU and the add-on's threads were: its level "gpu", docs/debug-runs.md)
  run?.drawn({ backend: s, memory, window, ...(+process.env.SW_GPU_LOAD > 0 ? { load: () => JSON.parse(device.native.load()), named: device.named } : {}), gpu: { name: adapter.info.device, driver: adapter.info.driver, backend: adapter.info.backend, rays: !!device.rays, ...(window ? { screen: window.screen, hz: window.hz } : {}) } });
  return {
    backend: s, device, features, get errors() { return s.errors.count; },
    // (what an app that ends has still to give: the frames read back, the GPU's last work)
    settled: async () => { await s.settled(); await device.queue.onSubmittedWorkDone().catch(() => {}); await run?.end();   /* (a lost device: it never is) */ },
    summary: () => `gpu: ${s.presents} frames, ${s.draws} draws, ${s.pipelines} pipelines (${statsLine(s.pipes)}), ${s.errors.count} errors${Object.keys(s.skipped).length ? `; skipped ${JSON.stringify(s.skipped)}` : ''}${s.errors.count ? `; ${JSON.stringify(s.errors.kinds)}` : ''}`,
    sent: () => [s.sent?.frames ? s.sentLine() : '', window?.summary()].filter(Boolean).join('; '), queriesLine: () => s.queriesLine?.(), pipelinesLine: () => s.computeLine?.(), raysLine: () => s.raysLine?.(),
  };
}
