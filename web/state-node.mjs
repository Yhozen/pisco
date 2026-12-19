// SPDX-License-Identifier: GPL-2.0-or-later
// Node's side of an app's state file (web/state.mjs): loaded by web/run-node.mjs only when a run asks for it, with
// SW_STATE=<file> or SW_9P=<folder>; a run without them imports nothing of this (tests/run.sh microvm checks it).
//
//   SW_STATE=<file>        the state file, an AgentFS database (made when it is not there). An app's saves (rt/vfs.c's
//                          store) are kept in it, under /saves/<the app's name>/, instead of in SW_SAVES. A machine
//                          (rt/microvm-x64/snapshot.c) goes on from its last snapshot when it has one; Ctrl-] in a
//                          terminal takes one and ends the run
//   SW_SNAPSHOT_ON=<text>  a snapshot when the console prints that text, then the end of the run
//   SW_SNAPSHOT_AT=<id>    go on from that snapshot instead of the last
//   SW_FRESH=1             boot, whatever the file holds
//   SW_AUTOSAVE=<seconds>  a snapshot every so often while the machine runs; the newest SW_AUTOSAVE_KEEP (30) stay
//   SW_SNAPSHOT_CHUNK=<KiB>  its chunks' size, a power of two from 4 to 64 (default 16)
//   SW_9P=<folder>         that folder of the state file is the guest's too: a virtio-9p share (web/p9.mjs)
//
// The AgentFS SDK (npm agentfs-sdk, on Turso's engine) is not in the repository: tools/setup-agentfs.sh installs it
// into out/npm (PISCO_NPM: another node_modules).
import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib';
import { createHash } from 'node:crypto';
import { snapshotter, restoreMemory, saveSnapshot, pruneSnapshots, loadSnapshot, noteRestore, readJSON, useBuffer, useGzip, useSha256, CHUNK, readSaves, writeSave, removeSave, settled } from './state.mjs';
import { createP9Server, shareRoot } from './p9.mjs';
import { leave } from './leave.mjs';

const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const STORE = 'pisco-store';   // (a BroadcastChannel: an app thread saved a file, the main thread writes it into the file)
const toBuffer = (u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length);
const host = `node ${process.version} on ${process.platform}`;

