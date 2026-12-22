// SPDX-License-Identifier: GPL-2.0-or-later
// Runs a lifted app under Node: node run-node.mjs app.wasm <the app's .exe> [app arguments...]
//                              or node run-node.mjs <image> [app arguments...] (an app image: web/image.mjs, docs/images.md;
//                              its file layers are the app's C: drive, its config says which exe, its registry, ...)
// Environment: SW_* variables reach the runtime (SW_TRACE, SW_STRICT, SW_CLOCK, ...); SW_SAVES, SW_SESSION and SW_AUDIO_WAV
// are the host's too. SW_DUMP_RAW=<file> writes each presented frame as packed RGBA (ffmpeg: -f rawvideo -pix_fmt rgba);
// SW_KEYS=<json> is a scripted keyboard ([[ms, code, keyCode, down], ...], times on the virtual clock, as tools/run-chrome.mjs);
// SW_MAX_FRAMES is the runtime's (videoout). SW_STATE=<file> and SW_9P=<folder>: the app's state file, an AgentFS database
// (web/state-node.mjs, imported only then: an app's saves in it, a machine's snapshots, a 9P share). SW_ROOT=<folder> (a Linux app): the folder is the root of its file system and every program
// in it has its module beside it (bin/bash -> bin/bash.wasm), for execve; with SW_EXE=<path of the first program>.
// The main thread only supervises: the app's threads (its main thread too) run in workers, so an exit
// from any of them ends the process even while others are blocked.
import fs from 'node:fs'; import zlib from 'node:zlib';
import path from 'node:path';
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
import module from 'node:module';
import { startVideo, startAudio } from './video-node.mjs';
import { captureFolder, fileSink } from './gpu/capture-node.mjs';
import { zoneRule } from './zone.mjs';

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
const GPU_OPEN = new BroadcastChannel('pisco-gpu'); // an app thread opened the GPU ring: the supervisor runs the null back end
const STACK_MB = +(process.env.PISCO_STACK_MB || 64); // wasm frames of recursive guest code live on the worker's native stack
// Node's compile cache (in the system's temporary folder) for the host's modules, here and in the workers: about 4 ms
module.enableCompileCache?.();
// The first process's worker starts first, and is given its data when the main thread has it: a worker takes about
// 33 ms to start, which then overlaps the main thread's imports and compile (docs/speed.md, change 10; docs/folded.md#daisy-speed-196).
const early = isMainThread ? new Worker(new URL(import.meta.url), { workerData: { early: true }, resourceLimits: { stackSizeMb: STACK_MB } }) : null;
// (imported after that start, in both threads)
const [{ sessionEnv, sessionSteps }, { isImageDir, openImageDir, driveName, blobPath }, { createKernel, processImports }, { loadSide }] =
  await Promise.all([import('./session.mjs'), import('./image.mjs'), import('./kernel.mjs'), import('./side.mjs')]);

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
  let image = null, module, args, dir = null, mem = null;
  if (await isImageDir(first)) {
    image = await openImageDir(first);
    mem = checkMemory(image.config, memoryImport(image.wasm)); module = await WebAssembly.compile(image.wasm); image.wasm = null;
    args = rest.length ? rest : image.settings.args;   // (arguments given replace the image's, as a container's command does)
  } else {
    const [exePath, ...more] = rest; args = more;
    const bytes = fs.readFileSync(first); mem = memoryImport(bytes); module = await WebAssembly.compile(bytes);
    dir = process.env.SW_ROOT ? path.resolve(process.env.SW_ROOT) : path.dirname(path.resolve(exePath)); // the app's folder: its exe and the DLLs it ships
  }
  // a Linux app: its processes (web/kernel.mjs), each in a worker of its own
  const kernel = WebAssembly.Module.exports(module).some((e) => e.name === 'rt_fork_resume') ? createKernel() : null;
  const programs = image?.config.programs || null;   // an app image's other programs: path -> module blob
  const side = image?.config.side || null;           // a machine's programs in modules of their own: name -> blob
  // a wasm64 build's memory is 64-bit, of the module's maximum (docs/memory.md); every other app's is wasm32's 4 GiB
  const memory = appMemory(mem), wide = !!mem?.memory64;
  const tids = new Int32Array(new SharedArrayBuffer(4)); tids[0] = 1;
  // SW_SAVES=<folder>: what the app keeps between runs (rt/vfs.c) lives there: its persistent storage (S:\) at the
  // top, a Windows desktop app's writes in its own folder (the top layer over it) in <folder>/@game, and what it
  // writes under its user's folders (C:\Users\player, C:\Documents and Settings\player) in <folder>/@c
  const saves = process.env.SW_SAVES ? path.resolve(process.env.SW_SAVES) : null, store = [];
  const walk = (d, rel, mount) => { let es = []; try { es = fs.readdirSync(d, { withFileTypes: true }); } catch {} for (const e of es) {
    const p = path.join(d, e.name), r = rel ? `${rel}/${e.name}` : e.name;
    if (e.isDirectory() && !rel && e.name.startsWith('@')) walk(p, '', e.name.slice(1)); else if (e.isDirectory()) walk(p, r, mount); else if (!e.name.endsWith('.pisco-part')) { const st = fs.statSync(p); store.push({ name: `${mount}/${r}`, file: p, size: st.size, time: st.mtimeMs }); } } };
  if (saves) walk(saves, '', 'pls');
  // the null GPU back end's account of the explicit records (Direct3D 9): a run in which any was inconsistent fails
  let gpu = null, state = null; const say = (s) => fs.writeSync(2, `pisco: ${s}\n`);
  // SW_GPU_CAPTURE=<folder under out/>: the GPU ring's records of some frames and the bytes they read (web/gpu/capture.js)
  let capDir = null, cap = null;
  if (process.env.SW_GPU_CAPTURE) { try { capDir = captureFolder(process.env.SW_GPU_CAPTURE); } catch (e) { say(e.message); process.exit(2); } }
  // an exit from any of the app's threads: a flag in shared memory ([0] set, [1] the code) that this thread waits on.
  // (Not a BroadcastChannel: with one open in a blocked worker, Node took about 50 ms more to end the process.)
  const exitFlag = new Int32Array(new SharedArrayBuffer(8));
  Atomics.waitAsync(exitFlag, 0, 0).value.then(async () => { cap?.end(); const s = gpu?.summary(); if (s) say(s); const t = gpu?.sent?.(); if (t) say(t); const ql = gpu?.queriesLine?.(); if (ql) say(ql); const pl = gpu?.pipelinesLine?.(); if (pl) say(pl); const code = exitFlag[1] || (gpu?.errors ? 119 : 0); if (state) state.end(code); else (await import('./leave.mjs')).leave(code); });
  // SW_SESSION=<session.json>: the runtime's session player gets its steps (rt/windows-x86/input.c)
  const env = Object.fromEntries(Object.entries(process.env).filter(([k]) => k.startsWith('SW_')));
  // the image's settings for the runtime (its registry values: SW_REGISTRY), with the environment's after them
  if (image) for (const [k, v] of Object.entries(image.settings.env)) env[k] = k === 'SW_REGISTRY' && env[k] ? `${v}\n${env[k]}` : env[k] ?? v;
  // what the app may be given (docs/spec/image.md#the-config, permissions): a network only to an app that asks for one
  if (image && env.SW_NET && env.SW_NET !== '0' && !image.config.permissions?.network) {
    console.error(`pisco: ${image.config.name} does not ask for a network ([permissions] network in its recipe): SW_NET not given`); process.exit(2);
  }
  // a machine with a network starts its clock at today's date (a certificate, a service, checks it), not 2005's
  if (env.SW_NET && env.SW_NET !== '0' && env.SW_DATE === undefined) env.SW_DATE = String(Math.floor(Date.now() / 1000));
  const imageDir = image ? path.resolve(first) : null, folder = image ? image.settings.folder : null;
  if (process.env.SW_SESSION) { const s = JSON.parse(fs.readFileSync(process.env.SW_SESSION, 'utf8')); env.SW_SESSION_STEPS = sessionSteps(s); for (const [k, v] of Object.entries(sessionEnv(s))) if (!(k in env)) env[k] = v; }
  // the zone of this computer, for an app on the host's clock (docs/spec/platforms/windows.md, Local time)
  if (env.SW_TZ === undefined && !env.SW_CLOCK) { const zone = zoneRule(); if (zone) env.SW_TZ = zone; }
  GPU_OPEN.onmessage = async (e) => {
    const { startNull } = await import('./gpu/null.js');
    if (capDir && !cap) {
      const { startCapture } = await import('./gpu/capture.js');
      cap = startCapture({ memory, wide, from: +(process.env.SW_GPU_CAPTURE_FROM || 0), frames: +(process.env.SW_GPU_CAPTURE_FRAMES || 1), shot: process.env.SW_GPU_CAPTURE_AT || null, sink: fileSink(capDir), log: say, host: 'node',
        onEnd: () => say(`gpu capture: written to ${path.relative(process.cwd(), capDir) || '.'} (node tools/gpu-replay.mjs ${path.relative(process.cwd(), capDir)})`) });
    }
    gpu = startNull(memory, e.data, { dir, log: say, wide, capture: cap });
  };
  const compiled = new Map();
  const moduleOf = (where) => {
    const key = where.file || where.blob;
    if (!compiled.has(key)) compiled.set(key, WebAssembly.compile(where.file ? fs.readFileSync(where.file) : fs.readFileSync(path.join(imageDir, blobPath(where.blob)))));
    return compiled.get(key);
  };
  // a machine's console (rt/microvm-x64/devices.c): standard input into its ring, a terminal's keys as they are typed
  // (raw; Ctrl-] ends the run), a pipe's bytes and then its end
  if (process.stdin.isTTY) env.SW_CONSOLE = 'tty';
  // SW_STATE, SW_9P: the app's state file (web/state-node.mjs, loaded only when asked for)
  if (process.env.SW_STATE || (env.SW_9P && env.SW_9P !== '0')) state = await (await import('./state-node.mjs')).startState({ env, say, image, module, memory, store, saves,
    app: image ? image.config.name : path.basename(rest[0] || first, path.extname(rest[0] || first)).toLowerCase() });
  const startConsole = (addr) => {
    state?.console(addr);
    const u32 = new Uint32Array(memory.buffer, addr, 4), i32 = new Int32Array(memory.buffer, addr, 4), data = new Uint8Array(memory.buffer, addr + 16, u32[2]);
    const put = (bytes) => { for (const b of bytes) { if (u32[0] - Atomics.load(u32, 1) >= u32[2]) break; data[u32[0] % u32[2]] = b; Atomics.store(u32, 0, u32[0] + 1); } Atomics.notify(i32, 0); net?.ring(); };
    if (process.stdin.isTTY) process.stdin.setRawMode(true);
    process.stdin.on('data', (b) => { if (process.stdin.isTTY && b.includes(0x1d)) { if (state?.interrupt()) return; process.stdin.setRawMode(false); process.exit(0); } put(b); });
    process.stdin.on('end', () => { Atomics.store(u32, 3, 1); Atomics.notify(i32, 0); net?.ring(); });
  };
  // the Android runtime's input (rt/android-x64/host.c): lines of SW_INPUT=<file> as it grows, each an event into
  // the process's ring (`tap X Y`, `touch down|move|up X Y`, `key CODE`, `key down|up CODE`, `text ...`)
  const startAndroidInput = (addr) => {
    const i32 = new Int32Array(memory.buffer, addr, 4), cap = i32[2];
    const push = (type, action, x, y, keycode, text) => {
      const w = Atomics.load(i32, 0); if (w - Atomics.load(i32, 1) >= cap) return;
      const at = addr + 16 + 96 * (w % cap), dv = new DataView(memory.buffer, at, 96);
      dv.setInt32(0, type, true); dv.setInt32(4, action, true); dv.setFloat32(8, x, true); dv.setFloat32(12, y, true); dv.setInt32(16, keycode, true); dv.setInt32(20, 0, true);
      const t = new Uint8Array(memory.buffer, at + 24, 64); t.fill(0); t.set(Buffer.from(text || '').subarray(0, 63));
      Atomics.store(i32, 0, w + 1); Atomics.notify(i32, 0); net?.ring();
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
  // a machine's network (SW_NET=1; rt/microvm-x64/net.c): its frames through web/net-node.mjs, on this thread
  // (imported only then, as web/lift.mjs below: each costs a start in both threads what Node's modules cost to load)
  let net = null, video = null, audio = null;
  const netModule = env.SW_NET && env.SW_NET !== '0' ? await import('./net-node.mjs') : null;
  const startNetwork = (ring) => { net = netModule.startNet(memory, ring, { log: env.SW_TRACE ? say : null, socks: env.SW_NET_SOCKS }); };
  const startProcess = (data) => {
    const all = { t0: performance.timeOrigin, exitFlag, dir, imageDir, folder, saves, store, kernel, programs, side, tid: 0, wide, ...state?.workerData, ...data };
    const w = data.pid === 1 && data.mode === 'start' ? early : new Worker(new URL(import.meta.url), { workerData: all, resourceLimits: { stackSizeMb: STACK_MB } });
    if (w === early) early.postMessage(all);
    w.on('error', (e) => { console.error(e); process.exit(121); });
    w.on('message', async (m) => {
      state?.message(m, w);
      if (m.console !== undefined) startConsole(m.console);
      if (m.androidInput !== undefined) startAndroidInput(m.androidInput);
      if (m.net !== undefined) startNetwork(m.net);
      if (m.frame) net?.send(m.frame);
      if (m.video) (video ??= startVideo(memory, { log: say }))(m.video);   // the Android runtime's decoders (web/video-node.mjs)
      if (m.audio) (audio ??= startAudio(memory, { log: say }))(m.audio);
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
  const { exitFlag, module, memory, dir, imageDir, folder, tids, tid, args, env, saves, store, t0, kernel, programs, side = null, pid = 1, mode = 'start', state = null, wide = false } = data;
  // an address from the app: wasm32's come as i32s (past 2 GiB negative), a wasm64 build's as i64s (BigInts); a number either way
  const U = wide ? (x) => Number(x) : (x) => Number(x) >>> 0;
  const A = wide ? (x) => x : (x) => x >>> 0;   // an address the runtime gives (a ring, a block): a number by now, past 4 GiB in wasm64
  const W = wide ? 8 : 4;   // the bytes of a pointer or a size in the app's memory (WASI's iovecs, argv, the sizes it returns)
  const getP = (a) => (wide ? Number(dv().getBigUint64(a, true)) : dv().getUint32(a, true));
  const setP = (a, v) => (wide ? dv().setBigUint64(a, BigInt(v), true) : dv().setUint32(a, v, true));
  // the app's state file (SW_STATE, SW_9P): its side of this thread (web/state-node.mjs), loaded only then
  const ws = state ? (await import('./state-node.mjs')).workerState({ memory, env, state, post: (m, t) => parentPort.postMessage(m, t), log: (s) => fs.writeSync(2, `pisco: ${s}\n`) }) : null;
  // an app image: its drive, read from the layers (the main thread has checked their digests)
  const drive = imageDir ? (await openImageDir(imageDir, { verify: false, wasm: false })).drive : null;
  const clock = () => performance.timeOrigin + performance.now() - t0; // one monotonic clock for every thread
  const kinds = ['trap', 'instruction not lifted', 'import not implemented', 'indirect call to unknown code', 'image does not fit', 'fatal'];
  const u8 = () => new Uint8Array(memory.buffer);
  const dv = () => new DataView(memory.buffer);
  const text = (p, n) => Buffer.from(memory.buffer, U(p), U(n)).toString();
  const exit = (code) => { exitFlag[1] = code; Atomics.store(exitFlag, 0, 1); Atomics.notify(exitFlag, 0); Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0); };
  const argv = ['app.wasm', ...args], envv = Object.entries(env).map(([k, v]) => `${k}=${v}`);
  const strings = (list, ptrs, buf) => { let p = buf; list.forEach((s, i) => { setP(ptrs + W * i, p); const b = Buffer.from(s + '\0'); u8().set(b, p); p += b.length; }); return 0; };
  const sizes = (list, a, b) => { setP(a, list.length); setP(b, list.reduce((n, s) => n + Buffer.byteLength(s) + 1, 0)); return 0; };
  const sleeper = new Int32Array(new SharedArrayBuffer(4));
  const wasi = {
    args_get: (p, b) => strings(argv, p, b), args_sizes_get: (a, b) => sizes(argv, a, b),
    environ_get: (p, b) => strings(envv, p, b), environ_sizes_get: (a, b) => sizes(envv, a, b),
    fd_write: (fd, iovs, n, written) => {
      let total = 0;
      for (let i = 0; i < n; i++) { const p = getP(iovs + 2 * W * i), len = getP(iovs + 2 * W * i + W);
        if (fd === 1 || fd === 2) { const b = new Uint8Array(memory.buffer, p, len).slice(); fs.writeSync(fd, b); if (fd === 1 && ws?.seen) ws.seen(b); } total += len; }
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
    sched_yield: () => 0,
    poll_oneoff: (subs, events, n, nevents) => {
      // only clock subscriptions (nanosleep): block this worker
      let ns = 0n;
      for (let i = 0; i < n; i++) { const base = subs + 48 * i; if (dv().getUint8(base + 8) === 0) { const t = dv().getBigUint64(base + 24, true); if (t > ns) ns = t; } }
      Atomics.wait(sleeper, 0, 0, Number(ns) / 1e6);
      setP(nevents, 0); return 0;
    },
  };
  // (a machine of more than 2 GiB: its addresses come as negative i32s; as unsigned, each argument that is a number;
  // a wasm64 build's pointers and sizes come as BigInts: numbers too)
  for (const [k, f] of Object.entries(wasi)) wasi[k] = wide ? (...a) => f(...a.map((x) => (typeof x === 'bigint' ? Number(x) : x))) : (...a) => f(...a.map((x) => (typeof x === 'number' ? x >>> 0 : x)));
  // a path in the app's folder, matched without regard to case as Windows does: the real path or null
  const resolve = (name) => {
    let p = dir; name = name.replace(/^c:(\/|$)/i, '');   // (SW_ROOT: a Linux app's root is the folder)
    for (const part of name.split(/[\\/]/).filter(Boolean)) {
      let list; try { list = fs.readdirSync(p); } catch { return null; }
      const real = list.find((f) => f.toLowerCase() === part.toLowerCase()); if (!real) return null;
      p = path.join(p, real);
    }
    return p;
  };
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
    list: (name, nlen, buf, cap) => { const l = drive.list(driveName(text(name, nlen), folder)); if (l === null) return 0; const b = Buffer.from(l); if (buf && cap >= b.length) u8().set(b, buf); return b.length; },
    link: (name, nlen, buf, cap) => { const t = drive.link(driveName(text(name, nlen), folder)); if (t === null) return -1; const b = Buffer.from(t); if (b.length > cap) return -1; u8().set(b, buf); return b.length; },
    exec: (name, nlen) => drive.exec(driveName(text(name, nlen), folder)),
  };
  // SW_KEYS=<json>: [[ms, code, keyCode, down], ...] times in milliseconds on the virtual clock (SW_CLOCK)
  // (the same list tools/run-chrome.mjs sends the page). Applied to the input block just after each flip, for the next frame.
  const keyScript = env.SW_KEYS ? JSON.parse(env.SW_KEYS) : [];
  let inputBlock = 0, held = new Map(), dumpRaw = null, shotAt = 0;
  // SW_KEYS into the event ring as DirectInput scan codes (the page's DIK table, web/browser/main.js), the ones due by ms
  let win32Ring = 0, keysSent = 0;
  const dik = (code) => {
    const named = { Escape: 0x01, Minus: 0x0C, Equal: 0x0D, Backspace: 0x0E, Tab: 0x0F, Enter: 0x1C, ControlLeft: 0x1D, ShiftLeft: 0x2A, ShiftRight: 0x36,
      AltLeft: 0x38, Space: 0x39, Comma: 0x33, Period: 0x34, Slash: 0x35, ArrowUp: 0xC8, ArrowLeft: 0xCB, ArrowRight: 0xCD, ArrowDown: 0xD0, PageUp: 0xC9, PageDown: 0xD1, Home: 0xC7, End: 0xCF };
    if (named[code]) return named[code];
    let m = /^Digit(\d)$/.exec(code); if (m) return m[1] === '0' ? 0x0B : 0x01 + +m[1];
    m = /^F(\d+)$/.exec(code); if (m && +m[1] <= 10) return 0x3A + +m[1];
    m = /^Key([A-Z])$/.exec(code); if (m) for (const [row, first] of [['QWERTYUIOP', 0x10], ['ASDFGHJKL', 0x1E], ['ZXCVBNM', 0x2C]]) if (row.includes(m[1])) return first + row.indexOf(m[1]);
    return 0;
  };
  const win32Keys = (ms) => {
    if (!win32Ring) return;
    const i32 = new Int32Array(memory.buffer, win32Ring, 4 + 4 * 512), cap = i32[2];
    for (; keysSent < keyScript.length && keyScript[keysSent][0] <= ms; keysSent++) {
      const [, code, , down] = keyScript[keysSent], scan = dik(code); if (!scan) continue;
      const w = Atomics.load(i32, 0); if (w - Atomics.load(i32, 1) >= cap) break;
      const at = 4 + 4 * (w % cap); i32[at] = 1; i32[at + 1] = scan; i32[at + 2] = down ? 1 : 0; Atomics.store(i32, 0, w + 1);
    }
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
    view.setUint32(0, view.getUint32(0, true) + 2, true);   // even: whole (odd is a write going on, rt/gdk/gameinput.c)
  };

  const host = {
    fault: (kind, a) => { console.error(`pisco: ${kinds[kind]}${kind === 5 ? '' : ` at 0x${BigInt.asUintN(64, a).toString(16)}`}`); exit(120); },
    now_us: () => clock() * 1000,
    read_file: (name, nlen, off, len, dst) => {
      const fd = open(text(name, nlen)); if (fd < 0) { if (process.env.SW_DEBUG_READ) console.error(`read_file ${text(name, nlen)}: not found`); return 0; }
      const got = fs.readSync(fd, new Uint8Array(memory.buffer, Number(dst), Number(len)), 0, Number(len), Number(off));
      if (got < Number(len) && process.env.SW_DEBUG_READ) console.error(`read_file ${text(name, nlen)} off ${off} len ${len} dst ${dst} -> ${got}`);
      return got;
    },
    stat: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return -1n; try { const st = fs.statSync(real); return st.isDirectory() ? -2n : BigInt(st.size); } catch { return -1n; } },
    // a file's time, seconds since 1970 (a folder's: 0, none)
    mtime: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return -1n; try { const st = fs.statSync(real); return st.isDirectory() ? 0n : BigInt(Math.max(0, Math.floor(st.mtimeMs / 1000))); } catch { return -1n; } },
    // a folder of this machine's: its links and executable bits as they are here
    link: (name, nlen, buf, cap) => { const real = resolve(text(name, nlen)); if (!real) return -1; try { if (!fs.lstatSync(real).isSymbolicLink()) return -1; const b = Buffer.from(fs.readlinkSync(real)); if (b.length > cap) return -1; u8().set(b, buf); return b.length; } catch { return -1; } },
    exec: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return -1; try { const st = fs.statSync(real); return st.isDirectory() ? -1 : (st.mode & 0o100 ? 1 : 0); } catch { return -1; } },
    list: (name, nlen, buf, cap) => {
      const real = resolve(text(name, nlen)); if (!real) return 0;
      let out = ''; try { for (const e of fs.readdirSync(real, { withFileTypes: true })) out += e.name + (e.isDirectory() ? '/' : '') + '\n'; } catch { return 0; }
      const b = Buffer.from(out); if (buf && cap >= b.length) u8().set(b, buf); return b.length;
    },
    log: (p, n) => { fs.writeSync(2, `pisco: ${text(p, n)}\n`); },
    gpu_open: (ring) => { GPU_OPEN.postMessage(A(ring)); },
    audio_open: () => {}, // no output in Node: the mixer's ring turns on its own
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
    store_info: (i, name, cap) => { const f = store[i]; if (!f) return -1n; const b = Buffer.from(f.name + '\0'); if (b.length <= cap) u8().set(b, name); return BigInt(f.data ? f.data.length : f.size); },
    // A file that is gone from the folder meanwhile, or shorter, reads as far as it goes.
    store_read: (i, dst) => { const f = store[i]; let b = f.data; if (!b) { try { b = fs.readFileSync(f.file).subarray(0, f.size); } catch { return; } } u8().set(b, dst); },
    store_read_at: (i, off, len, dst) => {
      const f = store[i], at = Number(off);
      if (f.data) { const b = f.data.subarray(at, at + len); u8().set(b, dst); return b.length; }
      const b = Buffer.alloc(len); let n = 0, fd;
      try { fd = fs.openSync(f.file, 'r'); } catch { return 0; }
      try { for (let got; n < len && (got = fs.readSync(fd, b, n, len - n, at + n)) > 0;) n += got; } finally { fs.closeSync(fd); }
      u8().set(b.subarray(0, n), dst); return n;
    },
    store_time: (i) => BigInt(Math.floor(store[i]?.time || 0)),   // (SW_SAVES: the file's own time in the folder; SW_STATE: not known)
    // (written beside the file and renamed over it: a run that is stopped while it saves leaves the file of before, whole)
    store_save: (name, len, data, n) => { if (!saves) return; const p = savedPath(text(name, len)); fs.mkdirSync(path.dirname(p), { recursive: true }); fs.writeFileSync(`${p}.pisco-part`, new Uint8Array(memory.buffer, U(data), n)); fs.renameSync(`${p}.pisco-part`, p); },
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
    win32_input_open: (ring) => { win32Ring = A(ring); },
    // a training run's lifted functions, as they first run (rt/cpu.h PROF_FN): SW_PROFILE=<file> gets their addresses
    prof_fn: (m, n, at) => { if (env.SW_PROFILE) fs.appendFileSync(env.SW_PROFILE, `${text(m, n)} ${BigInt.asUintN(64, at).toString(16)}\n`); },
    android_input_open: (ring) => parentPort.postMessage({ androidInput: ring >>> 0 }),   // rt/android-x64/host.c: SW_INPUT's events go there
    // the Android runtime's video decoders (rt/android-x64/host.c): ffmpeg on the main thread, web/video-node.mjs
    video_open: (id, mime, len, w, h, ring) => parentPort.postMessage({ video: { open: { id, mime: text(mime, len), w, h, ring: ring >>> 0 } } }),
    video_queue: (id, data, len, pts) => { const b = new Uint8Array(memory.buffer, data >>> 0, len >>> 0).slice(); parentPort.postMessage({ video: { queue: { id, data: b, pts } } }, [b.buffer]); },
    video_flush: (id) => parentPort.postMessage({ video: { flush: { id } } }),
    video_close: (id) => parentPort.postMessage({ video: { close: { id } } }),
    adec_open: (id, rate, ch, csd, len, ring) => { parentPort.postMessage({ audio: { open: { id, rate, ch, csd: new Uint8Array(memory.buffer, csd >>> 0, len >>> 0).slice(), ring: ring >>> 0 } } }); return 1; },   // (ffmpeg, web/video-node.mjs)
    adec_queue: (id, data, len, pts) => { const b = new Uint8Array(memory.buffer, data >>> 0, len >>> 0).slice(); parentPort.postMessage({ audio: { queue: { id, data: b, pts } } }, [b.buffer]); },
    adec_flush: (id) => parentPort.postMessage({ audio: { flush: { id } } }),
    adec_close: (id) => parentPort.postMessage({ audio: { close: { id } } }),
    console_open: (ring) => parentPort.postMessage({ console: ring >>> 0 }), // a machine's console (rt/microvm-x64): the main thread writes standard input there
    // a machine's network (rt/microvm-x64/net.c): the main thread writes the frames for the guest there, and takes those it sends
    net_open: (ring) => parentPort.postMessage({ net: ring >>> 0 }),
    net_send: (frame, n) => { const b = new Uint8Array(memory.buffer, frame >>> 0, n >>> 0).slice(); parentPort.postMessage({ frame: b }, [b.buffer]); },
    exit: (code) => exit(code),
    ...imageFiles,
    ...ws?.host,
    disk_keep: () => {},
  };
  // a wasm64 build: its pointers come as BigInts, numbers here (fault's and prof_fn's addresses are the guest's, 64 bits)
  if (wide) for (const [k, f] of Object.entries(host)) if (k !== 'fault' && k !== 'prof_fn') host[k] = (...a) => f(...a.map((x) => (typeof x === 'bigint' ? Number(x) : x)));
  // SW_DISK_KEEP=<file>: a machine's disk that keeps what the guest writes (rt/microvm-x64/virtio.c): the disk
  // (SW_DISK) is read from that file, a copy of it made the first time, and each write is written there too
  if (env.SW_DISK_KEEP && env.SW_DISK && !/^\d+[mM]$/.test(env.SW_DISK)) {
    const keep = path.resolve(env.SW_DISK_KEEP), name = env.SW_DISK;
    if (!fs.existsSync(keep)) {
      const tmp = keep + '.part', out = fs.openSync(tmp, 'w');
      if (drive) { const n = drive.stat(driveName(name, folder)); for (let at = 0; at < n; at += 64 << 20) fs.writeSync(out, drive.read(driveName(name, folder), at, Math.min(64 << 20, n - at))); }
      else fs.writeSync(out, fs.readFileSync(resolve(name)));
      fs.closeSync(out); fs.renameSync(tmp, keep);
    }
    const fd = fs.openSync(keep, 'r+'), read = host.read_file, stat = host.stat;
    host.read_file = (n, nlen, off, len, dst) => text(n, nlen) === name ? fs.readSync(fd, new Uint8Array(memory.buffer, Number(dst), Number(len)), 0, Number(len), Number(off)) : read(n, nlen, off, len, dst);
    host.stat = (n, nlen) => text(n, nlen) === name ? BigInt(fs.fstatSync(fd).size) : stat(n, nlen);
    host.disk_keep = (off, src, len) => { fs.writeSync(fd, new Uint8Array(memory.buffer, Number(src), len >>> 0), 0, len >>> 0, Number(off)); };
  }
  if (kernel) Object.assign(host, processImports(kernel, { pid, memory: () => memory, module, ask: (m) => parentPort.postMessage(m), end: () => process.exit(0),
    // where a program's module is: an app image's (its config), or beside the program in SW_ROOT
    program: (name) => {
      const p = name.replace(/^c:\//i, '');
      if (programs) return programs['/' + p] ? { blob: programs['/' + p] } : null;
      const f = path.join(dir, p + '.wasm'); return fs.existsSync(f) ? { file: f } : null;
    } }), pid === 1 ? { exit: host.exit } : {});
  const spawn = (arg) => {
    const t = Atomics.add(tids, 0, 1);
    new Worker(new URL(import.meta.url), { workerData: { t0, exitFlag, module, memory, dir, imageDir, folder, tids, tid: t, args, env, saves, store, state, wide, start: arg }, resourceLimits: { stackSizeMb: STACK_MB } })
      .on('error', (e) => { console.error(e); exit(122); });
    return t;
  };
  // a machine (rt/microvm-x64): each of its kernel's tasks on a wasm stack of its own (JSPI). co_switch suspends the
  // task that switches away and resumes the one switched to, or starts it (rt_co_entry)
  const machine = WebAssembly.Module.exports(module).some((e) => e.name === 'rt_co_entry');
  let coEntry = null;
  if (machine) {
    const parked = new Map();
    host.co_switch = new WebAssembly.Suspending((from, to, start, dead) => {
      const mine = new Promise((resolve) => { if (!dead) parked.set(from, resolve); });   // (a task that died is never resumed: its stack is dropped)
      if (start) coEntry(to).catch((e) => { fs.writeSync(2, String(e.stack || e) + "\n"); exit(123); });
      else { const go = parked.get(to); if (!go) throw new Error(`machine: task ${to} is not waiting`); parked.delete(to); go(); }
      return mine;
    });
  }
  const missing = { fn: null };
  if (machine) host.program_image = (addr, len, fns, n) => (missing.fn ? missing.fn(addr, len, fns, n) : 0);
  // a machine's snapshot and 9P share (rt/microvm-x64/snapshot.c, p9.c): taken and answered only with a state file
  // (web/state-node.mjs); without one the machine never asks for a snapshot, and has no 9P device
  if (machine) { host.snapshot = () => 0; host.p9_open = () => {}; host.p9 = () => 0; ws?.machine?.(host, () => instance.exports); }
  const instance = new WebAssembly.Instance(module, { env: { memory }, wasi_snapshot_preview1: wasi, wasi: { 'thread-spawn': spawn }, host });
  try {
    if (machine) {
      coEntry = WebAssembly.promising(instance.exports.rt_co_entry);
      // its programs in modules of their own: its image's (config.side), and SW_PROGRAMS's (<name>.wasm files here)
      const sideNames = [];
      for (const [n, digest] of Object.entries(side || {})) { loadSide(fs.readFileSync(path.join(imageDir, blobPath(digest))), instance, memory, n); sideNames.push(n); }
      for (const f of (env.SW_PROGRAMS || '').split(/\s+/).filter(Boolean)) {
        const bytes = drive ? drive.read(driveName(f, folder), 0, Infinity) : fs.readFileSync(path.resolve(f));
        const n = path.basename(f, '.wasm').replace(/[^A-Za-z0-9_]/g, '_').replace(/^(\d)/, '_$1'); loadSide(bytes, instance, memory, n); sideNames.push(n);
      }
      // a program met when it first runs: lifted then, from its image in memory (web/lift.mjs)
      missing.fn = (await import('./lift.mjs')).programImage({ instance, memory, log: (m) => fs.writeSync(2, `pisco: ${m}\n`) });
      const going = ws?.restore?.(instance, sideNames); if (going) { await going; exit(0); }   // (a snapshot goes on)
      await WebAssembly.promising(instance.exports._start)(); exit(0);
    }
    else if (tid === 0 && mode === 'fork') { instance.exports.rt_fork_resume(); exit(0); }
    else if (tid === 0) { instance.exports._start(); exit(0); }
    else instance.exports.wasi_thread_start(tid, data.start);
  } catch (e) {
    fs.writeSync(2, String(e.stack || e) + "\n");   // (synchronously: a worker's console is flushed by the main thread, maybe too late)
    const at = instance.exports.rt_last_pc; // lifted with --trace-pc: the guest block last entered
    if (at) { const pc = new Uint32Array(memory.buffer, Number(at.value), 1)[0]; fs.writeSync(2, `pisco: the last guest block entered: 0x${pc.toString(16)}\n`); }
    const ring = instance.exports.rt_pc_ring; // and the 24 before it
    if (at && ring) { const r = new Uint32Array(memory.buffer, Number(ring.value), 257), n = r[256]; fs.writeSync(2, `pisco: blocks before: ${Array.from({ length: 24 }, (_, k) => r[(n - 24 + k) & 255].toString(16)).join(' ')}\n`); }
    exit(123);
  }
}
