// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state in the page (web/state.mjs): an AgentFS database in OPFS, through agentfs-sdk on Turso's wasm build.
// web/browser/main.js imports this only with &state=<name> (or 1: the app's own name); without it the page fetches
// nothing of it. A machine's snapshots are kept in the file, and it goes on from the last one; an app that is not a
// machine keeps its saves (rt/vfs.c's store) there, in /saves/<the app's name>/, instead of OPFS's folder.
// The SDK and Turso's wasm build are one module, agentfs-browser.js (16 MB: tools/setup-agentfs.sh page), not in the
// repository: it is looked for at ../npm/agentfs-browser.js beside the player (tools/serve.mjs serves out/npm there;
// tools/web-export.mjs --state copies it), or at &agentfs=<url>. Where it is not, the player says so (`no-state`) and
// runs the app without a state file.
// Options: &state=<name> | 1 (the file: pisco-<name>.db in OPFS), &fresh=1 (a machine boots, whatever the file
//          holds), &at=<id> (it goes on from that snapshot), &autosave=<seconds> (a snapshot that often; none by
//          default; the newest &autosave_keep=<n>, 30, stay), &snapshot_on=<text> (a snapshot when the console prints
//          it). &fresh and &at are taken once: the address bar drops them, so that a reload goes on from the last.
// The player's messages for it (version 2, docs/player.md): it takes `snapshot`, `restore` and `snapshots`, and says
// `snapshot`, `restored`, `snapshots` and `no-state`.
import { snapshotter, restoreMemory, CHUNK, saveSnapshot, pruneSnapshots, loadSnapshot, listSnapshots, noteRestore, readJSON, readSaves, writeSave, removeSave, settled } from '../state.mjs';

const host = () => `${navigator.userAgentData?.brands?.find((b) => /Chrom/.test(b.brand))?.brand || 'a browser'} on ${navigator.userAgentData?.platform || navigator.platform || 'a page'}`;

