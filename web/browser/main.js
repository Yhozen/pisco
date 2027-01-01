// SPDX-License-Identifier: GPL-2.0-or-later
// Starts a lifted title in this page: ?wasm=<title.wasm>&exe=<the title's .exe>&args=<space-separated>
// (&root=<its game's folder>, when the exe lies below that: a Windows app whose drive then has the folder, as SW_ROOT in Node)
// or an app image (web/image.mjs, docs/images.md): ?image=<the image's URL, served by tools/serve.mjs>&args=<more>
// or, where the page was exported beside its images (tools/web-export.mjs: play/<version>/), ?app=<name>: the image
// images/<name>/<the page's version>/ of the same tree; ?app=<name>&from=opfs: the same folder in this origin's OPFS
// (pisco-build/images/<name>/<version>/, its files in pisco-build/files/sha256/: docs/building-in-the-page.md)
// The app's threads (its main thread too) run in workers; this page owns what a console would: the GPU
// (web/gpu/backend.js, on this thread), the speakers (an AudioWorklet playing the app's mixer ring), and the
// gamepad and the keys held (written into the app's input block) and, for a Windows app (desktop or console), the
// keyboard and the mouse under Pointer Lock (events into its input ring).
// Options: &pace=off (no frame clock), &hash=1 (log a hash of every presented frame),
//          &capture=1 (send presented frames and the audio to the server, which records them: tools/serve.mjs),
//          &SW_<NAME>=<value>: the runtime's settings, as the Node host takes them from the environment. For
//          Windows desktop apps: SW_CLOCK=16667 (a virtual clock: that many microseconds a presented frame) and
//          SW_SESSION_STEPS=<steps> (a scripted session, as web/session.mjs writes one; tools/run-chrome.mjs
//          makes it from SW_SESSION=<session.json>). At each `shot` of a session the frame presented last is
//          sent to the server (POST /capture/shot), which saves it as a PNG.
//          &probe=<n> (log presented frame n's size, centre and corner pixels, and how many pixels differ from the
//          corner: a check that needs no image file)
//          &without=<feature>,... (WebGPU features the page does not ask the device for though the adapter has them:
//          what a device without them draws)
//          &stats=1 (the GPU back end's counters every 3 s, and the WebGPU errors by kind when there are new ones)
//          &SW_DEBUG_RUN=1 (a debug run, for development: each frame's time, the back end's counters, what was printed and
//          how it ended, sent to this page's own server as files; &SW_DEBUG_TAGS=<name>=<value>,... to tell it from another,
//          &mark=<name>=<pattern> a moment by a line that is printed, &power=ac|battery; tools/serve.mjs --runs keeps it;
//          web/debug/page.js, docs/debug-runs.md)
//          &hitches=<ms> (each frame that took at least so long, in a line of the console with what it waited for: the
//          app, pipelines, shaders, what the GPU gives back, the page itself, and the app's threads that waited for a file
//          meanwhile; window.swStops(): the same as objects; web/gpu/stops.js, docs/rendering.md#a-long-frame-named)
//          &passprobe=<s>@<u>,<v>;... (log the full-screen passes of the first frame begun <s> seconds in: each
//          draw's targets, textures and constant buffers at those points; web/gpu/probe.js)
//          &floatscan=<s>[,<limit>[,<frames>[,<all>]]] (after each draw of 2 frames begun <s> seconds in, count its float
//          targets' NaN, infinities and values over the limit, 1000: which draw makes them; web/gpu/floatscan.js)
//          &state=<name> (the app's saves in a file in OPFS; web/browser/state.js,
//          loaded only then)
//          &touch=<controls> (experimental, docs/player.md#touch: the app's gamepad drawn over the picture where there
//          is a touchscreen and no gamepad; touch.js, loaded only then)
//          The picture (docs/rendering.md): &scale=<1..4> (a Direct3D 9 or OpenGL app's targets drawn with that many
//          texels a pixel each way), &aniso=<1..16> (anisotropic filtering where the app filters linearly; 1: none, not
//          even the app's own), &present=display (the canvas has the display's pixels and the back end draws the frame into them by
//          area: the default with a render scale) or &present=frame (the canvas has the frame's own size and the
//          page stretches it: the default without one, as before; the pass by area is not measured on a real GPU
//          yet, and costs a software one 9 to 22 ms a frame); &SW_GPU_DRAWS=before: Direct3D 9's and OpenGL's
//          draws and the GPU ring's reader as they were before that work (docs/rendering.md#the-switch);
//          &SW_GPU_VERIFY=1: what was sent of a buffer checked against guest memory at each use (web/gpu/sent.js);
//          &SW_GPU_CAPTURE=<folder>: the GPU ring's records of some frames and the bytes they read (web/gpu/capture.js;
//          SW_GPU_CAPTURE_FROM or SW_GPU_CAPTURE_AT, SW_GPU_CAPTURE_FRAMES), sent to the server, which writes them into its --gpu-capture
//          folder (tools/run-chrome.mjs: SW_GPU_CAPTURE=<folder under out/>), with the last frame as the shot gpu-capture
//          Pipelines (docs/rendering.md#pipelines): &pipelines=skip (a draw whose pipeline is not made yet is not drawn,
//          rather than the frame waiting for it), &pipelines=<ms> (a frame waits until <ms> after the last, then skips),
//          &pipelines=wait (the default, or the image's: its recipe's [shaders] pipeline_wait); &warmup=0 (a run as the first: the pipelines of earlier runs, kept in OPFS,
//          not made at the start, and the shaders translated in earlier runs, in the Cache API, not read; none kept);
//          &foresight=0 (no pipeline guessed for a pixel shader as the app makes it, to compile it ahead);
//          &storage=made (a render target has the usage for a shader's writes from the start, not from the first one: web/gpu/storage.js);
//          &pieces=<n> (the work of a list sent in pieces of n passes; 0: in one; by default 20 on Apple's GPUs while the app asks for occlusion counts, else 0: web/gpu/pieces.js);
//          window.swPipelines(): the record of pipelines, window.swSavePipelines(): the same as a download, pipelines.txt
import { startBackend } from '../gpu/backend.js';
import { startCapture } from '../gpu/capture.js';
import { openDevice } from './gpu-device.js';
import { statsLine } from '../gpu/pipelines.js';
import { readImage, httpSource, opfsSource, fileUrl, Drive, driveName, rootedApp, words, asText, startOf } from '../image.mjs';
import { createKernel } from '../kernel.mjs';
import { memoryImport, appMemory, checkMemory } from '../memory64.mjs';
import { compileApart } from './module.js';
import { dxilTranslator, translatorName } from './dxil-pool.js';
import { fetchAhead } from './ahead.js';
import { zoneRule } from '../zone.mjs';
import { clockWords } from '../clock.mjs';
import { keeper, noticeLine } from './kept.js';
import { DIK, eventRing } from './input.js';
const q = new URLSearchParams(location.search);
const status = document.getElementById('status'), out = document.getElementById('out'), canvas = document.getElementById('screen');
const workers = [];   // (held here while they live)
const pooled = new Map(); let pooledCount = 0;   // the pool's and the guest threads', by a number of their own
let line = '';
const POOL = 32; // guest threads come from workers the page starts ahead of time (see worker.js)
// &SW_DEBUG_RUN=1: a debug run (web/debug/page.js), loaded only when asked for
const debugPage = (q.get('SW_DEBUG_RUN') ?? '0') !== '0' && q.get('SW_DEBUG_RUN') !== '' ? await import('../debug/page.js').catch((e) => { console.log(`debug run: ${e.message}: nothing is recorded`); return null; }) : null; let debugRun = null;
const hitches = Math.max(0, +(q.get('hitches') ?? debugPage?.LONG) || 0);   // (the log of long frames: from how many ms, 0: none; a debug run keeps them from 50 ms)
let ctl, boot, memory, device, dir, drive = null, folder = null, wide = false;   // wide: a 64-bit memory (wasm64)
// ---- the app's text: a terminal. Lines of cells, a cursor that moves (CR, LF as CR LF, BS, TAB, and the CSI
// sequences for the cursor, erasing and the SGR colours: 16, 256 and 24-bit, bold, dim, italic, underline, reverse).
// What it does not know (other escapes, OSC) is left out. A Linux app is told how wide it is (SW_TTY, below). ----
const ANSI = ['#000', '#c33', '#3a3', '#c90', '#48c', '#a4a', '#3aa', '#ccc', '#666', '#f55', '#5d5', '#fd5', '#6af', '#f6f', '#5ff', '#fff'];
const colour256 = (n) => n < 16 ? ANSI[n] : n < 232 ? `rgb(${[Math.floor((n - 16) / 36), Math.floor((n - 16) / 6) % 6, (n - 16) % 6].map((v) => v ? 55 + 40 * v : 0)})` : `rgb(${Array(3).fill(8 + 10 * (n - 232))})`;
const term = { lines: [[]], row: 0, col: 0, cols: 100000, rows: 40, wrap: true, pen: {}, style: '', held: '', saved: [0, 0], dirty: new Set(), els: [] };
function sgr(codes) {
  const pen = term.pen;
  for (let i = 0; i < codes.length; i++) {
    const c = codes[i];
    const far = (key) => { if (codes[i + 1] === 5) { pen[key] = colour256(codes[i + 2] | 0); i += 2; } else if (codes[i + 1] === 2) { pen[key] = `rgb(${codes.slice(i + 2, i + 5).map((v) => v | 0)})`; i += 4; } };
    if (c === 0) term.pen = {}; else if (c === 1) pen.bold = true; else if (c === 2) pen.dim = true; else if (c === 3) pen.italic = true; else if (c === 4) pen.underline = true;
    else if (c === 7) pen.reverse = true; else if (c === 22) { delete pen.bold; delete pen.dim; } else if (c === 23) delete pen.italic; else if (c === 24) delete pen.underline; else if (c === 27) delete pen.reverse;
    else if (c >= 30 && c <= 37) pen.fg = ANSI[c - 30]; else if (c === 38) far('fg'); else if (c === 39) delete pen.fg;
    else if (c >= 40 && c <= 47) pen.bg = ANSI[c - 40]; else if (c === 48) far('bg'); else if (c === 49) delete pen.bg;
    else if (c >= 90 && c <= 97) pen.fg = ANSI[c - 82]; else if (c >= 100 && c <= 107) pen.bg = ANSI[c - 92];
  }
  const p = term.pen, fg = p.reverse ? p.bg || '#111' : p.fg, bg = p.reverse ? p.fg || '#ddd' : p.bg;
  term.style = [fg && `color:${fg}`, bg && `background:${bg}`, p.bold && 'font-weight:bold', p.dim && 'opacity:.6', p.italic && 'font-style:italic', p.underline && 'text-decoration:underline'].filter(Boolean).join(';');
}
const lineAt = (r) => { while (term.lines.length <= r) term.lines.push([]); term.dirty.add(r); return term.lines[r]; };
function down(n = 1) { term.row += n; lineAt(term.row); }
function putChar(ch) {
  if (term.col >= term.cols) { if (term.wrap) { term.col = 0; down(); } else term.col = term.cols - 1; }
  const l = lineAt(term.row);
  while (l.length < term.col) l.push({ c: ' ', s: '' });
  l[term.col++] = { c: ch, s: term.style };
}
function csi(params, final) {
  const n = params.split(';').map((v) => parseInt(v, 10)), a = n[0] || 1, top = Math.max(0, term.lines.length - term.rows);
  switch (final) {
    case 'A': term.row = Math.max(top, term.row - a); break;
    case 'B': down(a); break;
    case 'C': term.col = Math.min(term.cols - 1, term.col + a); break;
    case 'D': term.col = Math.max(0, term.col - a); break;
    case 'E': down(a); term.col = 0; break;
    case 'F': term.row = Math.max(top, term.row - a); term.col = 0; break;
    case 'G': term.col = Math.min(term.cols - 1, a - 1); break;
    case 'H': case 'f': term.row = top + (n[0] || 1) - 1; lineAt(term.row); term.col = Math.min(term.cols - 1, (n[1] || 1) - 1); break;
    case 'K': { const l = lineAt(term.row), k = n[0] || 0; if (k === 0) l.length = Math.min(l.length, term.col); else if (k === 1) for (let i = 0; i <= term.col && i < l.length; i++) l[i] = { c: ' ', s: '' }; else l.length = 0; break; }
    case 'J': if ((n[0] || 0) >= 2) { term.lines = [[]]; term.row = term.col = 0; out.textContent = ''; term.els = []; term.dirty = new Set([0]); } else { lineAt(term.row).length = Math.min(lineAt(term.row).length, term.col); term.lines.length = term.row + 1; } break;
    case 'm': sgr(params === '' ? [0] : params.split(/[;:]/).map(Number)); break;
    case 's': term.saved = [term.row, term.col]; break;
    case 'u': [term.row, term.col] = term.saved; lineAt(term.row); break;
    case 'h': case 'l': if (params === '?7') term.wrap = final === 'h'; break;   // (?25: the cursor is not drawn)
  }
}
function print(s) {
  s = term.held + s; term.held = '';
  for (let at = 0; at < s.length;) {
    const ch = s[at];
    if (ch === '\x1b') {
      const m = /^\x1b(?:\[([0-9;:?<=>]*)[ -\/]*([@-~])|\][^\x07\x1b]*(?:\x07|\x1b\\)|[()][0-9A-Za-z]|[@-Z\\^_`a-z{|}~78=>])/.exec(s.slice(at, at + 256));
      if (!m) { if (s.length - at < 256) { term.held = s.slice(at); break; } at++; continue; }   // (not complete yet: kept for the next write)
      if (m[2]) csi(m[1], m[2]);
      at += m[0].length; continue;
    }
    if (ch === '\n') { term.col = 0; down(); } else if (ch === '\r') term.col = 0; else if (ch === '\b') term.col = Math.max(0, term.col - 1);
    else if (ch === '\t') term.col = Math.min(term.cols - 1, (term.col >> 3 << 3) + 8);
    else if (ch >= ' ') { const cp = s.codePointAt(at); const g = String.fromCodePoint(cp); putChar(g); at += g.length; continue; }
    at++;
  }
  render();
}
let pending = false;
function render() {
  if (pending) return; pending = true;
  requestAnimationFrame(() => {
    pending = false;
    // at most so many lines are kept: the oldest go
    const MAX = 20000;
    if (term.lines.length > MAX) { const drop = term.lines.length - MAX; term.lines.splice(0, drop); term.els.splice(0, drop).forEach((e) => e.remove()); term.row -= drop; term.dirty = new Set([...term.dirty].map((r) => r - drop).filter((r) => r >= 0)); }
    for (const r of term.dirty) {
      while (term.els.length <= r) { const e = document.createElement('div'); out.append(e); term.els.push(e); }
      const e = term.els[r], l = term.lines[r] || []; e.textContent = '';
      for (let i = 0; i < l.length;) {
        let j = i, text = ''; while (j < l.length && l[j].s === l[i].s) text += l[j++].c;
        if (l[i].s) { const span = document.createElement('span'); span.style.cssText = l[i].s; span.textContent = text; e.append(span); } else e.append(text);
        i = j;
      }
      if (!l.length) e.append('​');   // (an empty line keeps its height)
    }
    term.dirty.clear();
    if (document.body.classList.contains('text')) scrollTo(0, document.body.scrollHeight);
  });
}
const log = (s) => { console.log(s); print(s + '\n'); player.recent.push(s); debugRun?.printed(2, `${s}\n`); };   // (the page's own lines: in a crash's report too)
const readAhead = fetchAhead(counted);   // the pieces a worker is about to read
// (0: a worker is on its way to the slot. The starter of a thread reads it: worker.js, spawn)
const startPooled = (slot) => { Atomics.store(ctl, 4 * slot, 0); const w = new Worker(new URL('worker.js', import.meta.url), { type: 'module' }), worker = ++pooledCount; pooled.set(worker, w); w.onmessage = (e) => heard(e.data.app); give(w, { ...boot, pool: { ctl, slot, worker } }); };
// a worker's first message: with the module, or (a program of one process) the module comes to it from the worker that compiled it
let apart = null; const give = (w, d) => { if (d.module) w.postMessage(d); else apart.send(w, d); };
const capture = q.get('capture') === '1', hashFrames = q.get('hash') === '1', clockStep = +(q.get('SW_CLOCK') || 0), probe = q.get('probe');
const post = (path, body, headers = {}) => fetch(path, { method: 'POST', body, headers }).catch(() => {});

// ---- the canvas in the display's pixels (docs/rendering.md) ----
// The canvas's box, in device pixels, as the browser lays it out (a ResizeObserver's device-pixel-content-box where it
// has one: the box times devicePixelRatio is off by a pixel at some zooms). The back end asks at each present what size
// the canvas should have for a frame: the box's width and the frame's aspect, or, where the box is the whole frame and
// the picture is fitted into it (embed=1: object-fit contain), the largest size of that aspect inside the box. The
// canvas then has one texel for each pixel it covers, and nothing is stretched by the page.
let canvasBox = null, canvasFits = false;
if (typeof ResizeObserver === 'function') {
  const seen = (es) => {
    const e = es[es.length - 1], d = e.devicePixelContentBoxSize?.[0];
    canvasBox = d ? [d.inlineSize, d.blockSize] : [Math.round(e.contentRect.width * devicePixelRatio), Math.round(e.contentRect.height * devicePixelRatio)];
    canvasFits = getComputedStyle(canvas).objectFit === 'contain';
  };
  const ro = new ResizeObserver(seen);
  try { ro.observe(canvas, { box: 'device-pixel-content-box' }); } catch { ro.observe(canvas); }
}
function displaySize(w, h) {
  if (!canvasBox || !(canvasBox[0] > 0)) return null;
  let W = canvasBox[0], H = Math.max(1, Math.round(W * h / w));
  if (canvasFits && H > canvasBox[1] && canvasBox[1] > 0) { H = canvasBox[1]; W = Math.max(1, Math.round(H * w / h)); }
  return [Math.min(W, 16384), Math.min(H, 16384)];
}

// ---- presented frames: hashes for tests, frames for recordings ----
function onFrame(f) {
  if (probe !== null && String(f.index) === probe) {
    const p = f.pixels, bgra = f.format.startsWith('bgra'), px = (x, y) => { const o = 4 * (y * f.width + x); return bgra ? [p[o + 2], p[o + 1], p[o], p[o + 3]] : [p[o], p[o + 1], p[o + 2], p[o + 3]]; };
    const corner = px(0, 0); let differ = 0;
    for (let i = 0; i < p.length; i += 4) if (p[i] !== p[0] || p[i + 1] !== p[1] || p[i + 2] !== p[2]) differ++;
    console.log(`probe frame ${f.index}: ${f.width}x${f.height} ${f.format} centre ${px(f.width >> 1, f.height >> 1)} corner ${corner} differ ${differ}`);
  }
  if (hashFrames) {
    let h = 2166136261 >>> 0; const p = f.pixels, bgra = f.format.startsWith('bgra');
    for (let i = 0; i < p.length; i += 4) for (const k of bgra ? [0, 1, 2] : [2, 1, 0]) h = Math.imul(h ^ p[i + k], 16777619) >>> 0;
    console.log(`gpu frame ${f.index} ${h.toString(16).padStart(8, '0')}`);
  }
  // wall-clock times (they continue across a reload of the page); with a virtual clock (SW_CLOCK: microseconds a
  // frame) the app's: frame n shows from (n + 1) frames on, and the sound is placed on the same clock (startAudio)
  const time = clockStep ? performance.timeOrigin + (f.index + 1) * clockStep / 1000 : performance.timeOrigin + f.time;
  if (capture) post('/capture/frame', f.pixels, { 'x-frame': JSON.stringify({ index: f.index, time, width: f.width, height: f.height, format: f.format }) });
}
// SW_GPU_CAPTURE: the GPU capture (web/gpu/capture.js), sent to the server in parts of 16 MiB, in order
let gpuCapture = null;
function startGpuCapture() {
  let parts = [], size = 0, chain = fetch('/gpu-capture/begin', { method: 'POST' }).then((r) => r.text()).then((t) => { if (t !== 'ok') console.log(`gpu capture: ${t}`); });
  const send = () => {
    if (!size) return;
    const body = new Uint8Array(size); let o = 0; for (const p of parts) { body.set(p, o); o += p.length; } parts = []; size = 0;
    chain = chain.then(() => fetch('/gpu-capture/data', { method: 'POST', body }));
  };
  const sink = { write(b) { parts.push(b); size += b.length; if (size >= 16 << 20) send(); },
    end(meta) { send(); chain = chain.then(() => fetch('/gpu-capture/end', { method: 'POST', body: JSON.stringify(meta, null, 1) })).then((r) => r.text()).then((t) => console.log(`gpu capture: ${t}`)); return chain; } };
  const cap = startCapture({ memory, wide, from: +(q.get('SW_GPU_CAPTURE_FROM') || 0), frames: +(q.get('SW_GPU_CAPTURE_FRAMES') || 1), shot: q.get('SW_GPU_CAPTURE_AT') || null, sink, log, host: 'page', onEnd: () => window.swGpu?.shot('gpu-capture') });
  return Object.assign(cap, { sent: () => chain });
}
// a session's checkpoint: the frame it names, to the server; and how fast frames came since the one before
let lastShot = { index: 0, time: performance.now() };
async function onShot(f) {
  const now = performance.now(), frames = f.index + 1 - lastShot.index, s = (now - lastShot.time) / 1000;
  const reply = await fetch('/capture/shot', { method: 'POST', body: f.pixels, headers: { 'x-shot': JSON.stringify({ name: f.name, width: f.width, height: f.height, format: f.format }) } }).then((r) => r.text()).catch((e) => e.message);
  console.log(`shot ${f.name}: frame ${f.index + 1} at ${(now / 1000).toFixed(1)} s, ${reply}; ${frames} frames since the last in ${s.toFixed(1)} s (${(frames / s).toFixed(1)} a second)`);
  lastShot = { index: f.index + 1, time: performance.now() };
}
// ---- audio: the app's mixer ring (rt/gdk/xaudio2.c) -> an AudioWorklet; recordings read the same ring ----
let soundOpen = Promise.resolve();   // one context after the other: two worklets on one ring would both write its header
async function openSound(addr) {
  try {
    const old = audioCtx; if (old) { old.onstatechange = null; audioCtx = gain = null; await old.close(); }
    const ctx = new AudioContext({ sampleRate: 48000, latencyHint: 'interactive' });
    await ctx.audioWorklet.addModule(new URL('audio-worklet.js', import.meta.url));
    const node = new AudioWorkletNode(ctx, 'pisco-ring', { outputChannelCount: [2] });
    node.port.postMessage({ buffer: memory.buffer, addr });
    audioCtx = ctx; gain = ctx.createGain(); applyVolume(); node.connect(gain).connect(ctx.destination);
    // a frame may play when the click was on the page around it (allow="autoplay"); otherwise its first key or click here
    ctx.onstatechange = soundState; soundState();
    // (a finger's press counts as a click only when it is lifted: pointerup and touchend, as well as pointerdown. Each
    // is tried until the browser lets the sound play)
    if (ctx.state !== 'running') {
      const types = ['keydown', 'pointerdown', 'pointerup', 'touchend'];
      const resume = () => { if (ctx.state === 'running' || ctx.state === 'closed') for (const t of types) removeEventListener(t, resume); else ctx.resume().catch(() => {}); };
      for (const t of types) addEventListener(t, resume);
    }
  } catch (e) { log(`audio: ${e.message}`); }
}
async function startAudio(addr) {
  // Chrome stopped the whole page and wakes it: with Back and then Forward the app is still in it, and a tab in the
  // background may be stopped too. From then on Chrome 159 runs a context that has a worklet at half its speed, and
  // resuming the context does not help. A new one is right
  document.addEventListener('resume', () => { soundOpen = soundOpen.then(() => openSound(addr)); });
  await (soundOpen = openSound(addr));
  if (capture) {
    const u32 = new Uint32Array(memory.buffer, addr, 16), cap = u32[2], data = new Float32Array(memory.buffer, addr + 64, cap * 2);
    let read = Atomics.load(u32, 0); const rate = u32[3], lead = 2400;
    setInterval(() => {
      const w = Atomics.load(u32, 0); if (w - read > cap) read = w - cap;
      const n = w - read; if (!n) return;
      const chunk = new Float32Array(n * 2);
      for (let i = 0; i < n; i++) { const at = (read + i) % cap; chunk[2 * i] = data[2 * at]; chunk[2 * i + 1] = data[2 * at + 1]; }
      // the mixer runs `lead` frames ahead of the clock: the chunk's first frame plays at now + (lead - n) / rate.
      // A mix that follows a virtual clock (header word 5) says where its frame 0 is on that clock (words 6, 7)
      const time = u32[5] ? performance.timeOrigin + (u32[6] + u32[7] * 2 ** 32) / 1000 + read / rate * 1000 : performance.timeOrigin + performance.now() + (lead - n) / rate * 1000;
      read = w;
      post('/capture/audio', chunk.buffer, { 'x-audio': JSON.stringify({ time, rate }) });
    }, 100);
  }
}
// ---- input: keys held and the first gamepad, into the app's input block (rt/pad.c) ----
function startInput(addr) {
  const u32 = new Uint32Array(memory.buffer, addr, 32), f32 = new Float32Array(memory.buffer, addr, 32);
  // word 0 is odd while the page writes (a reader that sees it change, or odd, takes its copy again)
  const held = new Map(); let seq = 0;
  const write = (f) => { Atomics.store(u32, 0, ++seq); f(); Atomics.store(u32, 0, ++seq); };
  const keys = () => write(() => { const list = [...held.values()].slice(0, 16); u32[1] = list.length; list.forEach((k, i) => { u32[2 + i] = k; }); });
  const scan = (code) => ({ ArrowUp: 0x48, ArrowDown: 0x50, ArrowLeft: 0x4B, ArrowRight: 0x4D, Enter: 0x1C, Escape: 0x01, Space: 0x39 }[code] || 0);
  addEventListener('keydown', (e) => { held.set(e.code, e.keyCode | scan(e.code) << 8); keys(); if (e.keyCode >= 32 && e.keyCode <= 40) e.preventDefault(); });
  addEventListener('keyup', (e) => { held.delete(e.code); keys(); });
  addEventListener('blur', () => { held.clear(); keys(); });
  // touch controls (&touch=<controls>, docs/player.md#touch): the gamepad drawn over the picture, read as the first
  // gamepad while no real one is connected
  let touch = null;
  if (q.get('touch')) import('./touch.js').then((m) => { touch = m.touchPad(q.get('touch'), { log: (s) => console.log(s) }); }).catch((e) => log(`touch: ${e.message}`));
  const poll = () => {
    const real = navigator.getGamepads ? [...navigator.getGamepads()].find((p) => p && p.connected) : null;
    touch?.giveWay(!!real);
    const pad = real || touch?.pad();
    if (pad) write(() => {
      const b = (i) => pad.buttons[i]?.pressed;
      const bits = [[9, 1], [8, 2], [0, 4], [1, 8], [2, 0x10], [3, 0x20], [12, 0x40], [13, 0x80], [14, 0x100], [15, 0x200], [4, 0x400], [5, 0x800], [10, 0x1000], [11, 0x2000]];
      u32[18] = 1; u32[19] = bits.reduce((m, [i, bit]) => (b(i) ? m | bit : m), 0);
      f32[20] = pad.buttons[6]?.value ?? 0; f32[21] = pad.buttons[7]?.value ?? 0;
      f32[22] = pad.axes[0] ?? 0; f32[23] = -(pad.axes[1] ?? 0); f32[24] = pad.axes[2] ?? 0; f32[25] = -(pad.axes[3] ?? 0);
    });
    else if (u32[18]) write(() => { u32[18] = 0; });
    requestAnimationFrame(poll);
  };
  poll();
  // scripted input for recordings (window.swKeys): times count from now, when the title opened its input
  playKeys = (list) => { for (const [ms, code, keyCode, down, label] of list) setTimeout(() => {
    if (down) held.set(code, keyCode | scan(code) << 8); else held.delete(code); keys();
    if (label && capture) post('/capture/mark', JSON.stringify({ label, time: performance.timeOrigin + performance.now() }));
  }, ms); };
  if (scripted) playKeys(scripted);
}
// ---- input for a Windows desktop title (rt/windows-x86/input.c): the keyboard as DirectInput scan codes, the mouse as
// relative motion under Pointer Lock (a click on the canvas takes the pointer; Escape gives it back, as browsers
// do, and is passed on to the app as its Escape key) ----
function startWin32Input(addr) {
  const ring = eventRing(memory, addr);
  addEventListener('keydown', (e) => { if (DIK[e.code]) e.preventDefault(); if (!e.repeat) ring.key(e.code, true); });
  addEventListener('keyup', (e) => { ring.key(e.code, false); });
  addEventListener('blur', ring.releaseAll);
  const locked = () => document.pointerLockElement === canvas;
  // (a phone's browser may have no Pointer Lock.) Chrome refuses the lock for about a second after Escape let it go,
  // and says so by rejecting the promise: the next click takes it, so the refusal is not an error of the page
  canvas.addEventListener('click', () => { if (!locked()) canvas.requestPointerLock?.()?.catch?.(() => {}); });
  let wasLocked = false;
  document.addEventListener('pointerlockchange', () => { if (wasLocked && !locked()) { ring.releaseButtons(); if (ring.key('Escape', true)) ring.key('Escape', false); } wasLocked = locked(); });
  addEventListener('mousemove', (e) => { if (locked()) ring.move(e.movementX, e.movementY); });
  canvas.addEventListener('mousedown', (e) => { if (locked()) { ring.button(e.button, true); e.preventDefault(); } });
  addEventListener('mouseup', (e) => { ring.button(e.button, false); });
  canvas.addEventListener('wheel', (e) => { if (locked()) { ring.wheel(e.deltaY < 0 ? 1 : -1); e.preventDefault(); } }, { passive: false });
  canvas.addEventListener('contextmenu', (e) => e.preventDefault());
  // the system's pointer, which the runtime says in word 3 (0: none; else y and x in 16384ths of the picture): the
  // browser hides its own under Pointer Lock, so an arrow is drawn here, over the picture as it is fitted in its box
  const arrow = document.createElement('div'); arrow.id = 'pointer'; arrow.hidden = true; canvas.after(arrow);
  arrow.innerHTML = '<svg width="19" height="28" viewBox="0 0 19 28"><path d="M1 1v22l5-5 4 9 4-2-4-8h7z" fill="#fff" stroke="#000" stroke-width="1.5"/></svg>';
  const point = () => {
    const p = locked() ? ring.pointer() : null; arrow.hidden = !p;
    if (p) {
      const [fw, fh] = (canvas.dataset.frame || `${canvas.width}x${canvas.height}`).split('x').map(Number), scale = Math.min(canvas.clientWidth / fw, canvas.clientHeight / fh);
      const x = canvas.offsetLeft + (canvas.clientWidth - fw * scale) / 2 + p[0] * fw * scale, y = canvas.offsetTop + (canvas.clientHeight - fh * scale) / 2 + p[1] * fh * scale;
      arrow.style.transform = `translate(${x}px,${y}px)`;
    }
    requestAnimationFrame(point);
  };
  point();
  // scripted input (window.swKeys) for a title that reads only this ring (a DOS game, rt/dos/irq.c): the same list, as scan codes
  playWin32 = (list) => { for (const [ms, code, , down, label] of list) setTimeout(() => {
    ring.key(code, !!down);
    if (label && capture) post('/capture/mark', JSON.stringify({ label, time: performance.timeOrigin + performance.now() }));
  }, ms); };
  if (scripted) playWin32(scripted);
}
// a React Native app's input (rt/react-native/host.c): a ring of events (96 bytes: type, action,
// x, y, keycode, meta, 64 bytes of text). The canvas's pointer is a finger, in the frame's pixels; keys that are
// Android's own (arrows, Enter, Backspace, Escape as Back) are keys; a printable character is committed text
const ANDROID_KEYS = { ArrowUp: 19, ArrowDown: 20, ArrowLeft: 21, ArrowRight: 22, Enter: 66, Backspace: 67, Tab: 61, Escape: 4, Delete: 112, Home: 122, End: 123, PageUp: 92, PageDown: 93, ' ': 62 };
function startAndroidInput(addr) {
  const i32 = new Int32Array(memory.buffer, addr, 4), cap = i32[2], enc = new TextEncoder();
  const push = (type, action, x, y, keycode, text) => {
    const w = Atomics.load(i32, 0); if (w - Atomics.load(i32, 1) >= cap) return;
    const at = addr + 16 + 96 * (w % cap), dv = new DataView(memory.buffer, at, 96);
    dv.setInt32(0, type, true); dv.setInt32(4, action, true); dv.setFloat32(8, x, true); dv.setFloat32(12, y, true); dv.setInt32(16, keycode || 0, true); dv.setInt32(20, 0, true);
    const t = new Uint8Array(memory.buffer, at + 24, 64); t.fill(0); if (text) t.set(enc.encode(text).subarray(0, 63));
    Atomics.store(i32, 0, w + 1); Atomics.notify(i32, 0);
  };
  // (the frame's own pixels, canvas.dataset.frame: the canvas has the display's)
  const at = (e) => { const r = canvas.getBoundingClientRect(), [fw, fh] = (canvas.dataset.frame || `${canvas.width}x${canvas.height}`).split('x').map(Number); return [(e.clientX - r.left) * fw / r.width, (e.clientY - r.top) * fh / r.height]; };
  let down = false;
  canvas.addEventListener('pointerdown', (e) => { down = true; canvas.setPointerCapture(e.pointerId); push(1, 0, ...at(e)); e.preventDefault(); });
  canvas.addEventListener('pointermove', (e) => { if (down) push(1, 2, ...at(e)); });
  canvas.addEventListener('pointerup', (e) => { if (down) { down = false; push(1, 1, ...at(e)); } });
  canvas.addEventListener('contextmenu', (e) => e.preventDefault());
  addEventListener('keydown', (e) => {
    if (e.ctrlKey || e.metaKey || e.altKey) return;
    const k = ANDROID_KEYS[e.key];
    if (k && e.key !== ' ') { push(2, 0, 0, 0, k); push(2, 1, 0, 0, k); e.preventDefault(); }
    else if (e.key.length === 1) { push(3, 0, 0, 0, 0, e.key); e.preventDefault(); }
  });
  addEventListener('paste', (e) => { const t = e.clipboardData?.getData('text'); if (t) for (let i = 0; i < t.length; i += 60) push(3, 0, 0, 0, 0, t.slice(i, i + 60)); });
}
// window.swKeys([[ms, code, keyCode, down], ...]): key presses, played once the title reads its input; into both the
// input block and the event ring when the title has both (a console app: its gamepad and its keyboard)
let scripted = null, playKeys = null, playWin32 = null;
window.swKeys = (list) => { scripted = list; if (playKeys) playKeys(list); if (playWin32) playWin32(list); };

// ---- the app's persistent storage (S:\): OPFS, one folder per app ----
let storeDir = null, pageState = null;   // (pageState: &state=, web/browser/state.js)
async function openStore(key) {
  const root = await navigator.storage.getDirectory();
  const top = await root.getDirectoryHandle('pisco', { create: true });
  storeDir = await top.getDirectoryHandle(encodeURIComponent(key), { create: true });
  // (the bytes in shared memory: every thread of the app is handed the list, and reads a kept file from it part by
  // part, worker.js store_read_at; shared, they are in the page once and not once a thread)
  const files = [];
  for await (const [name, h] of storeDir.entries()) if (h.kind === 'file') {
    const f = await h.getFile(), data = new Uint8Array(new SharedArrayBuffer(f.size)); data.set(new Uint8Array(await f.arrayBuffer()));
    files.push({ name: decodeURIComponent(name), data, time: f.lastModified });
  }
  return files;
}
async function storeFile(m) {
  if (pageState) return pageState.persist(m);
  if (!storeDir) throw new Error('this browser gives the page no storage');
  if (m.save) { const h = await storeDir.getFileHandle(encodeURIComponent(m.save.name), { create: true }); const w = await h.createWritable(); await w.write(m.save.data); await w.close(); console.log(`storage: saved ${m.save.name} (${m.save.data.length} bytes)`); tell('save', { name: m.save.name, bytes: m.save.data.length, where: 'opfs' }); }
  else { await storeDir.removeEntry(encodeURIComponent(m.remove)).catch(() => {}); console.log(`storage: removed ${m.remove}`); }
}
// in the order they come; a save that is not kept is said over the picture, and as `save-failed` to the page around
const sayOver = noticeLine(document);
const kept = keeper({ store: storeFile, log, notice: (text) => { sayOver(text); tell('save-failed', { message: text }); } });

// ---- the pipelines' record (docs/rendering.md#pipelines): the GPU back end's pipeline keys of the runs so far, kept
// in this origin's OPFS (pisco-pipelines/<the app's storage key>.txt.gz, gzipped: 16,384 pipelines are about 10 MB
// of text, 150 KB of it), never sent anywhere; its pipelines are made at the next start, in the background.
// &warmup=0: not read (a run as the first), and not kept either ----
let pipelinesFile = null, pipelinesText = Promise.resolve('');
function pipelinesOf(key) {
  if (q.get('warmup') === '0') return;
  pipelinesText = (async () => {
    const top = await (await navigator.storage.getDirectory()).getDirectoryHandle('pisco-pipelines', { create: true });
    pipelinesFile = await top.getFileHandle(`${encodeURIComponent(key)}.txt.gz`, { create: true });
    const f = await pipelinesFile.getFile();
    return f.size ? new Response(f.stream().pipeThrough(new DecompressionStream('gzip'))).text() : '';
  })().catch((e) => { log(`gpu: the pipelines' record: ${e.message}`); return ''; });
}
const savePipelines = async (text) => {
  if (!pipelinesFile) return;
  const gz = await new Response(new Blob([text]).stream().pipeThrough(new CompressionStream('gzip'))).arrayBuffer();
  const w = await pipelinesFile.createWritable(); await w.write(gz); await w.close();
};
addEventListener('pagehide', () => { window.swGpu?.saveRecord?.(); debugRun?.leave(); });
// (a debug run: a page that is hidden may never be seen again, so it sends what it has; who runs the page may end the run while
// the app still runs, tools/run-chrome.mjs when its time is over)
document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'hidden') debugRun?.hidden(); });
window.swDebugEnd = () => debugRun?.end({ stopped: true }).then(() => true) ?? null;
// the record as a file the player can hand on (shader digests and pipeline state only): a longer play than a run of
// tools/run-chrome.mjs, for tools/pipelines-record.mjs. Nothing is sent anywhere
window.swSavePipelines = () => {
  const text = window.swPipelines?.() ?? '', a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([text], { type: 'text/plain' })); a.download = 'pipelines.txt'; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 60000);
  return Math.max(0, text.split('\n').length - 2);   // (how many pipelines)
};
// The shaders the back end translates itself (a Direct3D app's shaders that the image has no translation of), kept in
// this origin's Cache API by their digest, so that the next run neither fetches nor translates them again: under the
// translator's own digest (a new translator, a new store; the old ones are deleted), at most 32768 (more, and the
// store starts again), and the browser may drop them when it is short of space. &warmup=0: none read or kept
const shaderStore = q.get('warmup') === '0' || typeof caches === 'undefined' ? null : (() => {
  const open = (async () => {
    const name = `pisco-shaders-${await translatorName()}`;
    for (const k of await caches.keys()) if (k.startsWith('pisco-shaders-') && k !== name) await caches.delete(k);
    let c = await caches.open(name);
    if ((await c.keys()).length > 32768) { await caches.delete(name); c = await caches.open(name); }
    return c;
  })();
  const url = (digest) => new URL(`/pisco-shaders/${digest}`, location.href).href;
  return {
    get: async (digest) => { const r = await (await open).match(url(digest)); return r ? r.json() : null; },
    put: async (digest, t) => (await open).put(url(digest), new Response(JSON.stringify(t), { headers: { 'content-type': 'application/json' } })),
  };
})();

