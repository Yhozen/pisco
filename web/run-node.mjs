// SPDX-License-Identifier: GPL-2.0-or-later
// Runs a lifted app under Node: node run-node.mjs app.wasm <the app's .exe> [app arguments...]
//                              or node run-node.mjs <image> [app arguments...] (an app image: web/image.mjs, docs/images.md;
//                              its file layers are the app's C: drive, its config says which exe, its registry, ...)
// Environment: SW_* variables reach the runtime (SW_TRACE, SW_STRICT, SW_CLOCK, ...); SW_SAVES, SW_SESSION and SW_AUDIO_WAV
// are the host's too. SW_DUMP_RAW=<file> writes each presented frame as packed RGBA (ffmpeg: -f rawvideo -pix_fmt rgba);
// SW_KEYS=<json> is a scripted keyboard ([[ms, code, keyCode, down], ...], times on the virtual clock, as tools/run-chrome.mjs);
// SW_MAX_FRAMES is the runtime's (videoout). SW_STATE=<file>: the app's state, an AgentFS database (web/state.mjs):
// what an app keeps between runs (rt/vfs.c) is kept there instead of in SW_SAVES, in /saves/<the app's name>/; a machine's run
// goes on from its newest branch's snapshot when it has one, and Ctrl-] in a terminal takes one before the run ends (SW_SNAPSHOT_ON=<text>:
// when the console prints that text, a snapshot, then the end; SW_SNAPSHOT_AT=<id>: another snapshot; SW_FRESH=1: boot; SW_STATE_URL:
// the file is a replica of a database on a Turso sync server; SW_STATE_DEVICE: this device's name in the file;
// SW_9P=<folder>: that folder of the file is the guest's too, a virtio-9p share, web/p9.mjs). SW_ROOT=<folder> (a Linux app): the folder is the root of its file system and every program
// in it has its module beside it (bin/bash -> bin/bash.wasm), for execve; with SW_EXE=<path of the first program>.
// The main thread only supervises: the app's threads (its main thread too) run in workers, so an exit
// from any of them ends the process even while others are blocked.
import fs from 'node:fs';
import path from 'node:path';
import { Worker, isMainThread, workerData, parentPort } from 'node:worker_threads';
import { startNet } from './net-node.mjs';
import { sessionEnv, sessionSteps } from './session.mjs';
import { isImageDir, openImageDir, driveName, blobPath } from './image.mjs';
import { createKernel, processImports } from './kernel.mjs';
import { loadSide } from './side.mjs';
import { programImage } from './lift.mjs';
import { snapshotter, restoreMemory, saveSnapshot, pruneSnapshots, loadSnapshot, listBranches, noteRestore, importState, forAgentFS, syncUrl, useBuffer, useGzip, useSha256, leaseOf, claimLease, fork, whereNow, CHUNK, readSaves, writeSave, removeSave, settled } from './state.mjs';
import os from 'node:os';
import zlib from 'node:zlib';
import { createHash } from 'node:crypto';
import { createP9Server, shareRoot } from './p9.mjs';
// the AgentFS SDK (npm agentfs-sdk, on Turso's engine): installed outside the repository by tools/setup-agentfs.sh.
// With SW_STATE_URL (and SW_STATE_TOKEN), the file is a replica of a database on a Turso sync server (Turso's cloud, or
// tools/setup-turso.sh's for this machine): pulled first, pushed after each snapshot (@tursodatabase/sync). A file that
// is not a replica yet is kept beside it (<file>.local.db) and its snapshots are imported into the replica
const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
let stateSync = null;
// this device, in the file's heads (machine:head:<device>): SW_STATE_DEVICE, or this machine's name and the file's path
const stateDevice = (file) => process.env.SW_STATE_DEVICE || `${os.hostname().split('.')[0]}-${createHash('sha256').update(path.resolve(file)).digest('hex').slice(0, 6)}`;
const openState = async (file, say) => {
  const sdk = await import(npm + 'agentfs-sdk/dist/index_node.js');
  useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
  useGzip((b) => new Uint8Array(zlib.gzipSync(b)), (b) => new Uint8Array(zlib.gunzipSync(b)));
  useSha256(async (b) => createHash('sha256').update(b).digest('hex'));
  file = path.resolve(file);
  if (!process.env.SW_STATE_URL) return sdk.AgentFS.open({ path: file });
  // (a file that is not a replica would be replaced by the remote's database: it is moved aside first)
  let local = null;
  if (fs.existsSync(file) && !fs.existsSync(`${file}-info`)) {
    local = `${file}.local.db`; if (fs.existsSync(local)) { say(`${file} is not a replica of ${process.env.SW_STATE_URL}, and ${local} is there already`); process.exit(2); }
    for (const x of ['', '-wal', '-shm']) if (fs.existsSync(file + x)) fs.renameSync(file + x, local + x);
  }
  const { connect } = await import(npm + '@tursodatabase/sync/dist/promise.js');
  const t = Date.now();
  stateSync = await connect({ path: file, url: syncUrl(process.env.SW_STATE_URL), authToken: process.env.SW_STATE_TOKEN, clientName: 'pisco-node' });
  await stateSync.pull();
  say(`state: pulled from ${process.env.SW_STATE_URL}: ${((await stateSync.stats()).networkReceivedBytes / 1048576).toFixed(1)} MiB in ${Date.now() - t} ms`);
  const afs = await sdk.AgentFS.openWith(forAgentFS(stateSync));
  if (local) {
    const old = await sdk.AgentFS.open({ path: local });
    await importState(afs, old, { log: (s) => say(`state: ${local}: ${s}`) }); await old.close();
    await stateSync.push(); say(`state: ${file} is now a replica of ${process.env.SW_STATE_URL}; what it was is in ${local}`);
  }
  return afs;
};