// main.js: { q, image, module, app, log, tell, print } -> the state, or null (said: `no-state`)
export async function openState({ q, image, module, app, log, tell, print }) {
  const exports = WebAssembly.Module.exports(module).map((e) => e.name);
  const machine = exports.includes('rt_co_entry'), snapshots = exports.includes('rt_snapshot_word');
  const no = (why) => { log(`state: ${why}: this run keeps no state file`); tell('no-state', { why }); return null; };
  if (machine && !snapshots) return no('this machine\'s module takes no snapshots (built before them)');
  const url = q.get('agentfs') ? new URL(q.get('agentfs'), location.href).href : new URL('../npm/agentfs-browser.js', import.meta.url).href;
  let lib; try { lib = await import(url); } catch (e) { return no(`the AgentFS bundle is not served here (${url}: ${e.message})`); }
  const given = q.get('state'), name = given && given !== '1' ? given : app, file = `pisco-${name}.db`;
  const db = await lib.connect(file); await db.exec('PRAGMA cache_size=-65536').catch(() => {});   // (a 64 MiB page cache: a snapshot written through a smaller one takes twice as long)
  const afs = await lib.AgentFS.openWith(db);
  const u = new URL(location.href), fresh = q.get('fresh') === '1', at = q.get('at');
  u.searchParams.delete('fresh'); u.searchParams.delete('at'); history.replaceState(null, '', u.href);   // (a reload goes on from the last)
  const say = (s) => log(`state: ${s}`);
  let saving = Promise.resolve();

  if (!machine) {
    // an app's saves: read now, written as the app saves (main.js's persist, in order)
    return {
      file, saves: true,
      readSaves: async () => { const s = await readSaves(afs, app); if (s.length) say(`${s.length} file(s) of ${app} from ${file}`); return s; },
      persist: async (m) => {
        if (m.save) { await writeSave(afs, app, m.save.name, m.save.data, host()); say(`saved ${m.save.name} (${m.save.data.length} bytes) in ${file}`); tell('save', { name: m.save.name, bytes: m.save.data.length, where: 'state' }); }
        else { await removeSave(afs, app, m.remove, host()); say(`removed ${m.remove} from ${file}`); }
      },
      bus() {}, message() {}, command: (m) => tell('no-state', { why: `${app} is not a machine: it has no snapshots`, asked: m.type }),
      settled: () => settled(afs).then(() => db.exec('PRAGMA wal_checkpoint(TRUNCATE)')).catch(() => {}),
    };
  }

  // a machine: where it goes on from
  let restore = null, parent = null;
  if (!fresh) {
    const t = performance.now(), got = await loadSnapshot(afs, at, { log: say });
    if (got) {
      const m = got.manifest, mine = await readJSON(afs, '/machine/image.json');
      if (image && mine && mine.digest !== image.digest) return no(`${file} is the state of another image (${mine.digest}): &fresh=1 boots this one`);
      restore = { pc: m.pc, pages: m.pages, chunk: m.chunk, chunks: got.chunks, side: m.side, id: m.id, screen: m.screen || '', t };
      await noteRestore(afs, m.id, host()); parent = m.id;
    }
  }
  const snapFull = new Int32Array(new SharedArrayBuffer(4));   // 1: the next snapshot looks at all the memory
  const bases = new Map(restore ? [[0, restore.id]] : []);
  let memory = null, snapWord = 0, consoleAt = 0, wantedBy = null, screen = restore?.screen || '', snapshotOn = q.get('snapshot_on');
  const request = (by) => {
    if (!snapWord || !memory || (by === 'auto' && wantedBy)) return false;
    if (wantedBy !== 'you') wantedBy = by;
    Atomics.store(new Int32Array(memory.buffer, snapWord, 1), 0, 1);
    if (consoleAt) Atomics.notify(new Int32Array(memory.buffer, consoleAt, 1), 0);   // (a halted machine wakes, as for a key)
    return true;
  };
  const autosave = +(q.get('autosave') || 0), keepAuto = Math.max(1, +(q.get('autosave_keep') || 30));
  if (autosave > 0) setInterval(() => { if (!document.hidden) request('auto'); }, autosave * 1000);
  const keep = (s) => { saving = saving.then(async () => {
    const auto = wantedBy === 'auto'; wantedBy = null;
    try {
      const id = await saveSnapshot(afs, { ...s, screen, auto, parent, host: host(), image: image ? { digest: image.digest, name: image.settings.name } : null }, { log: say, bases });
      parent = id;
      if (auto) await pruneSnapshots(afs, { keep: keepAuto, log: say });
      await db.exec('PRAGMA wal_checkpoint(TRUNCATE)').catch(() => {});
      tell('snapshot', { id, chunks: s.chunks.length, ms: Math.round(s.ms * 10) / 10, auto });
    } catch (e) { say(`snapshot: ${e.message}`); if (e.base) Atomics.store(snapFull, 0, 1); }
  }); };
  const list = async () => ({ head: (await afs.kv.get('machine:head')) || null, list: (await listSnapshots(afs)).map(({ id, parent: p, created, host: h, auto }) => ({ id, parent: p, created, host: h, auto })) });
  if (restore) { if (restore.screen) print(restore.screen.slice(-4096)); say(`going on from snapshot ${restore.id}`); }
  return {
    file, saves: false, restore,
    // the first process's: what its worker needs to take and keep snapshots (worker.js)
    worker: (mem) => { memory = mem; return { state: { restore, snapFull } }; },
    // what the app's workers say to the page: what the console prints (kept with a snapshot; &snapshot_on's text), where its ring is
    bus(m) {
      if (m.console !== undefined) consoleAt = m.console;
      if (m.out !== undefined) { screen = (screen + m.out).slice(-65536); if (snapshotOn && screen.includes(snapshotOn) && request('you')) snapshotOn = null; }
    },
    // the machine's worker
    message(m) {
      if (m.snapshotWord !== undefined) snapWord = m.snapshotWord;
      if (m.snapshotRefused) { say(`no snapshot: ${m.snapshotRefused}`); wantedBy = null; tell('no-state', { why: m.snapshotRefused, asked: 'snapshot' }); }
      if (m.restored !== undefined) { const ms = Math.round(performance.now() - restore.t); say(`snapshot ${m.restored} goes on, ${ms} ms after it was read`); tell('restored', { id: m.restored, ms }); }
      if (m.snapshot) { say(m.line); keep(m.snapshot); }
    },
    // the page around's (player version 2)
    command(m) {
      if (m.type === 'snapshot') { if (!request('you')) tell('no-state', { why: 'the machine is not running yet', asked: 'snapshot' }); }
      else if (m.type === 'snapshots') list().then((l) => tell('snapshots', l));
      else if (m.type === 'restore') return { reload: m.id ? { at: String(m.id) } : { fresh: '1' } };
    },
    settled: () => saving.then(() => settled(afs)).then(() => db.exec('PRAGMA wal_checkpoint(TRUNCATE)')).catch(() => {}),
  };
}

// ---- the machine's worker (worker.js): its snapshots taken there (the machine waits in host_snapshot while its
// memory is copied), a snapshot's memory put back there before the CPU goes on. As web/state-node.mjs's workerState ----
export function workerState({ memory, state, post, exports, lifted }) {
  const snap = snapshotter(memory, exports, { chunk: CHUNK });
  let side = [];
  return {
    snapshot(pc) {
      if (lifted()) { post({ snapshotRefused: 'a program lifted ahead of time was loaded in this run (its module is not kept with a snapshot)' }); return 0; }
      if (Atomics.exchange(state.snapFull, 0, 0)) snap.full();
      const s = snap.take();
      const line = `snapshot at 0x${BigInt.asUintN(64, pc).toString(16)}: ${s.looked} of ${s.pages * 65536 / s.chunk} chunks looked at, ${s.chunks.length} copied${s.ram === null ? '' : ` (${s.ram} of RAM)`}, the machine waited ${s.ms.toFixed(1)} ms`;
      post({ line, snapshot: { pc: pc.toString(), side, ...s } }, [...s.chunks.map((c) => c.data.buffer), ...(s.scanned ? [s.scanned.buffer] : [])]);
      return 1;
    },
    // null when this run boots; else the promise of the CPU going on where the snapshot was
    restore(instance, names) {
      side = names;
      post({ snapshotWord: instance.exports.rt_snapshot_word() });
      const r = state.restore; if (!r) return null;
      if (r.side.join() !== names.join()) return Promise.reject(new Error(`the snapshot's programs (${r.side}) are not this run's (${names})`));
      restoreMemory(memory, r.pages, r.chunks, r.chunk, instance.exports); r.chunks = null; snap.restored(r.chunk);
      post({ restored: r.id });
      return WebAssembly.promising(instance.exports.rt_restore)(BigInt(r.pc));
    },
  };
}
