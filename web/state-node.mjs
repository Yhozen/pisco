// SPDX-License-Identifier: GPL-2.0-or-later
// Node's side of an app's state file (web/state.mjs): loaded by web/run-node.mjs only when a run asks for it, with
// SW_STATE=<file>; a run without it imports nothing of this (tests/run.sh saves checks it).
//
//   SW_STATE=<file>        the state file, an AgentFS database (made when it is not there). An app's saves (rt/vfs.c's
//                          store) are kept in it, under /saves/<the app's name>/, instead of in SW_SAVES
//
// The AgentFS SDK (npm agentfs-sdk, on Turso's engine) is not in the repository: tools/setup-agentfs.sh installs it
// into out/npm (PISCO_NPM: another node_modules).
import fs from 'node:fs'; import path from 'node:path';
import { createHash } from 'node:crypto';
import { useBuffer, useSha256, readSaves, writeSave, removeSave, settled } from './state.mjs';
import { leave } from './leave.mjs';

const npm = process.env.PISCO_NPM || new URL('../out/npm/node_modules/', import.meta.url).href;
const STORE = 'pisco-store';   // (a BroadcastChannel: an app thread saved a file, the main thread writes it into the file)
const host = `node ${process.version} on ${process.platform}`;

// ---- the main thread: it holds the file ----
// { say, store, saves, app } -> what web/run-node.mjs uses: workerData for the first process, end(code)
export async function startState({ say, store, saves, app }) {
  const file = process.env.SW_STATE;
  let sdk;
  try { sdk = await import(npm + 'agentfs-sdk/dist/index_node.js'); }
  catch { say(`SW_STATE needs the AgentFS SDK, which is not in ${npm} (tools/setup-agentfs.sh)`); process.exit(2); }
  useBuffer((u8) => Buffer.from(u8.buffer, u8.byteOffset, u8.length));
  useSha256(async (b) => createHash('sha256').update(b).digest('hex'));
  fs.mkdirSync(path.dirname(path.resolve(file)), { recursive: true });
  const afs = await sdk.AgentFS.open({ path: path.resolve(file) });
  // the file whole, its log written into it (one file to copy), before the run ends; bounded: it can wait on a reader
  // that never comes, and the file is whole without it (its log is beside it)
  const checkpoint = () => Promise.race([afs.getDatabase().prepare('PRAGMA wal_checkpoint(TRUNCATE)').all().catch((e) => say(`state: ${e.message}`)), new Promise((r) => setTimeout(r, 3000))]);
  // an app's saves in the file instead of SW_SAVES: read now, written as the app saves (its thread waits until each
  // is in the file, so that what an app saves as it quits is kept)
  if (saves) say(`SW_STATE is given: the app's saves are in ${file}, not in SW_SAVES`);
  store.length = 0; store.push(...await readSaves(afs, app));
  new BroadcastChannel(STORE).onmessage = (e) => {
    const { save, remove, done } = e.data;
    (save ? writeSave(afs, app, save.name, save.data, host) : removeSave(afs, app, remove, host))
      .catch((err) => say(`state: ${save ? 'saving' : 'removing'} ${save?.name || remove}: ${err.message}`))
      .then(() => { Atomics.store(done, 0, 1); Atomics.notify(done, 0); });
  };
  return { workerData: { state: { saves: true } }, end: (code) => settled(afs).then(checkpoint).then(() => leave(code)) };
}

// ---- a worker: an app's saves handed to the main thread, which holds the file ----
// { memory, log } -> host functions; the thread waits until each save is written. close: the thread has ended (an open channel
// keeps its worker)
export function workerState({ memory, log }) {
  const bus = new BroadcastChannel(STORE);
  const toState = (m) => {
    const done = new Int32Array(new SharedArrayBuffer(4)); bus.postMessage({ ...m, done });
    if (Atomics.wait(done, 0, 0, 60000) === 'timed-out') log(`state: ${m.save?.name || m.remove} not written after 60 s`);
  };
  const text = (p, n) => Buffer.from(memory.buffer, p >>> 0, n >>> 0).toString();
  return { close: () => bus.close(), host: {
    store_save: (name, len, data, n) => toState({ save: { name: text(name, len), data: new Uint8Array(memory.buffer, data >>> 0, n).slice() } }),
    store_remove: (name, len) => toState({ remove: text(name, len) }),
  } };
}