const EXIT = new BroadcastChannel('pisco-exit');
const GPU_OPEN = new BroadcastChannel('pisco-gpu'); // an app thread opened the GPU ring: the supervisor runs the null back end
const STORE = new BroadcastChannel('pisco-store');  // an app thread saved a file (SW_STATE): the supervisor writes it into the state file
const STACK_MB = +(process.env.PISCO_STACK_MB || 64); // wasm frames of recursive guest code live on the worker's native stack

if (isMainThread) {
  const [first, ...rest] = process.argv.slice(2);
  let image = null, module, args, dir = null;
  if (await isImageDir(first)) {
    image = await openImageDir(first);
    module = await WebAssembly.compile(image.wasm); image.wasm = null;
    args = rest.length ? rest : image.settings.args;   // (arguments given replace the image's, as a container's command does)
  } else {
    const [exePath, ...more] = rest; args = more;
    module = await WebAssembly.compile(fs.readFileSync(first));
    dir = process.env.SW_ROOT ? path.resolve(process.env.SW_ROOT) : path.dirname(path.resolve(exePath)); // the app's folder: its exe and the DLLs it ships
  }
  // a Linux app: its processes (web/kernel.mjs), each in a worker of its own
  const kernel = WebAssembly.Module.exports(module).some((e) => e.name === 'rt_fork_resume') ? createKernel() : null;
  const programs = image?.config.programs || null;   // an app image's other programs: path -> module blob
  const side = image?.config.side || null;           // a machine's programs in modules of their own: name -> blob
  const memory = new WebAssembly.Memory({ initial: 1024, maximum: 65536, shared: true });
  const tids = new Int32Array(new SharedArrayBuffer(4)); tids[0] = 1;
  // SW_SAVES=<folder>: what the app keeps between runs (rt/vfs.c) lives there: its persistent storage (S:\) at the
  // top, and a Windows desktop app's writes in its own folder (the top layer over it) in <folder>/@game
  const saves = process.env.SW_SAVES ? path.resolve(process.env.SW_SAVES) : null, store = [];
  const walk = (d, rel, mount) => { let es = []; try { es = fs.readdirSync(d, { withFileTypes: true }); } catch {} for (const e of es) {
    const p = path.join(d, e.name), r = rel ? `${rel}/${e.name}` : e.name;
    if (e.isDirectory() && !rel && e.name.startsWith('@')) walk(p, '', e.name.slice(1)); else if (e.isDirectory()) walk(p, r, mount); else store.push({ name: `${mount}/${r}`, data: fs.readFileSync(p) }); } };
  if (saves) walk(saves, '', 'pls');
  // the null GPU back end's account of the explicit records (Direct3D 9): a run in which any was inconsistent fails
  let gpu = null; const say = (s) => fs.writeSync(2, `pisco: ${s}\n`);
  let saving = Promise.resolve(), pushing = Promise.resolve();   // (a snapshot being written, a save being pushed: the run ends after them)
  EXIT.onmessage = (e) => { const s = gpu?.summary(); if (s) say(s); saving.then(() => afs && settled(afs)).then(() => pushing).then(() => afs && checkpoint()).then(() => process.exit(e.data || (gpu?.errors ? 119 : 0))); };
  // SW_SESSION=<session.json>: the runtime's session player gets its steps (rt/windows-x86/input.c)
  const env = Object.fromEntries(Object.entries(process.env).filter(([k]) => k.startsWith('SW_')));
  // the image's settings for the runtime (its registry values: SW_REGISTRY), with the environment's after them
  if (image) for (const [k, v] of Object.entries(image.settings.env)) env[k] = k === 'SW_REGISTRY' && env[k] ? `${v}\n${env[k]}` : env[k] ?? v;
  // what the app may be given (docs/spec/image.md#the-config, permissions): a network only to an app that asks for one
  if (image && env.SW_NET && env.SW_NET !== '0' && !image.config.permissions?.network) {
    console.error(`pisco: ${image.config.name} does not ask for a network ([permissions] network in its recipe): SW_NET not given`); process.exit(2);
  }
  const imageDir = image ? path.resolve(first) : null, folder = image ? image.settings.folder : null;
  if (process.env.SW_SESSION) { const s = JSON.parse(fs.readFileSync(process.env.SW_SESSION, 'utf8')); env.SW_SESSION_STEPS = sessionSteps(s); for (const [k, v] of Object.entries(sessionEnv(s))) if (!(k in env)) env[k] = v; }
  GPU_OPEN.onmessage = async (e) => {
    const { startNull } = await import('./gpu/null.js');
    gpu = startNull(memory, e.data, { dir, log: say });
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
  // SW_STATE: the machine's state file (web/state.mjs). A snapshot in it is where the run goes on from
  // (SW_STATE=<a sync server's URL>: the file is a replica of it kept in this machine's cache, as SW_STATE_URL says)
  const stateT0 = Date.now();
  if (/^(https?|libsql):\/\//.test(process.env.SW_STATE || '')) {
    process.env.SW_STATE_URL = process.env.SW_STATE;
    const dir = path.join(process.env.XDG_CACHE_HOME || path.join(os.homedir(), '.cache'), 'pisco', 'states'); fs.mkdirSync(dir, { recursive: true });
    process.env.SW_STATE = path.join(dir, `${new URL(process.env.SW_STATE_URL).host.replace(/[^\w.-]/g, '_')}-${createHash('sha256').update(process.env.SW_STATE_URL).digest('hex').slice(0, 8)}.db`);
    say(`state: ${process.env.SW_STATE_URL}, its replica ${process.env.SW_STATE}`);
  }
  const stateFile = process.env.SW_STATE || null, afs = stateFile ? await openState(stateFile, say) : null, device = stateFile ? stateDevice(stateFile) : null;
  // the app's saves in the state file instead of SW_SAVES: read now, written as the app saves (its thread waits until
  // each is in the file, so that what an app saves as it quits is kept). By the app's name: an image's, or its exe's
  const app = image ? image.config.name : path.basename(rest[0] || first, path.extname(rest[0] || first)).toLowerCase();
  const stateHost = `node ${process.version} on ${process.platform}`;
  const snapshots = WebAssembly.Module.exports(module).some((e) => e.name === 'rt_snapshot_word');   // a machine (rt/microvm-x64/snapshot.c)
  if (afs && !snapshots) {
    if (saves) say(`SW_STATE is given: the app's saves are in ${stateFile}, not in SW_SAVES`);
    store.length = 0; store.push(...await readSaves(afs, app));
    STORE.onmessage = (e) => {
      const { save, remove, done } = e.data;
      const wrote = save ? writeSave(afs, app, save.name, save.data, stateHost) : removeSave(afs, app, remove, stateHost);
      wrote.catch((err) => say(`state: ${save ? 'saving' : 'removing'} ${save?.name || remove}: ${err.message}`)).then(() => { Atomics.store(done, 0, 1); Atomics.notify(done, 0); });
      // (a replica: each save pushed once it is in the file, the app not waiting for it; the run ends after the pushes)
      if (stateSync) pushing = pushing.then(() => wrote).then(() => stateSync.push()).catch((err) => say(`state: push: ${err.message}`));
    };
  }
  let restore = null, machineWorker = null, parent = null;   // (parent: the snapshot this run went on from, then its last)
  // SW_9P=<folder>: a folder of the state file shared with the guest (rt/microvm-x64/p9.c, web/p9.mjs), served on this
  // thread while the machine's worker waits (p9Word: 0 waiting, 1 answered; then the answer's length)
  if (env.SW_9P && env.SW_9P !== '0' && !afs) { say('SW_9P shares a folder of the state file: it needs SW_STATE'); process.exit(2); }
  const p9 = env.SW_9P && env.SW_9P !== '0' ? createP9Server({ db: afs.getDatabase(), root: await shareRoot(afs, env.SW_9P), toBuffer: (u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length), log: say }) : null;
  const p9Word = new Int32Array(new SharedArrayBuffer(8));
  const p9Answer = (len) => { p9Word[1] = len; Atomics.store(p9Word, 0, 1); Atomics.notify(p9Word, 0); };
  const stopAfter = new Int32Array(new SharedArrayBuffer(4));   // 1: the machine waits after its snapshot, and the run ends once it is kept
  if (afs && snapshots && process.env.SW_FRESH !== '1') {
    const branches = await listBranches(afs);
    if (branches.length > 1 && !process.env.SW_SNAPSHOT_AT) {
      say(`${stateFile} has ${branches.length} branches; going on from the newest (SW_SNAPSHOT_AT=<id> another):`);
      for (const b of branches) say(`  ${b.id}  ${b.created.slice(0, 19)}Z by ${b.device || b.host}${b.devices.length ? ` (head of ${b.devices.join(', ')})` : ''}${b.fork ? `, parts at ${b.fork}` : ''}`);
    }
    // the handoff (web/state.mjs): going on takes the machine's lease, from whichever device held it; with
    // SW_STATE_FORK=1 this device goes on on a branch of its own instead, from its own head, the lease left as it is
    const lease = await leaseOf(afs, device), forking = process.env.SW_STATE_FORK === '1';
    const at = process.env.SW_SNAPSHOT_AT || (forking ? await fork(afs, device) : null) || await whereNow(afs);
    const got = await loadSnapshot(afs, at, { log: say });
    if (got && !forking) {
      await claimLease(afs, device, { head: got.manifest.id });
      if (lease?.held && !lease.mine) say(`state: the machine moves here from ${lease.device} (its lease is this device's, ${device})`);
      if (stateSync) await stateSync.push();
    }
    if (got) {
      const m = got.manifest, img = { digest: image?.digest };
      if (image && m && (await import('./state.mjs').then((x) => x.readJSON(afs, '/machine/image.json')))?.digest !== img.digest) { say(`${stateFile} is the state of another image: SW_FRESH=1 boots this one`); process.exit(2); }
      restore = { pc: m.pc, pages: m.pages, chunk: m.chunk, chunks: got.chunks, screen: m.screen, side: m.side, id: m.id };
      await noteRestore(afs, m.id, `node ${process.version} on ${process.platform}`, { device }); parent = m.id;
    }
  }
  // SW_AUTOSAVE=<seconds>: a snapshot every so often while the machine runs, kept as an autosave (the newest
  // SW_AUTOSAVE_KEEP of them stay, 30 by default); the machine waits only while its memory is copied
  const autosave = afs ? +(process.env.SW_AUTOSAVE || 0) : 0, autoKeep = Math.max(1, +(process.env.SW_AUTOSAVE_KEEP || 30));
  const bases = new Map(restore ? [[0, restore.id]] : []);   // (each snapshot of this run's seq -> its id: what the next adds to)
  const snapFull = new Int32Array(new SharedArrayBuffer(4));   // 1: the next snapshot looks at all the memory
  let wantedBy = null, pending = 0;   // (who asked for the snapshot the machine is to take: 'auto', or someone; how many are being kept)
  const takeSnapshot = (thenExit, by = 'you') => {
    if (!machineWorker || !snapWord) return false;
    if (thenExit) Atomics.store(stopAfter, 0, 1);
    if (wantedBy !== 'you') wantedBy = by;
    const w = new Int32Array(memory.buffer, snapWord, 1); Atomics.store(w, 0, 1);
    if (consoleRing) Atomics.notify(new Int32Array(memory.buffer, consoleRing, 1), 0);   // (a halted machine wakes, as for a key)
    net?.ring();
    return true;
  };
  let snapWord = 0, consoleRing = 0;
  // the file whole, its log written into it (one file to copy or push), before the run ends
  // (bounded: it can wait on a reader that never comes, and the file is whole without it: its log is beside it)
  const checkpoint = () => Promise.race([(stateSync ? stateSync.checkpoint() : afs.getDatabase().prepare('PRAGMA wal_checkpoint(TRUNCATE)').all()).catch((e) => say(`state: ${e.message}`)), new Promise((r) => setTimeout(r, 3000))]);
  const onSnapshot = (s) => { s.auto = wantedBy === 'auto'; wantedBy = null; pending++; saving = saving.then(() => keep(s)).finally(() => pending--); };
  const quiet = (s) => { if (!process.stderr.isTTY || env.SW_TRACE) say(s); };   // (an autosave says nothing into a terminal)
  const keep = async (s) => {
    const log = s.auto ? quiet : say;
    try {
      if (stateSync) await stateSync.pull();   // (has the machine moved to another device since?)
      parent = await saveSnapshot(afs, { ...s, parent, host: `node ${process.version} on ${process.platform}`, image: image ? { digest: image.digest, name: image.config.name } : null }, { log, device, bases });
      if (s.auto) await pruneSnapshots(afs, { keep: autoKeep, log });
      if (stateSync) {
        const t = Date.now(), b = (await stateSync.stats()).networkSentBytes; await stateSync.push();
        log(`pushed to ${process.env.SW_STATE_URL}: ${(((await stateSync.stats()).networkSentBytes - b) / 1048576).toFixed(1)} MiB in ${Date.now() - t} ms`);
        // (a pull after a push brings back the pages of that push, rewritten on the server: taken now, it is not on the
        // way of this device's next going on)
        const t2 = Date.now(), r = (await stateSync.stats()).networkReceivedBytes; await stateSync.pull();
        log(`state: its echo pulled: ${(((await stateSync.stats()).networkReceivedBytes - r) / 1048576).toFixed(1)} MiB in ${Date.now() - t2} ms`);
      }
    } catch (e) { say(e.code === 'MOVED' ? `snapshot not kept: the machine has moved to ${e.lease.device} (its head ${e.lease.head}); run again to take it back, or SW_STATE_FORK=1 to keep this device's as a branch of its own` : `snapshot: ${e.message}`); if (e.base) Atomics.store(snapFull, 0, 1); }
    if (Atomics.load(stopAfter, 0)) { if (process.stdin.isTTY) process.stdin.setRawMode(false); say(`the machine's state is in ${stateFile}: SW_STATE=${stateFile} goes on from it`); await checkpoint(); process.exit(0); }
  };
  if (autosave > 0) setInterval(() => { if (!wantedBy && !pending && !Atomics.load(stopAfter, 0)) takeSnapshot(false, 'auto'); }, autosave * 1000).unref();
  const startConsole = (addr) => {
    consoleRing = addr;
    const u32 = new Uint32Array(memory.buffer, addr, 4), i32 = new Int32Array(memory.buffer, addr, 4), data = new Uint8Array(memory.buffer, addr + 16, u32[2]);
    const put = (bytes) => { for (const b of bytes) { if (u32[0] - Atomics.load(u32, 1) >= u32[2]) break; data[u32[0] % u32[2]] = b; Atomics.store(u32, 0, u32[0] + 1); } Atomics.notify(i32, 0); net?.ring(); };
    if (process.stdin.isTTY) process.stdin.setRawMode(true);
    process.stdin.removeAllListeners('data'); process.stdin.removeAllListeners('end');   // (a snapshot that goes on opens the console again)
    process.stdin.on('data', (b) => {
      if (process.stdin.isTTY && b.includes(0x1d)) { if (afs && takeSnapshot(true)) { fs.writeSync(2, '\r\npisco: a snapshot...\r\n'); return; } process.stdin.setRawMode(false); process.exit(0); }
      put(b);
    });
    process.stdin.on('end', () => { Atomics.store(u32, 3, 1); Atomics.notify(i32, 0); net?.ring(); });
  };
  // a machine's network (SW_NET=1; rt/microvm-x64/net.c): its frames through web/net-node.mjs, on this thread
  let net = null;
  const startNetwork = (ring) => { net = startNet(memory, ring, { log: env.SW_TRACE ? say : null }); };
  const startProcess = (data) => {
    const w = new Worker(new URL(import.meta.url), { workerData: { t0: performance.timeOrigin, dir, imageDir, folder, saves: afs ? null : saves, stateSaves: !!afs, store, kernel, programs, side, tid: 0, ...data },
      resourceLimits: { stackSizeMb: STACK_MB } });
    if (data.pid === 1 && data.mode === 'start') machineWorker = w;
    w.on('error', (e) => { console.error(e); process.exit(121); });
    w.on('message', async (m) => {
      if (m.console !== undefined) startConsole(m.console);
      if (m.snapshotWord !== undefined) snapWord = m.snapshotWord;
      if (m.snapshot) onSnapshot(m.snapshot);
      if (m.snapshotWanted) takeSnapshot(true);
      if (m.net !== undefined) startNetwork(m.net);
      if (m.p9open) { if (!p9) { say('this machine has a 9P share (SW_9P when it booted): SW_9P=<folder> gives it one'); process.exit(2); } saving = saving.then(() => p9.open(memory, ...m.p9open)).catch((e) => say(`9p: ${e.message}`)); }
      if (m.p9) saving = saving.then(() => p9.handle(memory, ...m.p9)).then(p9Answer, (e) => { say(`9p: ${e.stack || e}`); p9Answer(0); });
      if (m.frame) net?.send(m.frame);
      if (m.fork) startProcess({ module: m.fork.module, memory: m.fork.memory, pid: m.fork.pid, mode: 'fork', tids: new Int32Array(new SharedArrayBuffer(4)).fill(1), args: [], env });
      if (m.exec) {
        const mod = await moduleOf(m.exec.program);
        startProcess({ module: mod, memory: new WebAssembly.Memory({ initial: 1024, maximum: 65536, shared: true }), pid: m.exec.pid, mode: 'exec',
          tids: new Int32Array(new SharedArrayBuffer(4)).fill(1), args: m.exec.args, env: { ...env, ...m.exec.settings } });
        w.terminate();
      }
    });
  };
  if (afs && snapshots && process.env.SW_FRESH === '1') { const l = await leaseOf(afs, device); if (l?.held && !l.mine) { await fork(afs, device); say(`state: the machine is ${l.device}'s; this boot's snapshots are a branch of this device's own`); } }
  startProcess({ module, memory, tids, args, env, pid: 1, mode: 'start', restore, stopAfter, snapFull, p9Word, snapshotOn: afs ? process.env.SW_SNAPSHOT_ON || null : null,
    stateT0: stateSync && restore ? stateT0 : 0 });
} else {
  const { module, memory, dir, imageDir, folder, tids, tid, args, env, saves, stateSaves, store, t0, kernel, programs, side = null, pid = 1, mode = 'start', restore = null } = workerData;
  let snapshotOn = workerData.snapshotOn || null;
  // (a run that went on from a sync server's state: how long from the pull to the machine's first output)
  let firstOutput = workerData.stateT0 ? () => { fs.writeSync(2, `\r\npisco: state: the machine's first output ${Date.now() - workerData.stateT0} ms after the pull began\n`); firstOutput = null; } : null;
  // the console's last output (a machine's): kept with a snapshot, shown again where it goes on
  let screen = restore?.screen || ''; const screenText = new TextDecoder();
  const seen = (b) => { screen = (screen + screenText.decode(b, { stream: true })).slice(-65536); if (snapshotOn && screen.includes(snapshotOn)) { parentPort.postMessage({ snapshotWanted: true }); snapshotOn = null; } };
  // an app image: its drive, read from the layers (the main thread has checked their digests)
  const drive = imageDir ? (await openImageDir(imageDir, { verify: false, wasm: false })).drive : null;
  const clock = () => performance.timeOrigin + performance.now() - t0; // one monotonic clock for every thread
  const kinds = ['trap', 'instruction not lifted', 'import not implemented', 'indirect call to unknown code', 'image does not fit', 'fatal'];
  const u8 = () => new Uint8Array(memory.buffer);
  const dv = () => new DataView(memory.buffer);
  const text = (p, n) => Buffer.from(memory.buffer, p, n).toString();
  const exit = (code) => { EXIT.postMessage(code); Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0); };
  const argv = ['app.wasm', ...args], envv = Object.entries(env).map(([k, v]) => `${k}=${v}`);
  const strings = (list, ptrs, buf) => { let p = buf; list.forEach((s, i) => { dv().setUint32(ptrs + 4 * i, p, true); const b = Buffer.from(s + '\0'); u8().set(b, p); p += b.length; }); return 0; };
  const sizes = (list, a, b) => { dv().setUint32(a, list.length, true); dv().setUint32(b, list.reduce((n, s) => n + Buffer.byteLength(s) + 1, 0), true); return 0; };
  const sleeper = new Int32Array(new SharedArrayBuffer(4));
  const wasi = {
    args_get: (p, b) => strings(argv, p, b), args_sizes_get: (a, b) => sizes(argv, a, b),
    environ_get: (p, b) => strings(envv, p, b), environ_sizes_get: (a, b) => sizes(envv, a, b),
    fd_write: (fd, iovs, n, written) => {
      let total = 0;
      for (let i = 0; i < n; i++) { const p = dv().getUint32(iovs + 8 * i, true), len = dv().getUint32(iovs + 8 * i + 4, true);
        if (fd === 1 && firstOutput) firstOutput();
        if (fd === 1 || fd === 2) { const b = new Uint8Array(memory.buffer, p, len).slice(); fs.writeSync(fd, b); if (fd === 1) seen(b); } total += len; }
      dv().setUint32(written, total, true); return fd === 1 || fd === 2 ? 0 : 8;
    },
    fd_read: (fd, iovs, n, read) => {
      if (fd !== 0) return 8;
      let total = 0;
      for (let i = 0; i < n; i++) { const p = dv().getUint32(iovs + 8 * i, true), len = dv().getUint32(iovs + 8 * i + 4, true);
        const tmp = Buffer.alloc(len); let k = 0; try { k = fs.readSync(0, tmp, 0, len, null); } catch { k = 0; }
        u8().set(tmp.subarray(0, k), p); total += k; if (k < len) break; }
      dv().setUint32(read, total, true); return 0;
    },
    fd_close: () => 0, fd_seek: () => 70, fd_sync: () => 0,
    fd_fdstat_get: (fd, p) => { if (fd > 2) return 8; u8().fill(0, p, p + 24); dv().setUint8(p, 2); return 0; },
    fd_fdstat_set_flags: () => 0, fd_filestat_get: () => 8,
    fd_prestat_get: () => 8, fd_prestat_dir_name: () => 8, path_open: () => 44, path_filestat_get: () => 44,
    proc_exit: (code) => exit(code),
    clock_time_get: (id, prec, out) => { const ns = id === 0 ? BigInt(Date.now()) * 1000000n : BigInt(Math.round(clock() * 1e6)); dv().setBigUint64(out, ns, true); return 0; },
    clock_res_get: (id, out) => { dv().setBigUint64(out, 1000n, true); return 0; },
    random_get: (p, n) => { crypto.getRandomValues(new Uint8Array(memory.buffer, p, n).subarray(0)); return 0; },
    sched_yield: () => 0,
    poll_oneoff: (subs, events, n, nevents) => {
      // only clock subscriptions (nanosleep): block this worker
      let ns = 0n;
      for (let i = 0; i < n; i++) { const base = subs + 48 * i; if (dv().getUint8(base + 8) === 0) { const t = dv().getBigUint64(base + 24, true); if (t > ns) ns = t; } }
      Atomics.wait(sleeper, 0, 0, Number(ns) / 1e6);
      dv().setUint32(nevents, 0, true); return 0;
    },
  };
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
  // with SW_STATE, to the main thread, which holds the state file; this thread waits until it is written
  const toState = (m) => {
    const done = new Int32Array(new SharedArrayBuffer(4)); STORE.postMessage({ ...m, done });
    if (Atomics.wait(done, 0, 0, 60000) === 'timed-out') fs.writeSync(2, `pisco: state: ${m.save?.name || m.remove} not written after 60 s\n`);
  };
  const open = (name) => {
    if (!fds.has(name)) { const real = resolve(name); let fd = -1; try { if (real) fd = fs.openSync(real, 'r'); } catch {} fds.set(name, fd); }
    return fds.get(name);
  };
  // the app's files from its image's drive: the names it asks for are in its folder, or "c:/..." on the drive
  const imageFiles = drive && {
    read_file: (name, nlen, off, len, dst) => { const b = drive.read(driveName(text(name, nlen), folder), Number(off), Number(len)); if (!b) return 0; u8().set(b, Number(dst)); return b.length; },
    stat: (name, nlen) => BigInt(drive.stat(driveName(text(name, nlen), folder))),
    list: (name, nlen, buf, cap) => { const l = drive.list(driveName(text(name, nlen), folder)); if (l === null) return 0; const b = Buffer.from(l); if (buf && cap >= b.length) u8().set(b, buf); return b.length; },
    link: (name, nlen, buf, cap) => { const t = drive.link(driveName(text(name, nlen), folder)); if (t === null) return -1; const b = Buffer.from(t); if (b.length > cap) return -1; u8().set(b, buf); return b.length; },
    exec: (name, nlen) => drive.exec(driveName(text(name, nlen), folder)),
  };
  // SW_KEYS=<json>: [[ms, code, keyCode, down], ...] times in milliseconds on the virtual clock (SW_CLOCK)
  // (the same list tools/run-chrome.mjs sends the page). Applied to the input block just after each flip, for the next frame.
  const keyScript = env.SW_KEYS ? JSON.parse(env.SW_KEYS) : [];
  let inputBlock = 0, held = new Map(), dumpRaw = null;
  const applyKeys = (ms) => {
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
    view.setUint32(0, view.getUint32(0, true) + 1, true);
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
    // a folder of this machine's: its links and executable bits as they are here
    link: (name, nlen, buf, cap) => { const real = resolve(text(name, nlen)); if (!real) return -1; try { if (!fs.lstatSync(real).isSymbolicLink()) return -1; const b = Buffer.from(fs.readlinkSync(real)); if (b.length > cap) return -1; u8().set(b, buf); return b.length; } catch { return -1; } },
    exec: (name, nlen) => { const real = resolve(text(name, nlen)); if (!real) return -1; try { const st = fs.statSync(real); return st.isDirectory() ? -1 : (st.mode & 0o100 ? 1 : 0); } catch { return -1; } },
    list: (name, nlen, buf, cap) => {
      const real = resolve(text(name, nlen)); if (!real) return 0;
      let out = ''; try { for (const e of fs.readdirSync(real, { withFileTypes: true })) out += e.name + (e.isDirectory() ? '/' : '') + '\n'; } catch { return 0; }
      const b = Buffer.from(out); if (buf && cap >= b.length) u8().set(b, buf); return b.length;
    },
    log: (p, n) => { fs.writeSync(2, `pisco: ${text(p, n)}\n`); },
    gpu_open: (ring) => { GPU_OPEN.postMessage(ring >>> 0); },
    audio_open: () => {}, // no output in Node: the mixer's ring turns on its own
    // SW_AUDIO_WAV=<file> (with a virtual clock): everything mixed, as a 48 kHz stereo 32-bit float WAV
    audio_dump: (p, n) => {
      if (!wav) { wav = { fd: fs.openSync(env.SW_AUDIO_WAV, 'w'), bytes: 0 }; const h = Buffer.alloc(44); h.write('RIFF', 0); h.write('WAVEfmt ', 8); h.writeUInt32LE(16, 16); h.writeUInt16LE(3, 20); h.writeUInt16LE(2, 22); h.writeUInt32LE(48000, 24); h.writeUInt32LE(48000 * 8, 28); h.writeUInt16LE(8, 32); h.writeUInt16LE(32, 34); h.write('data', 36); fs.writeSync(wav.fd, h, 0, 44, 0); }
      fs.writeSync(wav.fd, new Uint8Array(memory.buffer, p, 8 * n), 0, 8 * n, 44 + wav.bytes); wav.bytes += 8 * n;
      const size = Buffer.alloc(4); size.writeUInt32LE(36 + wav.bytes); fs.writeSync(wav.fd, size, 0, 4, 4); size.writeUInt32LE(wav.bytes); fs.writeSync(wav.fd, size, 0, 4, 40);
    },
    store_info: (i, name, cap) => { const f = store[i]; if (!f) return -1n; const b = Buffer.from(f.name + '\0'); if (b.length <= cap) u8().set(b, name); return BigInt(f.data.length); },
    store_read: (i, dst) => { u8().set(store[i].data, dst); },
    store_save: (name, len, data, n) => {
      if (stateSaves) return toState({ save: { name: text(name, len), data: new Uint8Array(memory.buffer, data, n).slice() } });
      if (!saves) return; const p = savedPath(text(name, len)); fs.mkdirSync(path.dirname(p), { recursive: true }); fs.writeFileSync(p, new Uint8Array(memory.buffer, data, n));
    },
    store_remove: (name, len) => { if (stateSaves) return toState({ remove: text(name, len) }); if (saves) fs.rmSync(savedPath(text(name, len)), { force: true }); },
    frame_dump: (pixels, width, height, frame) => {
      if (!dumpRaw && env.SW_DUMP_RAW) dumpRaw = fs.openSync(env.SW_DUMP_RAW, 'w');
      if (dumpRaw) {
        const n = Number(width) * Number(height) * 4;
        fs.writeSync(dumpRaw, new Uint8Array(memory.buffer, Number(pixels), n), 0, n);
      }
      // SW_CLOCK=<us/frame>: the time of this flip, for the keys the next frame will see
      const step = +(env.SW_CLOCK || 0);
      if (step) applyKeys(Number(frame) * step / 1000);
    },
    input_open: (block) => { inputBlock = block >>> 0; applyKeys(0); }, // SW_KEYS writes here; otherwise readings stay empty
    win32_input_open: () => {}, // the same for a Windows desktop app (its sessions come from SW_SESSION)
    console_open: (ring) => parentPort.postMessage({ console: ring >>> 0 }), // a machine's console (rt/microvm-x64): the main thread writes standard input there
    // a machine's network (rt/microvm-x64/net.c): the main thread writes the frames for the guest there, and takes those it sends
    net_open: (ring) => parentPort.postMessage({ net: ring >>> 0 }),
    net_send: (frame, n) => { const b = new Uint8Array(memory.buffer, frame >>> 0, n >>> 0).slice(); parentPort.postMessage({ frame: b }, [b.buffer]); },
    // a machine's 9P share (rt/microvm-x64/p9.c): each message answered by the main thread (web/p9.mjs), this worker waiting
    p9_open: (fids, n, msize) => parentPort.postMessage({ p9open: [fids >>> 0, n >>> 0, msize >>> 0] }),
    p9: (req, len, reply, cap) => {
      const w = workerData.p9Word; Atomics.store(w, 0, 0);
      parentPort.postMessage({ p9: [req >>> 0, len >>> 0, reply >>> 0, cap >>> 0] });
      while (Atomics.load(w, 0) === 0) Atomics.wait(w, 0, 0);
      return w[1];
    },
    exit: (code) => exit(code),
    ...imageFiles,
  };
  if (kernel) Object.assign(host, processImports(kernel, { pid, memory: () => memory, module, ask: (m) => parentPort.postMessage(m), end: () => process.exit(0),
    // where a program's module is: an app image's (its config), or beside the program in SW_ROOT
    program: (name) => {
      const p = name.replace(/^c:\//i, '');
      if (programs) return programs['/' + p] ? { blob: programs['/' + p] } : null;
      const f = path.join(dir, p + '.wasm'); return fs.existsSync(f) ? { file: f } : null;
    } }), pid === 1 ? { exit: host.exit } : {});
  const spawn = (arg) => {
    const t = Atomics.add(tids, 0, 1);
    new Worker(new URL(import.meta.url), { workerData: { t0, module, memory, dir, imageDir, folder, tids, tid: t, args, env, saves, stateSaves, store, start: arg }, resourceLimits: { stackSizeMb: STACK_MB } })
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
  const missing = { fn: null }; let lifted = 0, sideNames = [];
  if (machine) host.program_image = (addr, len, fns, n) => { const r = missing.fn ? missing.fn(addr, len, fns, n) : 0; lifted += r ? 1 : 0; return r; };
  // a snapshot (rt/microvm-x64/snapshot.c): the memory copied here, kept by the main thread (web/state.mjs)
  // (SW_SNAPSHOT_CHUNK=<KiB>: its chunks' size, a power of two from 4 to 64)
  const snap = machine ? snapshotter(memory, () => instance.exports, { chunk: env.SW_SNAPSHOT_CHUNK ? env.SW_SNAPSHOT_CHUNK * 1024 : CHUNK }) : null;
  if (machine) host.snapshot = (pc) => {
    if (lifted) { fs.writeSync(2, 'pisco: no snapshot: a program was lifted in this run (its module is not in the image)\n'); return 0; }
    if (workerData.snapFull && Atomics.exchange(workerData.snapFull, 0, 0)) snap.full();
    const s = snap.take(), stop = workerData.stopAfter && Atomics.load(workerData.stopAfter, 0);
    if (stop || !process.stderr.isTTY || env.SW_TRACE) fs.writeSync(2, `\r\npisco: snapshot at 0x${BigInt.asUintN(64, pc).toString(16)}: ${s.looked} of ${s.pages * 65536 / s.chunk} chunks looked at, ${s.chunks.length} copied${s.ram === null ? '' : ` (${s.ram} of RAM)`}, the machine waited ${s.ms.toFixed(1)} ms\r\n`);
    parentPort.postMessage({ snapshot: { pc: pc.toString(), screen, side: sideNames, ...s } }, [...s.chunks.map((c) => c.data.buffer), ...(s.scanned ? [s.scanned.buffer] : [])]);
    if (workerData.stopAfter && Atomics.load(workerData.stopAfter, 0)) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0);   // (the main thread ends the run once it is kept)
    return 1;
  };
  const instance = new WebAssembly.Instance(module, { env: { memory }, wasi_snapshot_preview1: wasi, wasi: { 'thread-spawn': spawn }, host });
  try {
    if (machine) {
      coEntry = WebAssembly.promising(instance.exports.rt_co_entry);
      // its programs in modules of their own: its image's (config.side), and SW_PROGRAMS's (<name>.wasm files here)
      for (const [n, digest] of Object.entries(side || {})) { loadSide(fs.readFileSync(path.join(imageDir, blobPath(digest))), instance, memory, n); sideNames.push(n); }
      for (const f of (env.SW_PROGRAMS || '').split(/\s+/).filter(Boolean)) {
        const bytes = drive ? drive.read(driveName(f, folder), 0, Infinity) : fs.readFileSync(path.resolve(f));
        const n = path.basename(f, '.wasm').replace(/[^A-Za-z0-9_]/g, '_').replace(/^(\d)/, '_$1'); loadSide(bytes, instance, memory, n); sideNames.push(n);
      }
      // a program met when it first runs: lifted then, from its image in memory (web/lift.mjs)
      missing.fn = programImage({ instance, memory, log: (m) => fs.writeSync(2, `pisco: ${m}\n`) });
      if (instance.exports.rt_snapshot_word) parentPort.postMessage({ snapshotWord: instance.exports.rt_snapshot_word() });
      if (restore) {
        // a snapshot goes on: its programs' modules loaded as they were (the same table slots and memory), then its memory
        if (restore.side.join() !== sideNames.join()) throw new Error(`the snapshot's programs (${restore.side}) are not this run's (${sideNames})`);
        restoreMemory(memory, restore.pages, restore.chunks, restore.chunk, instance.exports); restore.chunks = null; snap.restored(restore.chunk);
        if (restore.screen) fs.writeSync(1, Buffer.from(restore.screen.slice(-4096)));
        await WebAssembly.promising(instance.exports.rt_restore)(BigInt(restore.pc)); exit(0);
      }
      await WebAssembly.promising(instance.exports._start)(); exit(0);
    }
    else if (tid === 0 && mode === 'fork') { instance.exports.rt_fork_resume(); exit(0); }
    else if (tid === 0) { instance.exports._start(); exit(0); }
    else instance.exports.wasi_thread_start(tid, workerData.start);
  } catch (e) {
    fs.writeSync(2, String(e.stack || e) + "\n");   // (synchronously: a worker's console is flushed by the main thread, maybe too late)
    const at = instance.exports.rt_last_pc; // lifted with --trace-pc: the guest block last entered
    if (at) { const pc = new Uint32Array(memory.buffer, Number(at.value), 1)[0]; fs.writeSync(2, `pisco: the last guest block entered: 0x${pc.toString(16)}\n`); }
    exit(123);
  }
}
