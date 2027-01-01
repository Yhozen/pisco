// SPDX-License-Identifier: GPL-2.0-or-later
// Runs a lifted app under Node: node run-node.mjs app.wasm <the app's .exe> [app arguments...]
//                              or node run-node.mjs <image> [app arguments...] (an app image: web/image.mjs, docs/images.md;
//                              its file layers are the app's C: drive, its config says which exe, its registry, ...)
// Environment: SW_* variables reach the runtime (SW_TRACE, SW_STRICT, SW_CLOCK, ...); SW_SAVES, SW_SESSION and SW_AUDIO_WAV
// are the host's too. SW_DUMP_RAW=<file> writes each presented frame as packed RGBA (ffmpeg: -f rawvideo -pix_fmt rgba);
// SW_KEYS=<json> is a scripted keyboard ([[ms, code, keyCode, down], ...], times on the virtual clock, as tools/run-chrome.mjs);
// SW_GPU=native draws with this machine's GPU (web/gpu/native-host.mjs has its settings); without it nothing is drawn (null.js).
// SW_WINDOW=full or <width>x<height>: with SW_GPU=native, a window with the picture, the keyboard, the mouse and the sound
// (web/gpu/window.mjs, docs/native-host.md); the app is told of the screen it is on (SW_DISPLAY) and of the GPU's memory (SW_GPU_MEMORY).
// SW_MAX_FRAMES is the runtime's (videoout). SW_STATE=<file>: the app's state file, an AgentFS database
// (web/state-node.mjs, imported only then: an app's saves in it). SW_ROOT=<folder> (a Linux app): the folder is the root of its file system and every program
// in it has its module beside it (bin/bash -> bin/bash.wasm), for execve; with SW_EXE=<path of the first program>.
// SW_ROOT=<folder> (a Windows app whose exe lies below its game's root: <folder>/G1R/Binaries/Win64/x.exe): the folder is
// C:\Game, and the app's paths and its current folder are where its exe is there, as in an image (SW_EXE='C:\...\x.exe':
// another place on the drive).
// The main thread only supervises: the app's threads (its main thread too) run in workers, so an exit
// from any of them ends the process even while others are blocked.
import fs from 'node:fs'; import zlib from 'node:zlib';
import path from 'node:path';
import os from 'node:os'; import { execFileSync } from 'node:child_process'; import { fileURLToPath } from 'node:url';
import { Worker, isMainThread, workerData, parentPort, threadId } from 'node:worker_threads';
import module from 'node:module';
import { captureFolder, fileSink } from './gpu/capture-node.mjs';
import { zoneRule } from './zone.mjs';
import { appClock } from './clock.mjs';

// an RGBA picture as a PNG file (SW_SHOT)
function writePng(file, rgba, w, h) {
  const crcT = Array.from({ length: 256 }, (_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c >>> 0; });
  const crc = (b) => { let c = ~0; for (const x of b) c = crcT[(c ^ x) & 255] ^ (c >>> 8); return (~c) >>> 0; };
  const chunk = (t, d) => { const b = Buffer.alloc(12 + d.length); b.writeUInt32BE(d.length, 0); b.write(t, 4); d.copy(b, 8); b.writeUInt32BE(crc(b.subarray(4, 8 + d.length)), 8 + d.length); return b; };
  const raw = Buffer.alloc((w * 4 + 1) * h); for (let y = 0; y < h; y++) Buffer.from(rgba.buffer, rgba.byteOffset + y * w * 4, w * 4).copy(raw, y * (w * 4 + 1) + 1);
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 6;
  fs.writeFileSync(file + '.part', Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 1 })), chunk('IEND', Buffer.alloc(0))]));
  fs.renameSync(file + '.part', file);
}
// A file put in the place of another. On Windows that is refused while any program has the other open (a virus scanner, a backup, an
// indexer reads each new file for a moment): asked again for two seconds. After that the app goes on, and what it wrote stays beside it
function renameOver(part, file) {
  for (let ms = 1; ; ms *= 2) {
    try { fs.renameSync(part, file); return; } catch (e) {
      if (!['EPERM', 'EACCES', 'EBUSY'].includes(e.code)) throw e;
      if (ms > 1024) { writeOut(2, `pisco: ${file} could not be replaced (${e.code}: another program has it open?): what was saved is in ${part}\n`); return; }
      Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
    }
  }
}
const GPU_OPEN = new BroadcastChannel('pisco-gpu'); // an app thread opened the GPU ring: the supervisor runs the null back end
// A write to the terminal's output, all of it. Node makes a pipe it was started with non-blocking, and writeSync on one
// that is full fails (EAGAIN) or writes a part: a reader that was busy for a moment (tools/perf/frames.mjs, a loaded
// machine) ended the run with exit code 121 or 123 and lost its last lines. This waits a millisecond and goes on.
const nap = new Int32Array(new SharedArrayBuffer(4));
function writeOut(fd, data) {
  const b = typeof data === 'string' ? Buffer.from(data) : data;
  for (let at = 0; at < b.length;) {
    try { at += fs.writeSync(fd, b, at, b.length - at); }
    catch (e) { if (e.code !== 'EAGAIN') throw e; Atomics.wait(nap, 0, 0, 1); }
  }
}
const STACK_MB = +(process.env.PISCO_STACK_MB || 64); // wasm frames of recursive guest code live on the worker's native stack
// Node's compile cache (in the system's temporary folder) for the host's modules, here and in the workers: about 4 ms
module.enableCompileCache?.();
// The first process's worker starts first, and is given its data when the main thread has it: a worker takes about
// 33 ms to start, which then overlaps the main thread's imports and compile (docs/speed.md, change 10; docs/folded.md#daisy-speed-196).
const early = isMainThread ? new Worker(new URL(import.meta.url), { workerData: { early: true }, resourceLimits: { stackSizeMb: STACK_MB } }) : null;
// (imported after that start, in both threads)
const [{ sessionEnv, sessionSteps }, { isImageDir, openImageDir, driveName, blobPath, rootedApp, rootedName, isWindowsExe }, { createKernel, processImports }] =
  await Promise.all([import('./session.mjs'), import('./image.mjs'), import('./kernel.mjs')]);