// ---- the player: what it tells the page around it, and takes from it (docs/player.md). Messages go to the parent
// frame of the same origin (and as a `pisco` event on this window), each { player: 1, type, ... }; with &state=,
// version 2: version 1's and the state's ----
const PLAYER = q.get('state') ? 2 : 1, version = document.querySelector('meta[name="pisco-version"]')?.content || null;
const tell = (type, fields = {}) => {
  const m = { player: PLAYER, type, ...fields };
  if (window.parent !== window) window.parent.postMessage(m, location.origin);
  dispatchEvent(new CustomEvent('pisco', { detail: m }));
};
const player = { state: 'idle', t0: 0, bytes: 0, total: null, firstFrame: false, ended: false, recent: [], size: null, keyboard: null };
let stateTimer = null;
function setState(s) { player.state = s; document.body.dataset.state = s; clearTimeout(stateTimer); stateTimer = null; tell('state', { state: s, bytes: player.bytes, total: player.total }); }
// what the page and its workers read, counted as it comes; said at most ten times a second while it starts
function counted(n) {
  player.bytes += n;
  if (!stateTimer && player.state !== 'idle') stateTimer = setTimeout(() => { stateTimer = null; tell('state', { state: player.state, bytes: player.bytes, total: player.total }); }, 100);
}
const fetchFile = (u) => fetch(u).then((r) => { r.clone().arrayBuffer().then((b) => counted(b.byteLength), () => {}); return r; });
function firstFrame(fields) {
  if (player.firstFrame || player.ended) return;
  player.firstFrame = true; tell('first-frame', { ms: Math.round(performance.now() - player.t0), ...fields }); setState('running');
  poster.hidden = true; if (document.hasFocus()) keyboard(true);
}
function screenSize(width, height) {
  if (player.size?.width === width && player.size?.height === height) return;
  player.size = { width, height }; tell('size', { kind: 'screen', width, height });
}
// a line printed: kept for a crash's report; a program's first line is its first frame
function printed(l) { player.recent.push(l); if (player.recent.length > 40) player.recent.shift(); if (!drawn && l.trim() && player.state === 'starting') firstFrame({ line: l }); }
let drawn = false;   // (an app that draws, web/image.mjs's settings: its first frame is its first picture, not a line)
let imagePipelines = null;   // (the image's policy for pipelines not made yet, web/image.mjs's settings: &pipelines= is the page's)
function report(code, why) {
  return [`pisco ${version || '(a development page)'}: ${q.get('app') || q.get('image') || q.get('wasm') || ''} stopped${code !== undefined ? `, exit ${code}` : ''}${why ? `: ${why}` : ''}`,
    `after ${((performance.now() - player.t0) / 1000).toFixed(1)} s; ${navigator.userAgent}`, `gpu: ${gpuName || 'none'}`, '', ...player.recent.slice(-20)].join('\n');
}
function ended(code, crash) {
  if (player.ended) return; player.ended = true;
  const ms = Math.round(performance.now() - player.t0), last = crash || [...player.recent].reverse().find((l) => l.trim()) || '';
  if (crash) tell('crash', { code, line: last, report: report(code, crash), ms }); else tell('exit', { code, ms });
  setState(crash ? 'crashed' : 'ended');
}
function unsupported(what, message) {
  player.ended = true; tell('unsupported', { what, message }); setState('unsupported');
  status.textContent = message; startButton.hidden = true; poster.hidden = false; poster.dataset.why = message;
}
// the keyboard: the app has it while this frame has the focus. One rule for Esc: a short press is the app's; held
// for a second it gives the keyboard back (and the pointer, and leaves full screen). In full screen the page, when it
// is the top one, locks the keyboard so that the browser lets a short Esc through (a frame cannot: the page around
// it does that, docs/player.md)
function keyboard(captured, why) { if (player.keyboard === captured) return; player.keyboard = captured; tell('keyboard', { captured, ...(why ? { why } : {}) }); }
function releaseKeyboard(why) {
  keyboard(false, why);
  if (document.pointerLockElement) document.exitPointerLock();
  if (document.fullscreenElement) document.exitFullscreen().catch(() => {});
  document.activeElement?.blur?.(); if (window.parent !== window) window.parent.focus(); else window.blur();
}
let escHeld = null;
addEventListener('keydown', (e) => { if (e.code === 'Escape' && !e.repeat && player.state === 'running') escHeld = setTimeout(() => releaseKeyboard('esc'), 1000); }, true);
addEventListener('keyup', (e) => { if (e.code === 'Escape') { clearTimeout(escHeld); escHeld = null; } }, true);
addEventListener('focus', () => { if (player.state === 'running') keyboard(true); });
addEventListener('blur', () => { if (player.keyboard) keyboard(false); });
document.addEventListener('fullscreenchange', () => {
  if (window.top !== window || !navigator.keyboard?.lock) return;
  if (document.fullscreenElement) navigator.keyboard.lock(['Escape']).catch(() => {}); else navigator.keyboard.unlock();
});
// sound: a gain between the app's mixer and the speakers; muted or not, and its volume, as the page around says
let audioCtx = null, gain = null, muted = q.get('mute') === '1', volume = q.has('volume') ? +q.get('volume') : 1;
const applyVolume = () => { if (gain) gain.gain.value = muted ? 0 : volume; };
const soundState = () => tell('sound', { state: audioCtx.state, muted, volume });
// stop and restart load the page again (every worker and the GPU's work end with it): what the app saved is written first
function again(start, args) {
  const p = new URLSearchParams(location.search); p.set('autostart', start ? '1' : '0');
  if (args !== undefined) p.set('args', args);
  kept.settled().then(() => location.replace(`${location.pathname}?${p}`));
}
let nextArgs = null;
addEventListener('message', (e) => {
  const m = e.data;
  if (e.source !== window.parent || e.origin !== location.origin || !m || m.player === undefined) return;
  if (!(m.player >= 1 && m.player <= PLAYER)) { console.log(`player: a message of version ${m.player}; this player speaks ${PLAYER}`); return; }
  const args = m.args === undefined ? undefined : Array.isArray(m.args) ? asText(m.args) : String(m.args);
  if (m.type === 'args') nextArgs = args;
  else if (m.type === 'start') { if (args !== undefined) nextArgs = args; start(); }
  else if (m.type === 'stop') again(false, nextArgs ?? undefined);
  else if (m.type === 'restart') again(true, args ?? nextArgs ?? undefined);
  else if (m.type === 'release-keyboard') releaseKeyboard('page');
  else if (m.type === 'mute') { muted = m.muted !== false; applyVolume(); if (audioCtx) soundState(); }
  else if (PLAYER === 2 && ['snapshot', 'snapshots', 'restore'].includes(m.type)) {
    // (a machine's, whose runtime is gone: docs/folded.md#microvm-removed. No app has snapshots)
    tell('no-state', { why: pageState ? 'no app has snapshots' : 'this run keeps no state file', asked: m.type });
  }
  else if (m.type === 'volume') { volume = Math.max(0, Math.min(1, +m.volume || 0)); applyVolume(); if (audioCtx) soundState(); }
});