// ---- the main thread: it holds the file ----
// { env, say, image, module, memory, store, saves, app } -> what web/run-node.mjs calls: workerData for the first
// process, message(m, worker) for what its workers post, console(addr), interrupt() (Ctrl-]), end(code)
export async function startState({ env, say, image, module, memory, store, saves, app }) {
  const file = process.env.SW_STATE || null, share = env.SW_9P && env.SW_9P !== '0' ? env.SW_9P : null;
  if (share && !file) { say('SW_9P shares a folder of the state file: it needs SW_STATE'); process.exit(2); }
  if (!file) return null;
  let sdk;
  try { sdk = await import(npm + 'agentfs-sdk/dist/index_node.js'); }
  catch { say(`SW_STATE needs the AgentFS SDK, which is not in ${npm} (tools/setup-agentfs.sh)`); process.exit(2); }
  useBuffer(toBuffer);
  useGzip((b) => new Uint8Array(zlib.gzipSync(b)), (b) => new Uint8Array(zlib.gunzipSync(b)));
  useSha256(async (b) => createHash('sha256').update(b).digest('hex'));
  if (path.dirname(path.resolve(file))) fs.mkdirSync(path.dirname(path.resolve(file)), { recursive: true });
  const afs = await sdk.AgentFS.open({ path: path.resolve(file) });
  const snapshots = WebAssembly.Module.exports(module).some((e) => e.name === 'rt_snapshot_word');   // a machine's
  let saving = Promise.resolve();   // (a snapshot or a 9P message being written: the run ends after them)
  // the file whole, its log written into it (one file to copy), before the run ends; bounded: it can wait on a reader
  // that never comes, and the file is whole without it (its log is beside it)
  const checkpoint = () => Promise.race([afs.getDatabase().prepare('PRAGMA wal_checkpoint(TRUNCATE)').all().catch((e) => say(`state: ${e.message}`)), new Promise((r) => setTimeout(r, 3000))]);
  const end = (code) => saving.then(() => settled(afs)).then(checkpoint).then(() => leave(code));

  // an app's saves in the file instead of SW_SAVES: read now, written as the app saves (its thread waits until each
  // is in the file, so that what an app saves as it quits is kept)
  if (!snapshots) {
    if (saves) say(`SW_STATE is given: the app's saves are in ${file}, not in SW_SAVES`);
    store.length = 0; store.push(...await readSaves(afs, app));
    new BroadcastChannel(STORE).onmessage = (e) => {
      const { save, remove, done } = e.data;
      (save ? writeSave(afs, app, save.name, save.data, host) : removeSave(afs, app, remove, host))
        .catch((err) => say(`state: ${save ? 'saving' : 'removing'} ${save?.name || remove}: ${err.message}`))
        .then(() => { Atomics.store(done, 0, 1); Atomics.notify(done, 0); });
    };
    return { workerData: { state: { saves: true } }, message() {}, console() {}, interrupt: () => false, end };
  }

  // a machine: where it goes on from, and its snapshots
  let restore = null, parent = null;
  if (process.env.SW_FRESH !== '1') {
    const got = await loadSnapshot(afs, process.env.SW_SNAPSHOT_AT || null, { log: say });
    if (got) {
      const m = got.manifest;
      if (image && (await readJSON(afs, '/machine/image.json'))?.digest !== image.digest) { say(`${file} is the state of another image: SW_FRESH=1 boots this one`); process.exit(2); }
      restore = { pc: m.pc, pages: m.pages, chunk: m.chunk, chunks: got.chunks, screen: m.screen, side: m.side, id: m.id };
      await noteRestore(afs, m.id, host); parent = m.id;
    }
  }
  // SW_9P: a folder of the file shared with the guest (rt/microvm-x64/p9.c, web/p9.mjs), served on this thread while
  // the machine's worker waits (p9Word: 0 waiting, 1 answered; then the answer's length)
  const p9 = share ? createP9Server({ db: afs.getDatabase(), root: await shareRoot(afs, share), toBuffer, log: say }) : null;
  const p9Word = new Int32Array(new SharedArrayBuffer(8));
  const p9Answer = (len) => { p9Word[1] = len; Atomics.store(p9Word, 0, 1); Atomics.notify(p9Word, 0); };
  const stopAfter = new Int32Array(new SharedArrayBuffer(4));   // 1: the machine waits after its snapshot, and the run ends once it is kept
  const snapFull = new Int32Array(new SharedArrayBuffer(4));    // 1: the next snapshot looks at all the memory
  const autosave = +(process.env.SW_AUTOSAVE || 0), autoKeep = Math.max(1, +(process.env.SW_AUTOSAVE_KEEP || 30));
  const bases = new Map(restore ? [[0, restore.id]] : []);   // (each snapshot of this run's seq -> its id: what the next adds to)
  let machine = null, snapWord = 0, consoleRing = 0, wantedBy = null, pending = 0;
  const take = (thenExit, by = 'you') => {
    if (!machine || !snapWord) return false;
    if (thenExit) Atomics.store(stopAfter, 0, 1);
    if (wantedBy !== 'you') wantedBy = by;
    Atomics.store(new Int32Array(memory.buffer, snapWord, 1), 0, 1);
    if (consoleRing) Atomics.notify(new Int32Array(memory.buffer, consoleRing, 1), 0);   // (a halted machine wakes, as for a key)
    return true;
  };
  const quiet = (s) => { if (!process.stderr.isTTY || env.SW_TRACE) say(s); };   // (an autosave says nothing into a terminal)
  const keep = async (s) => {
    try {
      parent = await saveSnapshot(afs, { ...s, parent, host, image: image ? { digest: image.digest, name: image.config.name } : null }, { log: s.auto ? quiet : say, bases });
      if (s.auto) await pruneSnapshots(afs, { keep: autoKeep, log: quiet });
    } catch (e) { say(`snapshot: ${e.message}`); if (e.base) Atomics.store(snapFull, 0, 1); }
    if (Atomics.load(stopAfter, 0)) { if (process.stdin.isTTY) process.stdin.setRawMode(false); say(`the machine's state is in ${file}: SW_STATE=${file} goes on from it`); await checkpoint(); leave(0); }
  };
  if (autosave > 0) setInterval(() => { if (!wantedBy && !pending && !Atomics.load(stopAfter, 0)) take(false, 'auto'); }, autosave * 1000).unref();
  return {
    workerData: { state: { restore, stopAfter, snapFull, p9Word, snapshotOn: process.env.SW_SNAPSHOT_ON || null } },
    message(m, w) {
      if (m.snapshotWord !== undefined) { snapWord = m.snapshotWord; machine = w; }
      if (m.snapshot) { const s = m.snapshot; s.auto = wantedBy === 'auto'; wantedBy = null; pending++; saving = saving.then(() => keep(s)).finally(() => pending--); }
      if (m.snapshotWanted) take(true);
      if (m.p9open) { if (!p9) { say('this machine has a 9P share (SW_9P when it booted): SW_9P=<folder> gives it one'); process.exit(2); } saving = saving.then(() => p9.open(memory, ...m.p9open)).catch((e) => say(`9p: ${e.message}`)); }
      if (m.p9) saving = saving.then(() => p9.handle(memory, ...m.p9)).then(p9Answer, (e) => { say(`9p: ${e.stack || e}`); p9Answer(0); });
    },
    console(addr) { consoleRing = addr; },
    // Ctrl-] in a terminal: a snapshot, then the end of the run
    interrupt() { if (!take(true)) return false; fs.writeSync(2, '\r\npisco: a snapshot...\r\n'); return true; },
    end,
  };
}