if (isMainThread) {
  // SW_AUDIO_WAV: the file starts as a WAV header (48 kHz, stereo, 32-bit float) with no sound; the app's threads
  // add to it (audio_dump below)
  if (process.env.SW_AUDIO_WAV) {
    const h = Buffer.alloc(44); h.write('RIFF', 0); h.writeUInt32LE(36, 4); h.write('WAVEfmt ', 8); h.writeUInt32LE(16, 16); h.writeUInt16LE(3, 20); h.writeUInt16LE(2, 22); h.writeUInt32LE(48000, 24); h.writeUInt32LE(48000 * 8, 28); h.writeUInt16LE(8, 32); h.writeUInt16LE(32, 34); h.write('data', 36);
    fs.writeFileSync(process.env.SW_AUDIO_WAV, h);
  }
  // a wasm64 build's memory (web/memory64.mjs): only this thread makes the app's memory
  const { memoryImport, appMemory, checkMemory } = await import('./memory64.mjs');
  const [first, ...rest] = process.argv.slice(2);
  let image = null, module, args, dir = null, mem = null, rooted = null;
  if (await isImageDir(first)) {
    image = await openImageDir(first);
    mem = checkMemory(image.config, memoryImport(image.wasm)); module = await WebAssembly.compile(image.wasm); image.wasm = null;
    args = rest.length ? rest : image.settings.args;   // (arguments given replace the image's, as a container's command does)
  } else {
    const [exePath, ...more] = rest; args = more;
    process.env.SW_LATE_EXE = path.resolve(exePath); process.env.SW_LATE_OUT = path.dirname(path.resolve(first));
    const bytes = fs.readFileSync(first); mem = memoryImport(bytes); module = await WebAssembly.compile(bytes);
    const exe = path.resolve(exePath), root = process.env.SW_ROOT ? path.resolve(process.env.SW_ROOT) : null, start = Buffer.alloc(4096);
    dir = root ?? path.dirname(exe); // the app's folder: its exe and the DLLs it ships
    if (root) { try { const fd = fs.openSync(exe, 'r'); fs.readSync(fd, start, 0, 4096, 0); fs.closeSync(fd); } catch {} }
    if (root && isWindowsExe(start)) {   // (its root is a folder of C:, and the exe's folder the app's: web/image.mjs)
      const below = path.relative(root, exe).split(path.sep);
      if (below[0] === '..' || path.isAbsolute(below[0])) { console.error(`run-node: ${exePath} is not below SW_ROOT=${process.env.SW_ROOT}`); process.exit(2); }
      try { rooted = { root, ...rootedApp(below.join('/'), process.env.SW_EXE) }; } catch (e) { console.error(`run-node: ${e.message}`); process.exit(2); }
      dir = path.dirname(exe);
    }
  }
  // a Linux app: its processes (web/kernel.mjs), each in a worker of its own
  const kernel = WebAssembly.Module.exports(module).some((e) => e.name === 'rt_fork_resume') ? createKernel() : null;
  const programs = image?.config.programs || null;   // an app image's other programs: path -> module blob
  // a wasm64 build's memory is 64-bit, of the module's maximum (docs/memory.md); every other app's is wasm32's 4 GiB
  const memory = appMemory(mem), wide = !!mem?.memory64;
  const tids = new Int32Array(new SharedArrayBuffer(4)); tids[0] = 1;
  // SW_SAVES=<folder>: what the app keeps between runs (rt/vfs.c) lives there: its persistent storage (S:\) at the
  // top, a Windows desktop app's writes in its own folder (the top layer over it) in <folder>/@game, and what it
  // writes under its user's folders (C:\Users\player, C:\Documents and Settings\player) and in the folder it is started
  // in, when that is another (SW_CWD), in <folder>/@c
  const saves = process.env.SW_SAVES ? path.resolve(process.env.SW_SAVES) : null, store = [];
  const walk = (d, rel, mount) => { let es = []; try { es = fs.readdirSync(d, { withFileTypes: true }); } catch {} for (const e of es) {
    const p = path.join(d, e.name), r = rel ? `${rel}/${e.name}` : e.name;
    if (e.isDirectory() && !rel && e.name.startsWith('@')) walk(p, '', e.name.slice(1)); else if (e.isDirectory()) walk(p, r, mount); else if (!e.name.endsWith('.pisco-part')) { const st = fs.statSync(p); store.push({ name: `${mount}/${r}`, file: p, size: st.size, time: st.mtimeMs }); } } };
  if (saves) walk(saves, '', 'pls');
  // the null GPU back end's account of the explicit records (Direct3D 9): a run in which any was inconsistent fails
  let gpu = null, state = null; const say = (s) => writeOut(2, `pisco: ${s}\n`);
  // SW_GPU_CAPTURE=<folder under out/>: the GPU ring's records of some frames and the bytes they read (web/gpu/capture.js)
  let capDir = null, cap = null;
  if (process.env.SW_GPU_CAPTURE) { try { capDir = captureFolder(process.env.SW_GPU_CAPTURE); } catch (e) { say(e.message); process.exit(2); } }
  // an exit from any of the app's threads: a flag in shared memory ([0] set, [1] the code) that this thread waits on.
  // (Not a BroadcastChannel: with one open in a blocked worker, Node took about 50 ms more to end the process.)
  const exitFlag = new Int32Array(new SharedArrayBuffer(8));
  Atomics.waitAsync(exitFlag, 0, 0).value.then(async () => { cap?.end(); await gpu?.settled?.(); const s = gpu?.summary(); if (s) say(s); const t = gpu?.sent?.(); if (t) say(t); const ql = gpu?.queriesLine?.(); if (ql) say(ql); const pl = gpu?.pipelinesLine?.(); if (pl) say(pl); const ry = gpu?.raysLine?.(); if (ry) say(ry); const code = exitFlag[1] || (gpu?.errors ? 119 : 0); if (state) state.end(code); else (await import('./leave.mjs')).leave(code); });
  // SW_SESSION=<session.json>: the runtime's session player gets its steps (rt/windows-x86/input.c)
  const env = Object.fromEntries(Object.entries(process.env).filter(([k]) => k.startsWith('SW_')));
  // the image's settings for the runtime (its registry values: SW_REGISTRY), with the environment's after them
  if (image) for (const [k, v] of Object.entries(image.settings.env)) env[k] = k === 'SW_REGISTRY' && env[k] ? `${v}\n${env[k]}` : env[k] ?? v;
  if (rooted) for (const [k, v] of Object.entries(rooted.env)) env[k] ??= v;
  const imageDir = image ? path.resolve(first) : null, folder = image ? image.settings.folder : null;
  if (process.env.SW_SESSION) { const s = JSON.parse(fs.readFileSync(process.env.SW_SESSION, 'utf8')); env.SW_SESSION_STEPS = sessionSteps(s); for (const [k, v] of Object.entries(sessionEnv(s))) if (!(k in env)) env[k] = v; }
  // the zone of this computer, for an app on the host's clock (docs/spec/platforms/windows.md, Local time)
  if (env.SW_TZ === undefined && !env.SW_CLOCK) { const zone = zoneRule(); if (zone) env.SW_TZ = zone; }
  const native = process.env.SW_GPU === 'native';   // (drawn for real, on this machine's GPU: web/gpu/native-host.mjs)
  if (process.env.SW_GPU && !native && process.env.SW_GPU !== 'null') { say(`SW_GPU=${process.env.SW_GPU}: native or null`); process.exit(2); }
  // SW_DEBUG_RUN=<folder>: how the run went, as files (web/gpu/debug-run.mjs), loaded only when asked for
  let run = null;
  if (process.env.SW_DEBUG_RUN) {
    if (!native) { say('SW_DEBUG_RUN needs SW_GPU=native'); process.exit(2); }
    const c = image?.config, exe = rest[0] || first, about = c ? { app: { name: c.name, version: c.about?.version ?? null, revision: c.about?.revision ?? null, image: image.digest } } : { app: { name: path.basename(exe, path.extname(exe)), module: fs.statSync(first).size } };
    try { run = (await import('./gpu/debug-run.mjs')).openRun({ folder: process.env.SW_DEBUG_RUN, env, say, about: { ...about, args } }); } catch (e) { say(e.message); process.exit(2); }
  }
  let ready = null;
  if (process.env.SW_WINDOW) {
    if (!native) { say('SW_WINDOW needs SW_GPU=native'); process.exit(2); }
    try {
      ready = await (await import('./gpu/native-host.mjs')).prepareNative({ window: process.env.SW_WINDOW, log: say, title: image?.config.about?.display_name ?? image?.config.name ?? path.basename(rest[0] || first, path.extname(rest[0] || first)),
        ended: () => { exitFlag[1] = 0; Atomics.store(exitFlag, 0, 1); Atomics.notify(exitFlag, 0); } });
    } catch (x) { say(`no window: ${x.message}`); process.exit(1); }
    env.SW_DISPLAY ??= `${ready.window.screen.join('x')}@${ready.window.hz}`; if (ready.memory) env.SW_GPU_MEMORY ??= `${ready.memory}`;
  }
  GPU_OPEN.onmessage = async (e) => {
    if (typeof e.data === 'object') { ready?.window?.opened(e.data, memory); return; }   // (what a thread of the app opened: its input, its sound)
    const { startNull } = await import('./gpu/null.js');
    if (capDir && !cap) {
      const { startCapture } = await import('./gpu/capture.js');
      cap = startCapture({ memory, wide, from: +(process.env.SW_GPU_CAPTURE_FROM || 0), frames: +(process.env.SW_GPU_CAPTURE_FRAMES || 1), shot: process.env.SW_GPU_CAPTURE_AT || null, sink: fileSink(capDir), log: say, host: 'node',
        onEnd: () => say(`gpu capture: written to ${path.relative(process.cwd(), capDir) || '.'} (node tools/gpu-replay.mjs ${path.relative(process.cwd(), capDir)})`) });
    }
    if (!native) { gpu = startNull(memory, e.data, { dir, log: say, wide, capture: cap }); return; }
    try {
      const { startNative } = await import('./gpu/native-host.mjs');
      const read = image ? (name) => image.drive.read(driveName(name, folder)) : (name) => fs.promises.readFile(process.env.SW_SHADERS && name.startsWith('shaders/') ? path.join(process.env.SW_SHADERS, name.slice(8)) : path.join(dir, name));
      gpu = await startNative({ ready, run, memory, ring: e.data, wide, read, log: say, capture: cap, png: writePng, shots: path.resolve(process.env.SW_SHOTS || path.join(image ? first : path.dirname(first), 'shots')) });
    } catch (x) { say(`the native GPU host did not start: ${x.stack}`); process.exit(1); }
  };
  const compiled = new Map();
  const moduleOf = (where) => {
    const key = where.file || where.blob;
    if (!compiled.has(key)) compiled.set(key, WebAssembly.compile(where.file ? fs.readFileSync(where.file) : fs.readFileSync(path.join(imageDir, blobPath(where.blob)))));
    return compiled.get(key);
  };
  // SW_STATE: the app's state file (web/state-node.mjs, loaded only when asked for)
  if (process.env.SW_STATE) state = await (await import('./state-node.mjs')).startState({ say, store, saves,
    app: image ? image.config.name : path.basename(rest[0] || first, path.extname(rest[0] || first)).toLowerCase() });
  // a React Native app's input (rt/react-native/host.c): lines of SW_INPUT=<file> as it grows, each an event into
  // the process's ring (`tap X Y`, `touch down|move|up X Y`, `key CODE`, `key down|up CODE`, `text ...`)
  const startAndroidInput = (addr) => {
    const i32 = new Int32Array(memory.buffer, addr, 4), cap = i32[2];
    const push = (type, action, x, y, keycode, text) => {
      const w = Atomics.load(i32, 0); if (w - Atomics.load(i32, 1) >= cap) return;
      const at = addr + 16 + 96 * (w % cap), dv = new DataView(memory.buffer, at, 96);
      dv.setInt32(0, type, true); dv.setInt32(4, action, true); dv.setFloat32(8, x, true); dv.setFloat32(12, y, true); dv.setInt32(16, keycode, true); dv.setInt32(20, 0, true);
      const t = new Uint8Array(memory.buffer, at + 24, 64); t.fill(0); t.set(Buffer.from(text || '').subarray(0, 63));
      Atomics.store(i32, 0, w + 1); Atomics.notify(i32, 0);
    };
    if (!env.SW_INPUT) return;
    let done = 0;
    setInterval(() => {
      let all; try { all = fs.readFileSync(env.SW_INPUT, 'utf8'); } catch { return; }
      const lines = all.split('\n'); const whole = all.endsWith('\n') ? lines.length - 1 : lines.length - 1;
      for (; done < whole; done++) {
        const w = lines[done].trim().split(/\s+/);
        if (w[0] === 'tap') { push(1, 0, +w[1], +w[2]); push(1, 1, +w[1], +w[2]); }
        else if (w[0] === 'touch') push(1, { down: 0, up: 1, move: 2 }[w[1]] ?? 2, +w[2], +w[3]);
        else if (w[0] === 'key' && (w[1] === 'down' || w[1] === 'up')) push(2, w[1] === 'up' ? 1 : 0, 0, 0, +w[2]);
        else if (w[0] === 'key') { push(2, 0, 0, 0, +w[1]); push(2, 1, 0, 0, +w[1]); }
        else if (w[0] === 'text') push(3, 0, 0, 0, 0, lines[done].trim().slice(5));
      }
    }, 100).unref();
  };
  const startProcess = (data) => {
    const all = { t0: performance.timeOrigin, exitFlag, dir, rooted, imageDir, folder, steamApp: image?.settings.steamApp ?? 0, saves, store, kernel, programs, tid: 0, wide, late: { SW_LATE_EXE: process.env.SW_LATE_EXE, SW_LATE_OUT: process.env.SW_LATE_OUT }, ...state?.workerData, ...data };
    const w = data.pid === 1 && data.mode === 'start' ? early : new Worker(new URL(import.meta.url), { workerData: all, resourceLimits: { stackSizeMb: STACK_MB } });
    if (w === early) early.postMessage(all);
    w.on('error', (e) => { console.error(e); process.exit(121); });
    w.on('message', async (m) => {
      if (m.androidInput !== undefined) startAndroidInput(m.androidInput);
      if (m.fork) startProcess({ module: m.fork.module, memory: m.fork.memory, pid: m.fork.pid, mode: 'fork', tids: new Int32Array(new SharedArrayBuffer(4)).fill(1), args: [], env });
      if (m.exec) {
        const mod = await moduleOf(m.exec.program);
        startProcess({ module: mod, memory: new WebAssembly.Memory({ initial: 1024, maximum: 65536, shared: true }), pid: m.exec.pid, mode: 'exec',
          tids: new Int32Array(new SharedArrayBuffer(4)).fill(1), args: m.exec.args, env: { ...env, ...m.exec.settings } });
        w.terminate();
      }
    });
  };
  startProcess({ module, memory, tids, args, env, pid: 1, mode: 'start' });
} else {
  const data = workerData.early ? await new Promise((go) => parentPort.once('message', go)) : workerData;
  if (data.late?.SW_LATE_EXE) Object.assign(process.env, data.late);
  const { exitFlag, module, memory, dir, rooted = null, imageDir, folder, steamApp = 0, tids, tid, args, env, saves, store, t0, kernel, programs, pid = 1, mode = 'start', state = null, wide = false } = data;
  // an address from the app: wasm32's come as i32s (past 2 GiB negative), a wasm64 build's as i64s (BigInts); a number either way
  const U = wide ? (x) => Number(x) : (x) => Number(x) >>> 0;
  const A = wide ? (x) => x : (x) => x >>> 0;   // an address the runtime gives (a ring, a block): a number by now, past 4 GiB in wasm64
  const W = wide ? 8 : 4;   // the bytes of a pointer or a size in the app's memory (WASI's iovecs, argv, the sizes it returns)
  const getP = (a) => (wide ? Number(dv().getBigUint64(a, true)) : dv().getUint32(a, true));
  const setP = (a, v) => (wide ? dv().setBigUint64(a, BigInt(v), true) : dv().setUint32(a, v, true));
  // the app's state file (SW_STATE): its side of this thread (web/state-node.mjs), loaded only then
  const ws = state ? (await import('./state-node.mjs')).workerState({ memory, log: (s) => writeOut(2, `pisco: ${s}\n`) }) : null;
  // a game that asks Steam: the question to the client on this computer (web/steam-node.mjs), loaded only for one
  const askSteam = steamApp ? (await import('./steam-node.mjs')).askSteam : null;
  // an app image: its drive, read from the layers (the main thread has checked their digests)
  const drive = imageDir ? (await openImageDir(imageDir, { verify: false, wasm: false })).drive : null;
  const nowUs = appClock(t0), clock = () => nowUs() / 1000; // one monotonic clock for every thread
  const kinds = ['trap', 'instruction not lifted', 'import not implemented', 'indirect call to unknown code', 'image does not fit', 'fatal'];
  const u8 = () => new Uint8Array(memory.buffer);
  const dv = () => new DataView(memory.buffer);
  const text = (p, n) => Buffer.from(memory.buffer, U(p), U(n)).toString();
  const exit = (code) => { exitFlag[1] = code; Atomics.store(exitFlag, 0, 1); Atomics.notify(exitFlag, 0); Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0); };
  const argv = ['app.wasm', ...args], envv = Object.entries(env).map(([k, v]) => `${k}=${v}`);
  const strings = (list, ptrs, buf) => { let p = buf; list.forEach((s, i) => { setP(ptrs + W * i, p); const b = Buffer.from(s + '\0'); u8().set(b, p); p += b.length; }); return 0; };
  const sizes = (list, a, b) => { setP(a, list.length); setP(b, list.reduce((n, s) => n + Buffer.byteLength(s) + 1, 0)); return 0; };
  const sleeper = new Int32Array(new SharedArrayBuffer(4));
  const REST = 15, rest = process.env.SW_GPU === 'native' ? (await import('./gpu/addon.mjs')).addon().rest : null;   // (microseconds)
  const wasi = {
    args_get: (p, b) => strings(argv, p, b), args_sizes_get: (a, b) => sizes(argv, a, b),
    environ_get: (p, b) => strings(envv, p, b), environ_sizes_get: (a, b) => sizes(envv, a, b),
    fd_write: (fd, iovs, n, written) => {
      let total = 0;
      for (let i = 0; i < n; i++) { const p = getP(iovs + 2 * W * i), len = getP(iovs + 2 * W * i + W);
        if (fd === 1 || fd === 2) writeOut(fd, new Uint8Array(memory.buffer, p, len).slice()); total += len; }
      setP(written, total); return fd === 1 || fd === 2 ? 0 : 8;
    },
    fd_read: (fd, iovs, n, read) => {
      if (fd !== 0) return 8;
      let total = 0;
      for (let i = 0; i < n; i++) { const p = getP(iovs + 2 * W * i), len = getP(iovs + 2 * W * i + W);
        const tmp = Buffer.alloc(len); let k = 0; try { k = fs.readSync(0, tmp, 0, len, null); } catch { k = 0; }
        u8().set(tmp.subarray(0, k), p); total += k; if (k < len) break; }
      setP(read, total); return 0;
    },
    fd_close: () => 0, fd_seek: () => 70, fd_sync: () => 0,
    fd_fdstat_get: (fd, p) => { if (fd > 2) return 8; u8().fill(0, p, p + 24); dv().setUint8(p, 2); return 0; },
    fd_fdstat_set_flags: () => 0, fd_filestat_get: () => 8,
    fd_prestat_get: () => 8, fd_prestat_dir_name: () => 8, path_open: () => 44, path_filestat_get: () => 44,
    proc_exit: (code) => exit(code),
    clock_time_get: (id, prec, out) => { const ns = id === 0 ? BigInt(Date.now()) * 1000000n : BigInt(Math.round(clock() * 1e6)); dv().setBigUint64(out, ns, true); return 0; },
    clock_res_get: (id, out) => { dv().setBigUint64(out, 1000n, true); return 0; },
    // (filled outside the shared memory and copied in: Node 24.23 refuses a view of a SharedArrayBuffer; 64 KiB a call at most)
    random_get: (p, n) => { for (let k = 0; k < n; k += 65536) { const t = new Uint8Array(Math.min(65536, n - k)); crypto.getRandomValues(t); u8().set(t, p + k); } return 0; },
    // (threads of an app wait for each other in loops of yields. In the native host a yield is a short rest of the core
    // (crates/native-gpu/src/rest.rs): a laptop's processor and GPU share their power, and those loops took it from the GPU)
    sched_yield: rest ? () => { rest(REST); return 0; } : () => 0,
    poll_oneoff: (subs, events, n, nevents) => {
      // only clock subscriptions (nanosleep): block this worker
      let ns = 0n;
      for (let i = 0; i < n; i++) { const base = subs + 48 * i; if (dv().getUint8(base + 8) === 0) { const t = dv().getBigUint64(base + 24, true); if (t > ns) ns = t; } }
      Atomics.wait(sleeper, 0, 0, Number(ns) / 1e6);
      setP(nevents, 0); return 0;
    },
  };
  // (an app's memory past 2 GiB: its addresses come as negative i32s; as unsigned, each argument that is a number;
  // a wasm64 build's pointers and sizes come as BigInts: numbers too)
  for (const [k, f] of Object.entries(wasi)) wasi[k] = wide ? (...a) => f(...a.map((x) => (typeof x === 'bigint' ? Number(x) : x))) : (...a) => f(...a.map((x) => (typeof x === 'number' ? x >>> 0 : x)));
  // a path in the app's folder, matched without regard to case as Windows does: the real path or null
  const resolve = (name) => {
    let p = dir;
    if (rooted) { const w = rootedName(name, rooted); if (w?.path === undefined) return null; p = rooted.root; name = w.path; }
    else name = name.replace(/^c:(\/|$)/i, '');   // (SW_ROOT: a Linux app's root is the folder)
    for (const part of name.split(/[\\/]/).filter(Boolean)) {
      let list; try { list = fs.readdirSync(p); } catch { return null; }
      const real = list.find((f) => f.toLowerCase() === part.toLowerCase()); if (!real) return null;
      p = path.join(p, real);
    }
    return p;
  };
  // a folder of the drive above the app's root (C:\): what it holds, or null
  const above = (name) => { const w = rooted && rootedName(name, rooted); return w?.holds ? [w.holds, ...(w.top && resolve('c:/windows') ? ['WINDOWS'] : [])] : null; };
  const fds = new Map(); let wav = null;
  // a stored file's name (its mount, then its path: "pls/...", "game/...") -> where it is kept in SW_SAVES
  const savedPath = (name) => { const [mount, ...rest] = name.split('/'); return path.join(saves, ...(mount === 'pls' ? [] : [`@${mount}`]), ...rest); };
  const open = (name) => {
    if (!fds.has(name)) { const real = resolve(name); let fd = -1; try { if (real) fd = fs.openSync(real, 'r'); } catch {} fds.set(name, fd); }
    return fds.get(name);
  };
  // the app's files from its image's drive: the names it asks for are in its folder, or "c:/..." on the drive
  const imageFiles = drive && {
    read_file: (name, nlen, off, len, dst) => { const b = drive.read(driveName(text(name, nlen), folder), Number(off), Number(len)); if (!b) return 0; u8().set(b, Number(dst)); return b.length; },
    stat: (name, nlen) => BigInt(drive.stat(driveName(text(name, nlen), folder))),
    mtime: (name, nlen) => BigInt(drive.mtime(driveName(text(name, nlen), folder))),
    list: (name, nlen, buf, cap) => { const l = drive.list(driveName(text(name, nlen), folder)); if (l === null) return 0; const b = Buffer.from(l); if (buf && A(cap) >= b.length) u8().set(b, A(buf)); return b.length; },
    link: (name, nlen, buf, cap) => { const t = drive.link(driveName(text(name, nlen), folder)); if (t === null) return -1; const b = Buffer.from(t); if (b.length > cap) return -1; u8().set(b, A(buf)); return b.length; },
    exec: (name, nlen) => drive.exec(driveName(text(name, nlen), folder)),
  };
  // SW_KEYS=<json>: [[ms, code, keyCode, down], ...] times in milliseconds on the virtual clock (SW_CLOCK)
  // (the same list tools/run-chrome.mjs sends the page). Applied to the input block just after each flip, for the next frame.
  const keyScript = env.SW_KEYS ? JSON.parse(env.SW_KEYS) : [];
  let inputBlock = 0, held = new Map(), dumpRaw = null, shotAt = 0;
  // SW_KEYS into the event ring as DirectInput scan codes (web/browser/input.js), the ones due by ms
  let win32Ring = 0, keysSent = 0, keysTo = null; const { eventRing } = keyScript.length ? await import('./browser/input.js') : {};
  const win32Keys = (ms) => {
    if (!win32Ring || !eventRing) return;
    keysTo ??= eventRing(memory, win32Ring);
    for (; keysSent < keyScript.length && keyScript[keysSent][0] <= ms; keysSent++) keysTo.key(keyScript[keysSent][1], !!keyScript[keysSent][3]);
  };
  const applyKeys = (ms) => {
    win32Keys(ms);   // a console app has both: its keyboard is the ring's (rt/gdk/gameinput.c), the block's keys are libScePad's
    if (!inputBlock) return;
    held.clear();
    for (const ev of keyScript) {
      const t = ev[0], code = ev[1], vk = ev[2], down = ev[3];
      if (t <= ms) {
        if (down) held.set(code, vk & 0xFF); else held.delete(code);
      }
    }
    const view = new DataView(memory.buffer, inputBlock, 128);
    const list = [...held.values()].slice(0, 16);
    view.setUint32(4, list.length, true);
    for (let i = 0; i < 16; i++) view.setUint32(8 + i * 4, i < list.length ? list[i] : 0, true);
    view.setUint32(0, view.getUint32(0, true) + 2, true);   // even: whole (odd is a write going on, rt/pad.c)
  };

  const systemDlls = new Map();
  // Code the program made as it ran (a LATE=1 build, rt/core.c): what is in memory at `t` now is translated and loaded
  // into this instance. The translation is of this run's memory and is deleted as soon as it is loaded
  const lates = [], slots = new Map();
  Error.stackTraceLimit = 200;
  // SW_ENTROPY=<hex>,<length hex>: how random that memory is, and nothing of what is in it
  const entropy = () => { const [at, n] = process.env.SW_ENTROPY.split(',').map((x) => parseInt(x, 16)), c = new Uint32Array(256), m = new Uint8Array(memory.buffer, at, n);
    for (let i = 0; i < n; i++) c[m[i]]++; return -c.reduce((h, v) => (v ? h + (v / n) * Math.log2(v / n) : h), 0); };
  // a PE of one section that is what the guest's memory holds at [base, base+size) now, entry at t: what the lifter reads
  const snapshot = (base, size, t) => {
    const raw = size - 0x1000, f = Buffer.alloc(0x400 + raw), w = (o, v) => f.writeUInt32LE(v >>> 0, o), h = (o, v) => f.writeUInt16LE(v, o), pe = 0x80, o = pe + 24;
    h(0, 0x5a4d); w(0x3c, pe); w(pe, 0x4550); h(pe + 4, 0x14c); h(pe + 6, 1); h(pe + 20, 0xe0); h(pe + 22, 0x103);
    h(o, 0x10b); w(o + 16, t - base); w(o + 28, base); w(o + 32, 0x1000); w(o + 36, 0x200); h(o + 40, 6); h(o + 48, 6); w(o + 56, size); w(o + 60, 0x400); h(o + 68, 3); w(o + 92, 16);
    const s = o + 0xe0; f.write('.late', s); w(s + 8, raw); w(s + 12, 0x1000); w(s + 16, raw); w(s + 20, 0x400); w(s + 36, 0xe0000020);
    f.set(new Uint8Array(memory.buffer, base + 0x1000, raw), 0x400);
    return f;
  };
  const lateLift = (t, base, size) => {
    t >>>= 0; base >>>= 0; size >>>= 0;
    const name = `f_${t.toString(16)}`, tbl = instance.exports.__indirect_function_table;
    const add = (f) => { const k = tbl.grow(1); tbl.set(k, f); slots.set(t, k); return k; };
    if (slots.has(t)) return slots.get(t);
    const had = lates.find((l) => l[name]); if (had) return add(had[name]);
    if (lates.length === 64 || t < base + 0x1000 || base + size > memory.buffer.byteLength) return 0;
    if (process.env.SW_ENTROPY) console.error(`pisco: at the miss of 0x${t.toString(16)}: entropy ${entropy().toFixed(2)} in ${process.env.SW_ENTROPY}`);
    // in RAM alone (/dev/shm), and gone once loaded: what is translated may be what a program only has decrypted in memory
    const tmp = fs.mkdtempSync('/dev/shm/pisco-late-');
    try {
      const snap = path.join(tmp, 'late.exe'), mod = path.join(tmp, 'late.wasm'), t0 = performance.now();
      fs.writeFileSync(snap, snapshot(base, size, t));
      const area = Number(instance.exports.rt_late_area.value) + (lates.length << 18), tb = tbl.grow(8192);
      execFileSync(fileURLToPath(new URL('../tools/late-lift.sh', import.meta.url)), [process.env.SW_LATE_OUT, snap, t.toString(16), String(area), mod, String(tb)], { stdio: ['ignore', 'inherit', 'inherit'], env: { ...process.env, TMPDIR: tmp } });
      const late = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(mod)), { env: { ...instance.exports, memory } });
      lates.push(late.exports);
      writeOut(2, `pisco: translated the code at 0x${t.toString(16)} at run time (${Math.round(performance.now() - t0)} ms)\n`);
      return add(late.exports[name]);
    } catch (e) { writeOut(2, `pisco: no translation of 0x${t.toString(16)}: ${String(e.message).split('\n')[0]}\n`); return 0; } finally { fs.rmSync(tmp, { recursive: true, force: true }); }
  };
  const host = {
    late_lift: lateLift,
    fault: (kind, a) => { console.error(`pisco: ${kinds[kind]}${kind === 5 ? '' : ` at 0x${BigInt.asUintN(64, a).toString(16)}`}`); exit(120); },
    now_us: nowUs,
    read_file: (name, nlen, off, len, dst) => {
      // (SW_DLLS: a DLL lifted with the app that a PC has in its system folder, as Visual C++'s libraries, and the app's own has not)
      let fd = open(text(name, nlen)); const dll = fd < 0 && process.env.SW_DLLS ? /^(?:c:[\\/]windows[\\/]system32[\\/])?([^\\/]+\.dll)$/i.exec(text(name, nlen))?.[1].toLowerCase() : null;
      if (dll) { try { systemDlls.has(dll) || systemDlls.set(dll, fs.openSync(path.join(process.env.SW_DLLS, dll), 'r')); fd = systemDlls.get(dll); } catch {} }
      if (fd < 0) { if (process.env.SW_DEBUG_READ) console.error(`read_file ${text(name, nlen)}: not found`); return 0; }
      const got = fs.readSync(fd, new Uint8Array(memory.buffer, Number(dst), Number(len)), 0, Number(len), Number(off));
      if (got < Number(len) && process.env.SW_DEBUG_READ) console.error(`read_file ${text(name, nlen)} off ${off} len ${len} dst ${dst} -> ${got}`);
      return got;
    },
    stat: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return above(text(name, nlen)) ? -2n : -1n; try { const st = fs.statSync(real); return st.isDirectory() ? -2n : BigInt(st.size); } catch { return -1n; } },
    // a file's time, seconds since 1970 (a folder's: 0, none)
    mtime: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return -1n; try { const st = fs.statSync(real); return st.isDirectory() ? 0n : BigInt(Math.max(0, Math.floor(st.mtimeMs / 1000))); } catch { return -1n; } },
    // a folder of this machine's: its links and executable bits as they are here
    link: (name, nlen, buf, cap) => { const real = resolve(text(name, nlen)); if (!real) return -1; try { if (!fs.lstatSync(real).isSymbolicLink()) return -1; const b = Buffer.from(fs.readlinkSync(real)); if (b.length > cap) return -1; u8().set(b, A(buf)); return b.length; } catch { return -1; } },
    exec: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return -1; try { const st = fs.statSync(real); return st.isDirectory() ? -1 : (st.mode & 0o100 ? 1 : 0); } catch { return -1; } },
    list: (name, nlen, buf, cap) => {
      const real = resolve(text(name, nlen)), top = real ? null : above(text(name, nlen)); if (!real && !top) return 0;
      let out = ''; if (top) out = top.map((n) => `${n}/\n`).join(''); else try { for (const e of fs.readdirSync(real, { withFileTypes: true })) out += e.name + (e.isDirectory() ? '/' : '') + '\n'; } catch { return 0; }
      const b = Buffer.from(out); if (buf && A(cap) >= b.length) u8().set(b, A(buf)); return b.length;
    },
    log: (p, n) => { writeOut(2, `pisco: ${text(p, n)}\n`); },
    gpu_open: (ring) => { GPU_OPEN.postMessage(A(ring)); },
    audio_open: (ring) => { if (env.SW_WINDOW) GPU_OPEN.postMessage({ sound: A(ring) }); }, // no output without a window: the mixer's ring turns on its own
    // SW_AUDIO_WAV=<file> everything mixed, as a 48 kHz stereo 32-bit float WAV. The mixer runs on a thread of its
    // own, and with a virtual clock on the thread that moved it, one at a time (mixer_lock), and
    // each thread has this function of its own: so each adds where the file ends, never at a place it counted itself
    // (ezEngine's threads wrote over each other's seconds, and the file held silence)
    audio_dump: (p, n) => {
      p >>>= 0; n >>>= 0;   // (addresses past 2 GB arrive negative)
      if (!wav) wav = { fd: fs.openSync(env.SW_AUDIO_WAV, 'r+') };
      const at = Math.max(44, fs.fstatSync(wav.fd).size), bytes = at - 44 + 8 * n;
      fs.writeSync(wav.fd, new Uint8Array(memory.buffer, p, 8 * n), 0, 8 * n, at);
      const size = Buffer.alloc(4); size.writeUInt32LE(36 + bytes); fs.writeSync(wav.fd, size, 0, 4, 4); size.writeUInt32LE(bytes); fs.writeSync(wav.fd, size, 0, 4, 40);
    },
    // (a kept file of SW_SAVES stays in its folder: `file`, read as the app reads it, and opened for each read, since a
    // file held open could not be replaced on Windows; SW_STATE's are handed over as bytes: `data`)
    store_info: (i, name, cap) => { const f = store[i]; if (!f) return -1n; const b = Buffer.from(f.name + '\0'); if (b.length <= cap) u8().set(b, A(name)); return BigInt(f.data ? f.data.length : f.size); },
    // A file that is gone from the folder meanwhile, or shorter, reads as far as it goes.
    store_read: (i, dst) => { const f = store[i]; let b = f.data; if (!b) { try { b = fs.readFileSync(f.file).subarray(0, f.size); } catch { return; } } u8().set(b, A(dst)); },
    store_read_at: (i, off, len, dst) => {
      const f = store[i], at = Number(off);
      if (f.data) { const b = f.data.subarray(at, at + len); u8().set(b, A(dst)); return b.length; }
      const b = Buffer.alloc(len); let n = 0, fd;
      try { fd = fs.openSync(f.file, 'r'); } catch { return 0; }
      try { for (let got; n < len && (got = fs.readSync(fd, b, n, len - n, at + n)) > 0;) n += got; } finally { fs.closeSync(fd); }
      u8().set(b.subarray(0, n), A(dst)); return n;
    },
    store_time: (i) => BigInt(Math.floor(store[i]?.time || 0)),   // (SW_SAVES: the file's own time in the folder; SW_STATE: not known)
    // (written beside the file and renamed over it: a run that is stopped while it saves leaves the file of before, whole.
    // Beside it with the thread's number: two threads may save the same file)
    store_save: (name, len, data, n) => { if (!saves) return; const p = savedPath(text(name, len)); fs.mkdirSync(path.dirname(p), { recursive: true }); const part = `${p}.${threadId}.pisco-part`; fs.writeFileSync(part, new Uint8Array(memory.buffer, U(data), A(n))); renameOver(part, p); },
    store_remove: (name, len) => { if (saves) fs.rmSync(savedPath(text(name, len)), { force: true }); },
    frame_dump: (pixels, width, height, frame) => {
      // SW_SHOT=<file.png>: the last frame presented, as a PNG (written at most every half second)
      if (env.SW_SHOT && (!shotAt || performance.now() - shotAt > 500)) { shotAt = performance.now(); writePng(env.SW_SHOT, new Uint8Array(memory.buffer, U(pixels), Number(width) * Number(height) * 4).slice(), Number(width), Number(height)); }
      if (!dumpRaw && env.SW_DUMP_RAW) dumpRaw = fs.openSync(env.SW_DUMP_RAW, 'w');
      if (dumpRaw) {
        const n = Number(width) * Number(height) * 4;
        fs.writeSync(dumpRaw, new Uint8Array(memory.buffer, U(pixels), n), 0, n);
      }
      // SW_CLOCK=<us/frame>: the time of this flip, for the keys the next frame will see
      const step = +(env.SW_CLOCK || 0);
      if (step) applyKeys(Number(frame) * step / 1000);
    },
    input_open: (block) => { inputBlock = A(block); applyKeys(0); }, // SW_KEYS writes here; otherwise readings stay empty
    // a Windows desktop app's ring of events (rt/input.c; its sessions come from SW_SESSION); a DOS game reads only this, so SW_KEYS goes here too
    win32_input_open: (ring) => { win32Ring = A(ring); if (env.SW_WINDOW) GPU_OPEN.postMessage({ events: win32Ring }); },
    android_input_open: (ring) => parentPort.postMessage({ androidInput: ring >>> 0 }),   // rt/react-native/host.c: SW_INPUT's events go there
    // the image's Steam app, when the Steam client on this computer accepts it (web/steam-node.mjs); 0: no, or no image
    steam_app: () => {
      if (!askSteam) { writeOut(2, 'pisco: Steam: not asked: no image, or its recipe names no app\n'); return 0; }
      const { accepted, why } = askSteam(steamApp); writeOut(2, `pisco: Steam: app ${steamApp}: ${accepted ? 'accepted' : `no: ${why}`}\n`);
      return accepted ? steamApp : 0;
    },
    exit: (code) => exit(code),
    ...imageFiles,
    ...ws?.host,
  };
  // a wasm64 build: its pointers come as BigInts, numbers here (fault's address is the guest's, 64 bits)
  if (wide) for (const [k, f] of Object.entries(host)) if (k !== 'fault') host[k] = (...a) => f(...a.map((x) => (typeof x === 'bigint' ? Number(x) : x)));
  if (kernel) Object.assign(host, processImports(kernel, { pid, memory: () => memory, module, ask: (m) => parentPort.postMessage(m), end: () => process.exit(0),
    // where a program's module is: an app image's (its config), or beside the program in SW_ROOT
    program: (name) => {
      const p = name.replace(/^c:\//i, '');
      if (programs) return programs['/' + p] ? { blob: programs['/' + p] } : null;
      const f = path.join(dir, p + '.wasm'); return fs.existsSync(f) ? { file: f } : null;
    } }), pid === 1 ? { exit: host.exit } : {});
  const spawn = (arg) => {
    const t = Atomics.add(tids, 0, 1);
    new Worker(new URL(import.meta.url), { workerData: { t0, exitFlag, module, memory, dir, rooted, imageDir, folder, steamApp, tids, tid: t, args, env, saves, store, state, wide, start: arg }, resourceLimits: { stackSizeMb: STACK_MB } })
      .on('error', (e) => { console.error(e); exit(122); });
    return t;
  };
  const instance = new WebAssembly.Instance(module, { env: { memory }, wasi_snapshot_preview1: wasi, wasi: { 'thread-spawn': spawn }, host });
  try {
    if (tid === 0 && mode === 'fork') { instance.exports.rt_fork_resume(); exit(0); }
    else if (tid === 0) { instance.exports._start(); exit(0); }
    else { instance.exports.wasi_thread_start(tid, data.start); GPU_OPEN.close(); ws?.close(); }   // (an open channel keeps the ended thread's worker, some 10 to 40 MB)
  } catch (e) {
    writeOut(2, String(e.stack || e) + "\n");
    if (process.env.SW_ENTROPY) writeOut(2, `pisco: at the stop: entropy ${entropy().toFixed(2)} in ${process.env.SW_ENTROPY}\n`);   // (synchronously: a worker's console is flushed by the main thread, maybe too late)
    const at = instance.exports.rt_last_pc; // lifted with --trace-pc: the guest block last entered
    if (at) { const pc = new Uint32Array(memory.buffer, Number(at.value), 1)[0]; writeOut(2, `pisco: the last guest block entered: 0x${pc.toString(16)}\n`); }
    const ring = instance.exports.rt_pc_ring; // and the 24 before it
    if (at && ring) { const r = new Uint32Array(memory.buffer, Number(ring.value), 257), n = r[256]; writeOut(2, `pisco: blocks before: ${Array.from({ length: 24 }, (_, k) => r[(n - 24 + k) & 255].toString(16)).join(' ')}\n`); }
    exit(123);
  }
}