// What the app's workers say, each on its own port to this page: what one said first is read first, and nobody else gets
// it. (It was a BroadcastChannel: every other worker got each message too, a stored file's bytes with it, and one that
// waits or runs in the app's code never takes them: they stayed in memory until it ended)
function heard(m) {
  if (m.waited) { window.swGpu?.fileCall(m.waited); return; }
  if (m.ahead) { readAhead(m.ahead); return; }
  if (m.out !== undefined) {
    print(m.out); line += m.out; debugRun?.printed(1, m.out);
    const parts = line.split('\n'); line = parts.pop(); for (const l of parts) { console.log(l); printed(l); }
    if (line && !drawn && player.state === 'starting') firstFrame({ line });   // (a prompt without its line break)
  }
  if (m.fetched !== undefined) counted(m.fetched);
  if (m.refill !== undefined) startPooled(m.refill);
  // a guest thread has ended: its worker goes too, with its module's instance (some 15 MB; a game may start a thread
  // every few seconds). What it sent before, its last lines and the files it stored, came before this on the same port
  if (m.over !== undefined) { pooled.get(m.over)?.terminate(); pooled.delete(m.over); }
  if (m.gpu !== undefined) {
    if (!device) { log('gpu: no WebGPU device: the app cannot draw'); return; }
    drawn = true;
    if (q.get('SW_GPU_CAPTURE')) gpuCapture = startGpuCapture();
    startBackend({ memory, ring: m.gpu, wide, device, canvas, dir, log, capture: gpuCapture, passProbe: q.get('passprobe'), floatScan: q.get('floatscan'), onFrame: capture || hashFrames || probe !== null ? onFrame : null, keepAll: hashFrames || probe !== null, onShot,
      scale: q.get('scale') || 1, aniso: q.get('aniso') || 0, displaySize: (q.get('present') || (+q.get('scale') > 1 ? 'display' : 'frame')) === 'display' ? displaySize : null, before: q.get('SW_GPU_DRAWS') === 'before',
      pipelines: q.get('pipelines') || imagePipelines || 'wait', records: pipelinesText.then((t) => [t]), warm: q.get('warmup') !== '0', foresight: q.get('foresight') !== '0', savePipelines: q.get('warmup') === '0' ? null : savePipelines, shaderStore, translator: dxilTranslator({ log }), hitches, pieces: q.get('pieces'), storage: q.get('storage') === 'made' ? 'made' : 'written',
      verify: !!q.get('SW_GPU_VERIFY') && q.get('SW_GPU_VERIFY') !== '0', fetchFile, onPresent: (f) => { debugRun?.frame(); const size = `${f.width}x${f.height}`; if (canvas.dataset.frame !== size) canvas.dataset.frame = size; screenSize(f.width, f.height); firstFrame({}); } }).then((s) => {
      window.swGpu = s; window.swPipelines = s.pipelineRecord; window.swStops = s.stops;
      debugRun?.drawn({ backend: s, memory, gpu: { name: adapter.info?.description || adapter.info?.device || gpuName || null, vendor: adapter.info?.vendor || null, architecture: adapter.info?.architecture || null, backend: 'webgpu', rays: false } });
      // (and the WebGPU errors by kind, when there are new ones)
      let errorsSaid = 0;
      if (q.get('stats') === '1') setInterval(() => {
        console.log(`gpu stats: ${JSON.stringify({ ...s, errors: s.errors.count })}`);
        if (s.errors.count !== errorsSaid) { errorsSaid = s.errors.count; console.log(`gpu errors: ${JSON.stringify(s.errors.kinds)}`); }
      }, 3000);
    });
  }
  if (m.audio !== undefined) startAudio(m.audio);
  if (m.save !== undefined || m.remove !== undefined) kept.put(m);
  if (m.input !== undefined) startInput(m.input);
  if (m.win32input !== undefined) startWin32Input(m.win32input);
  if (m.androidInput !== undefined) startAndroidInput(m.androidInput);
  if (m.exit !== undefined && !player.ended) {
    status.textContent = `exit ${m.exit}`; document.title = `exit ${m.exit}`;
    if (line) { console.log(line); printed(line); }
    // the picture's options, when one is not the default (docs/rendering.md): what the back end did with them
    { const s = window.swGpu, p = s?.present;
      if (s && (s.scale > 1 || s.aniso || p)) console.log(`gpu picture: scale ${s.scale} (${s.scaled.targets} targets drawn larger, ${s.scaled.writes} writes and ${s.scaled.reads} read-backs in the app's pixels, ${s.scaled.depthAlts} depth textures added), anisotropy ${s.aniso === 1 ? 'off' : s.aniso || 'the app\'s'}, ${p ? `the frame ${p.frame.join('x')} into ${p.canvas.join('x')} by area (${p.samples.join('x')} samples a pixel${p.light ? ', as light' : ''})` : 'the frame as it is'}`); }
    // draws and dispatches the back end did not make, by why (stats.skipped), when there were any
    if (window.swGpu && Object.keys(window.swGpu.skipped).length) console.log(`gpu skipped: ${JSON.stringify(window.swGpu.skipped)}`);
    // the pipelines a Direct3D 11 or 12 app's draws needed: made, waited for, skipped, warmed up (web/gpu/pipelines.js)
    if (window.swGpu?.pipes?.made || window.swGpu?.pipes?.warm.records) console.log(`gpu pipelines: ${statsLine(window.swGpu.pipes)}; frames: the longest gap ${Math.round(window.swGpu.frameGaps.longest)} ms, ${window.swGpu.frameGaps.over50} over 50 ms`);
    // an app drawn through the explicit records (Direct3D 9): what the back end made of them, in one line
    if (window.swGpu?.explicit?.draws) console.log(`gpu explicit records: ${JSON.stringify(window.swGpu.explicit)}, ${window.swGpu.presents} presents, ${window.swGpu.errors.count} WebGPU errors`);
    // what was sent to the GPU, a frame (web/gpu/sent.js)
    if (window.swGpu?.sent?.frames) console.log(window.swGpu.sentLine());
    if (window.swGpu?.queriesLine?.()) console.log(window.swGpu.queriesLine());
    if (window.swGpu?.timesLine?.()) console.log(window.swGpu.timesLine());
    if (window.swGpu?.copiesLine?.()) console.log(window.swGpu.copiesLine());
    if (window.swGpu?.computeLine?.()) console.log(window.swGpu.computeLine());
    if (window.swGpu?.uploadsLine?.()) console.log(window.swGpu.uploadsLine());   // (web/gpu/uploads.js)
    if (window.swGpu?.piecesLine?.()) console.log(window.swGpu.piecesLine());   // (web/gpu/pieces.js)
    if (window.swGpu?.storageLine?.()) console.log(window.swGpu.storageLine());   // (web/gpu/storage.js)
    if (window.swGpu?.viewFormatsLine?.()) console.log(window.swGpu.viewFormatsLine());   // (web/gpu/view-formats.js)
    if (window.swGpu?.layersLine?.()) console.log(window.swGpu.layersLine());
    if (window.swGpu?.geometryLine?.()) console.log(window.swGpu.geometryLine());
    if (window.swGpu?.bareLine?.()) console.log(window.swGpu.bareLine());
    if (window.swGpu?.constantsLine?.()) console.log(window.swGpu.constantsLine());   // (a Direct3D 11 app's: web/gpu/layouts.js)
    // what the app stored last is written to OPFS first (an app that saves as it quits: Narbacular Drop's system.opt)
    // (and the frames still being read back are given to the page first: hash=1, capture=1)
    kept.settled().then(() => pageState?.settled()).then(() => window.swGpu?.settled?.()).then(() => { gpuCapture?.end(); return gpuCapture?.sent(); }).catch(() => {}).then(() => debugRun?.end({ code: m.exit, failed: m.crash })).catch(() => {}).then(() => { ended(m.exit, m.crash); console.log(`pisco exit ${m.exit}`); });
  }
}