// ---- a worker: the machine's side of a snapshot, a 9P message handed to the main thread, an app's saves ----
// { memory, env, state (workerData.state), post (to the main thread), log } -> host functions, seen(bytes) for what
// the console prints, machine(host, exports) once the instance's imports are being made, restore(instance, side)
export function workerState({ memory, env, state, post, log }) {
  const out = { host: {} };
  if (state.saves) {
    // to the main thread, which holds the file; this thread waits until it is written
    const bus = new BroadcastChannel(STORE);
    const toState = (m) => {
      const done = new Int32Array(new SharedArrayBuffer(4)); bus.postMessage({ ...m, done });
      if (Atomics.wait(done, 0, 0, 60000) === 'timed-out') log(`state: ${m.save?.name || m.remove} not written after 60 s`);
    };
    const text = (p, n) => Buffer.from(memory.buffer, p >>> 0, n >>> 0).toString();
    out.host.store_save = (name, len, data, n) => toState({ save: { name: text(name, len), data: new Uint8Array(memory.buffer, data >>> 0, n).slice() } });
    out.host.store_remove = (name, len) => toState({ remove: text(name, len) });
    return out;
  }
  // the console's last output: kept with a snapshot, shown again where it goes on; SW_SNAPSHOT_ON's text looked for in it
  let screen = state.restore?.screen || '', snapshotOn = state.snapshotOn; const dec = new TextDecoder();
  out.seen = (b) => { screen = (screen + dec.decode(b, { stream: true })).slice(-65536); if (snapshotOn && screen.includes(snapshotOn)) { post({ snapshotWanted: true }); snapshotOn = null; } };
  let lifted = 0;
  out.machine = (host, exports) => {
    const lift = host.program_image;
    host.program_image = (...a) => { const r = lift(...a); lifted += r ? 1 : 0; return r; };
    const snap = snapshotter(memory, exports, { chunk: env.SW_SNAPSHOT_CHUNK ? env.SW_SNAPSHOT_CHUNK * 1024 : CHUNK });
    out.snap = snap;
    host.snapshot = (pc) => {
      if (lifted) { log('no snapshot: a program was lifted in this run (its module is not in the image)'); return 0; }
      if (Atomics.exchange(state.snapFull, 0, 0)) snap.full();
      const s = snap.take(), stop = Atomics.load(state.stopAfter, 0);
      if (stop || !process.stderr.isTTY || env.SW_TRACE) fs.writeSync(2, `\r\npisco: snapshot at 0x${BigInt.asUintN(64, pc).toString(16)}: ${s.looked} of ${s.pages * 65536 / s.chunk} chunks looked at, ${s.chunks.length} copied${s.ram === null ? '' : ` (${s.ram} of RAM)`}, the machine waited ${s.ms.toFixed(1)} ms\r\n`);
      post({ snapshot: { pc: pc.toString(), screen, side: out.side || [], ...s } }, [...s.chunks.map((c) => c.data.buffer), ...(s.scanned ? [s.scanned.buffer] : [])]);
      if (Atomics.load(state.stopAfter, 0)) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0);   // (the main thread ends the run once it is kept)
      return 1;
    };
    // the 9P share (rt/microvm-x64/p9.c): each message answered by the main thread (web/p9.mjs), this worker waiting
    host.p9_open = (fids, n, msize) => post({ p9open: [fids >>> 0, n >>> 0, msize >>> 0] });
    host.p9 = (req, len, reply, cap) => {
      const w = state.p9Word; Atomics.store(w, 0, 0);
      post({ p9: [req >>> 0, len >>> 0, reply >>> 0, cap >>> 0] });
      while (Atomics.load(w, 0) === 0) Atomics.wait(w, 0, 0);
      return w[1];
    };
  };
  // a snapshot goes on: its programs' modules were loaded as they were (the same table slots and memory), then its
  // memory is put back and the CPU goes on where it was. null when this run boots
  out.restore = (instance, side) => {
    out.side = side;
    if (instance.exports.rt_snapshot_word) post({ snapshotWord: instance.exports.rt_snapshot_word() });
    const r = state.restore; if (!r) return null;
    if (r.side.join() !== side.join()) throw new Error(`the snapshot's programs (${r.side}) are not this run's (${side})`);
    restoreMemory(memory, r.pages, r.chunks, r.chunk, instance.exports); r.chunks = null; out.snap.restored(r.chunk);
    if (r.screen) fs.writeSync(1, Buffer.from(r.screen.slice(-4096)));
    return WebAssembly.promising(instance.exports.rt_restore)(BigInt(r.pc));
  };
  return out;
}