// ---- before anything is fetched: what the browser lacks. Shared memory needs cross-origin isolation; an app that
// draws needs WebGPU (its config says so: web/image.mjs; &needs=webgpu, before the config is read) ----
const needsSay = { isolation: 'This page is not cross-origin isolated (COOP and COEP), so it has no shared memory: no app can run in it.',
  webgpu: 'This app draws with WebGPU, which this browser does not have (or has turned off).' };
let adapter = null, gpuName = '', starting = false;
const gpuP = (async () => {
  try { adapter = navigator.gpu ? await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' }) : null; } catch (err) { log(`gpu: ${err.message}`); }
  if (adapter) gpuName = `${adapter.info?.vendor || ''} ${adapter.info?.architecture || ''} ${adapter.info?.description || ''}`.trim();
  return adapter;
})();
// where the image is read from: a URL, the tree beside the page, or this origin's OPFS (the same tree, of the page's version)
const fromOpfs = q.get('from') === 'opfs' && !q.get('image');
const imageSource = q.get('image') ? httpSource(new URL(q.get('image'), location.href).href)
  : q.get('app') && version ? (fromOpfs ? opfsSource(q.get('app'), version) : httpSource(new URL(`../../images/${encodeURIComponent(q.get('app'))}/${version}/`, location.href).href)) : null;
async function start() {
  if (starting || player.ended) return; starting = true;
  player.t0 = performance.now(); startButton.hidden = true;
  setState('checking');
  if (!crossOriginIsolated) { unsupported('isolation', needsSay.isolation); console.log('pisco exit 125'); return; }
  await gpuP;
  if (!adapter && q.get('needs')?.split(',').includes('webgpu')) { unsupported('webgpu', needsSay.webgpu); console.log('pisco exit 125'); return; }
  // an app image: its documents first (index.json, the manifest, the config: a few kB), then what the app needs is known
  if (q.get('from') === 'opfs' && imageSource) log('image: from=opfs goes with ?app=: ?image= is read from its URL');
  if (q.get('app') && !version) log('image: ?app= needs the page as tools/web-export.mjs writes it (play/<version>/); ?image=<url> otherwise');
  let image = null;
  if (imageSource || q.get('app')) {
    image = imageSource ? await readImage(imageSource, { onBytes: counted }).catch((e) => { log(e.message); return null; }) : null;
    if (!image) { ended(125, `the image could not be read: ${player.recent.at(-1) || 'no image'}`); console.log('pisco exit 125'); return; }
    if (image.settings.draws && !adapter) { unsupported('webgpu', needsSay.webgpu); console.log('pisco exit 125'); return; }
    // (&start=<id>: one of the image's other starts, docs/spec/recipe.md#starts; &without= leaves features out here too)
    if (q.get('start')) {
      const out = (q.get('without') || '').split(','), s = startOf(image.settings, q.get('start'), new Set([...(adapter?.features ?? [])].filter((f) => !out.includes(f))));
      if (s.why) { log(`image: ${s.why}`); unsupported('start', s.why); console.log('pisco exit 125'); return; }
      image.settings.args = s.args;
    }
  }
  try { await run(image); } catch (err) { log(`pisco: ${err.message}`); ended(125, err.message); console.log('pisco exit 125'); }
}
// An app's memory: up to 4 GiB. A browser that will not set that much address space aside for a shared memory (a
// phone's) gives less, and the app runs until it asks for more than that. Said once, in the console and in a crash's
// report, not in the app's terminal
// A wasm64 build's memory (docs/memory.md) is 64-bit, of the module's maximum (16 GiB), less where refused
let memoryPages = [65536, 32768, 16384, 8192, 4096, 2048];
function sharedMemory(initial = 1024, info = null) {
  let refused = null;
  if (info?.memory64) for (const maximum of [info.maximum ?? 262144n, 131072n, 65536n].filter((p, i, a) => i === 0 || p < a[0])) {
    try {
      const m = appMemory({ ...info, maximum });
      if (refused) { const l = `memory: at most ${maximum / 16n} MiB here (this browser refused more: ${refused.message})`; console.log(l); player.recent.push(l); }
      return m;
    } catch (err) { refused = refused || err; }
  }
  if (info?.memory64) throw refused;
  for (const maximum of [...memoryPages]) {
    try {
      const m = new WebAssembly.Memory({ initial, maximum, shared: true });
      if (refused) { const l = `memory: at most ${maximum / 16} MiB here (this browser refused more: ${refused.message})`; console.log(l); player.recent.push(l); }
      return m;
    } catch (err) { refused = refused || err; memoryPages = memoryPages.filter((p) => p !== maximum); }
  }
  throw refused || new RangeError('this browser gives no shared memory');
}
// A Linux app's processes (web/kernel.mjs): neofetch's run is 82 forks and 10 programs executed, each a memory of
// its own. WebKit sets address space aside for a shared memory's maximum, and gives about 13 memories of 4 GiB at once
// (38 of 1 GiB, 62 of 512 MiB; Playwright's WebKit on Linux); the memories of ended processes were not freed while
// neofetch ran, and its 13th fork was refused one ("Out of memory", as on an iPhone). So the memory of a process that
// has ended is kept, a few of them, and given to the next process of its size (a fork's copy overwrites all of it, an
// execve's is zeroed first), and an execve's program gets the process's own. neofetch's run then makes 5 memories, not
// 93, and ends as recorded in that WebKit with 12 memories of 4 GiB taken before it starts
const spare = [], SPARE = 4;
function processMemory(pages, zero) {
  const i = spare.findIndex((m) => m.buffer.byteLength === pages * 65536);
  if (i < 0) return sharedMemory(pages);
  const m = spare.splice(i, 1)[0]; if (zero) new Uint8Array(m.buffer).fill(0);
  return m;
}
async function run(image) {
  setState('fetching');
  // the GPU: what it can do is known before the app asks
  if (adapter) {
    try {
      // (without=: features the device is made without, as on a device that lacks them)
      const opened = await openDevice(adapter, (q.get('without') || '').split(',')), want = opened.features; device = opened.device;
      device.lost.then((i) => log(`gpu: device lost: ${i.message}`));
      console.log(`gpu: ${gpuName} features: ${want.join(' ') || 'none'}; ${device.limits.maxSampledTexturesPerShaderStage} sampled textures a stage`);
    } catch (err) { log(`gpu: ${err.message}`); }
  } else log('gpu: WebGPU is not available in this browser');
  // the image's drive (drive.json, or below <image>/c/) and its modules; the most it can read is said as `total`
  let wasm, driveMs = 0;
  if (image) {
    driveMs = performance.now(); await image.loadDrive(); driveMs = performance.now() - driveMs;
    player.total = player.bytes + image.module.size + (image.driveIndex ? image.driveIndex.entries.reduce((n, e) => n + (e.size || 0), 0) : 0);
    tell('state', { state: 'fetching', bytes: player.bytes, total: player.total });
    wasm = await image.wasm();
  } else wasm = await (await fetchFile(q.get('wasm'))).arrayBuffer();
  setState('compiling');
  const memInfo = image ? checkMemory(image.config, memoryImport(wasm)) : memoryImport(wasm);   // (an image's config says which)
  apart = await compileApart(wasm instanceof ArrayBuffer ? wasm : wasm.byteLength === wasm.buffer.byteLength ? wasm.buffer : wasm.slice().buffer); wasm = null;
  const module = apart.forks ? await apart.whole() : null;   // (null: only the app's threads hold it)
  setState('starting');
  drawn = !!image?.settings.draws; imagePipelines = image?.settings.pipelines ?? null;
  if (image) {
    drive = image.drive; folder = image.settings.folder;
    // the GPU back end's own reads (shaders) by URL: below <image>/c/, or for a drive.json a file by its hash (a blob
    // URL for an image in OPFS)
    if (drive) dir = drive + folder.split('/').map(encodeURIComponent).join('/') + '/';
    else { const d = Drive.fromIndex(image.driveIndex); dir = (rel) => { const h = d.sha256(driveName(rel, folder)); return h ? fileUrl(image.files, h) : null; }; }
    console.log(`image: ${image.settings.name} (manifest ${image.digest}${image.driveIndex ? `, drive.json: ${image.driveIndex.entries.length} entries` : ''}${fromOpfs && image.files ? `, from OPFS: ${image.files.size} blob URLs in ${Math.round(driveMs)} ms` : ''})`);
  }
  else dir = new URL(q.get('exe'), location.href).href.replace(/[^/]*$/, ''); // the app's folder
  let rooted = null;   // (&root=: the exe is below its app's root, which is a folder of C:, as Node's SW_ROOT)
  if (!image && q.get('root')) {
    const url = new URL(q.get('root'), location.href).href.replace(/\/*$/, '/'), exe = new URL(q.get('exe'), location.href).href;
    if (!exe.startsWith(url)) throw new Error(`exe=${q.get('exe')} is not below root=${q.get('root')}`);
    rooted = { url, ...rootedApp(exe.slice(url.length).split('/').map(decodeURIComponent).join('/'), q.get('SW_EXE') ?? undefined) };
  }
  // (64 MiB at first, or what the module declares when that is more: an app whose images end high, tools/build-app.sh)
  memory = sharedMemory(Math.max(1024, Number(memInfo?.initial ?? 0n)), memInfo); wide = !!memInfo?.memory64;
  const tids = new Int32Array(new SharedArrayBuffer(4)); tids[0] = 1;
  const argText = nextArgs ?? q.get('args') ?? '';
  const given = words(argText), args = given.length || !image ? given : image.settings.args;   // (arguments given replace the image's)
  // a debug run (&SW_DEBUG_RUN=1): what is started, as the Node host says it
  if (debugPage) {
    const c = image?.config, about = c ? { app: { name: c.name ?? image.settings.name, version: c.about?.version ?? null, revision: c.about?.revision ?? null, image: image.digest } } : { app: { name: (q.get('exe') || q.get('wasm') || '').split('/').pop().replace(/\.[^.]*$/, ''), module: wasm.byteLength } };
    try { debugRun = debugPage.openPageRun({ q, search: location.search, origin: location.origin, about: { ...about, args }, say: log }); } catch (e) { log(e.message); ended(2); console.log('pisco exit 2'); return; }
  }
  status.textContent = 'running';
  ctl = new Int32Array(new SharedArrayBuffer(16 * POOL + 4));   // (four words a worker; the last: 1 when none came, worker.js, spawn)
  const env = { ...(image ? image.settings.env : rooted ? rooted.env : {}) }; for (const [k, v] of q) if (k.startsWith('SW_')) env[k] = k === 'SW_REGISTRY' && env[k] ? `${env[k]}\n${v}` : v;
  // the zone of this computer, for an app on the host's clock (docs/spec/platforms/windows.md, Local time)
  if (env.SW_TZ === undefined && !env.SW_CLOCK) { const zone = zoneRule(); if (zone) env.SW_TZ = zone; }
  if (q.get('trace')) env.SW_TRACE = q.get('trace');
  // a Linux app: the page is its terminal, as wide as the text area (&SW_TTY=0: its output is a pipe instead)
  if (image && !image.settings.draws) document.body.classList.add('text');
  if (image?.settings.text) {
    const probe1 = document.createElement('span'); probe1.textContent = 'M'.repeat(50); out.append(probe1); const w = probe1.getBoundingClientRect().width / 50; probe1.remove();
    if (env.SW_TTY === undefined) env.SW_TTY = `${Math.max(40, Math.min(240, Math.floor(out.clientWidth / (w || 8.4))))}x40`;
    const [cols, rows] = env.SW_TTY.split('x').map(Number); if (cols && rows) { term.cols = cols; term.rows = rows; tell('size', { kind: 'terminal', cols, rows }); }
  }
  if (q.get('pace') === 'off') env.SW_PACE = 'off';
  if (q.get('state')) pageState = await (await import('./state.js')).openState({ q, app: image ? image.settings.name : q.get('exe'), log, tell });
  let store = [];
  pipelinesOf(image ? `image:${image.settings.name}` : new URL(q.get('exe'), location.href).pathname);
  try { store = pageState ? await pageState.readSaves() : await openStore(image ? `image:${image.settings.name}` : new URL(q.get('exe'), location.href).pathname); if (store.length) console.log(`storage: ${store.length} file(s) from earlier sessions`); } catch (e) { log(`storage: ${e.message} (saves will not survive a reload)`); }
  // a Linux app: its processes (web/kernel.mjs), each a worker this page starts (the first, a fork's, an execve's)
  const kernel = apart.forks ? createKernel() : null, programs = image?.config.programs || null;
  // a game that asks Steam (docs/spec/host.md#steam): only a page of a PISCO on this computer can have it asked, by the
  // name `pisco open` serves the image under. On any other site, and for an image from elsewhere, the answer is no
  const here = ['127.0.0.1', 'localhost'].includes(location.hostname) && q.get('app') && !q.get('image');
  const steam = here && image?.settings.steamApp ? { app: image.settings.steamApp, name: q.get('app') } : null;
  boot = { module, memory, dir: typeof dir === 'function' ? null : dir, drive, driveIndex: image?.driveIndex || null, files: image?.files || null, folder, rooted, steam, tids, args, env, store,
    t0: performance.timeOrigin, clockWords: clockWords(), kernel, programs, hitches, wide: !!memInfo?.memory64 };
  for (let i = 0; i < (image?.settings.pool ?? POOL); i++) startPooled(i);
  const compiled = new Map();
  const moduleOf = (digest) => { if (!compiled.has(digest)) compiled.set(digest, image.blob(digest).then((b) => WebAssembly.compile(b))); return compiled.get(digest); };
  // a process's memory may go to another once the process has left the app's code: not the first process's, which the
  // page's rings are in, nor one a thread of the process may still be using
  const reusable = (data) => data.memory !== memory && Atomics.load(data.tids, 0) === 1;
  const startProcess = (data) => {
    const w = new Worker(new URL('worker.js', import.meta.url), { type: 'module' }); workers.push(w);
    let taken = false, left; const leaving = new Promise((r) => { left = r; });   // (its memory taken by its execve's program)
    w.onmessage = async (e) => {
      if (e.data.app) { heard(e.data.app); return; }
      const m = e.data, one = () => new Int32Array(new SharedArrayBuffer(4)).fill(1);
      // a fork or an execve: the process waits (worker.js) until its new memory is made, or could not be (the browser
      // refused one: the fork or the execve fails with ENOMEM). A fork's is a copy of the parent's memory as it is
      const made = (what, f) => { let mem = null; try { mem = f(); } catch (err) { log(`${what}: ${err.message}`); } Atomics.store(m.done, 0, mem ? 1 : 2); Atomics.notify(m.done, 0); return mem; };
      if (m.fork) {
        const copy = made('fork', () => { const c = processMemory(m.fork.pages, false); new Uint8Array(c.buffer).set(new Uint8Array(data.memory.buffer, 0, m.fork.pages * 65536)); return c; });
        if (copy) startProcess({ ...boot, module: m.fork.module, memory: copy, pid: m.fork.pid, mode: 'fork', tids: one(), args: [], tid: 0, pool: { ctl, slot: -1 } });
      }
      // a process that has ended, or whose execve was taken, and has left the app's code: its memory is for the next
      if (m.ended !== undefined) {
        w.terminate(); left();
        if (!taken && reusable(data) && spare.length < SPARE) spare.push(data.memory);
      }
      // an execve: the program gets the process's own memory, zeroed once the process has left, when it is the size a
      // program starts with (64 MiB); another otherwise
      if (m.exec) {
        taken = reusable(data) && data.memory.buffer.byteLength === 1024 * 65536;
        const mem = made('execve', () => (taken ? data.memory : processMemory(1024, true))); if (!mem) return;
        const mod = await moduleOf(m.exec.program.blob);
        if (taken) { await leaving; new Uint8Array(mem.buffer).fill(0); }
        startProcess({ ...boot, module: mod, memory: mem, pid: m.exec.pid, mode: 'exec', tids: one(),
          args: m.exec.args, env: { ...env, ...m.exec.settings }, tid: 0, pool: { ctl, slot: -1 } });
        w.terminate();
      }
    };
    give(w, data);
  };
  startProcess({ ...boot, tid: 0, pid: 1, mode: 'start', pool: { ctl, slot: -1 } });
}

// ---- idle: a poster (&poster=<url>) and a start button until a click or a `start` message; the developer's page
// (?image=, ?wasm=) starts at once, as before, and so does any page with &autostart=1 ----
const poster = document.getElementById('poster'), startButton = document.getElementById('start');
if (q.get('poster')) { const img = document.createElement('img'); img.src = new URL(q.get('poster'), location.href).href; img.alt = ''; poster.prepend(img); }
if (q.get('embed') === '1') document.body.classList.add('embed');
startButton.addEventListener('click', () => start());
tell('ready', { version, app: q.get('app') || null, embed: q.get('embed') === '1' });
setState('idle');
if (!crossOriginIsolated) { status.textContent = needsSay.isolation; unsupported('isolation', needsSay.isolation); console.log('pisco exit 125'); }
else {
  // said at once, before a click, when the page around has told what the app needs and the browser lacks it
  gpuP.then((a) => { if (!a && q.get('needs')?.split(',').includes('webgpu')) unsupported('webgpu', needsSay.webgpu); });
  const auto = q.get('autostart') ?? (q.get('image') || q.get('wasm') ? '1' : '0');
  if (auto === '1') start(); else { poster.hidden = false; status.textContent = 'ready'; }
}
