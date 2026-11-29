// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state as one file: an AgentFS database (https://github.com/tursodatabase/agentfs, MIT: a file system, a
// key-value store and a log of calls, in one SQLite file). Either host keeps it: Node in a file of this machine
// (agentfs-sdk on Turso's engine), the page in OPFS (agentfs-sdk on Turso's wasm build), and the same file goes from
// one to the other, or through Turso's cloud. What is in it, all of it readable with AgentFS's own tools:
//
//   /machine/image.json             the image the machine runs (its manifest's digest): a snapshot goes on only in it
//   /machine/snapshots/<id>.json    a snapshot: where the CPU goes on (pc), the memory's size, its chunks by hash (their
//                                   size, `chunk`: 64 KiB in S0's files, which do not say; the chunks of zeros left
//                                   out), the console's last screen, its programs' modules in the order they were
//                                   loaded, which host and device took it and when, whether it was an autosave, its
//                                   parent (the snapshots are a tree: its leaves are the branches, listBranches)
//   /machine/chunks/<sha256>        a chunk of memory, gzipped: kept once however many snapshots hold it
//   kv machine:head:<device>        where each device last was (a snapshot it took or went on from)
//   kv machine:head                 the last snapshot taken (S0's files have only this one)
//   /saves/<app>/<mount>/<path>     what an app keeps between runs (rt/vfs.c's store: "pls" is S:\, "game" a desktop
//                                   app's own folder), by the app's name: any build of it finds them, another app has
//                                   its own folder, and a machine's snapshots can share the file
//   tool_calls                      every snapshot and every restore, every save and removal, by which host
// Every row is numbered so that two devices' replicas of one file can both write and push it (writer, below).
//
// The machine's side (rt/microvm-x64/snapshot.c): all it is is in the module's memory at the points it snapshots at,
// and it marks the pages of its RAM written since the last snapshot, so that the next copies only those chunks.
export const CHUNK_S0 = 65536;   // the chunks of a manifest that does not say
export const CHUNK = 16384;      // a new snapshot's (docs/linux.md#snapshots-smaller-and-in-the-background: why)

const hex = (b) => [...new Uint8Array(b)].map((x) => x.toString(16).padStart(2, '0')).join('');
let hash = async (bytes) => hex(await crypto.subtle.digest('SHA-256', bytes));
export const sha256 = (bytes) => hash(bytes);
// (a host's own sha256: Node's node:crypto)
export function useSha256(f) { hash = f; }
// (the stream's writer and reader themselves: through a Blob and a Response it is twice as slow)
async function pipe(bytes, stream) {
  const w = stream.writable.getWriter(); w.write(bytes); w.close();
  const parts = []; let n = 0; for (const r = stream.readable.getReader(); ;) { const { done, value } = await r.read(); if (done) break; parts.push(value); n += value.length; }
  const out = new Uint8Array(n); let at = 0; for (const b of parts) { out.set(b, at); at += b.length; } return out;
}
// f over a list, so many at a time (thousands of streams at once are slower than a few)
const eachOf = async (list, f, at = 8) => { const out = new Array(list.length); let next = 0; await Promise.all(Array.from({ length: at }, async () => { while (next < list.length) { const i = next++; out[i] = await f(list[i]); } })); return out; };
let gzip = (bytes) => pipe(bytes, new CompressionStream('gzip'));
let gunzip = (bytes) => pipe(bytes, new DecompressionStream('gzip'));
// (a host's own gzip, faster than the streams: Node's zlib takes a fifth of their time for a chunk)
export function useGzip(z, unz) { gzip = async (b) => z(b); gunzip = async (b) => unz(b); }

// The machine's side of a snapshot, in the thread the machine runs in: the memory's chunks that are not all zeros,
// copied (synchronously: the machine waits in host_snapshot while this runs). The first snapshot looks at all the
// memory; each after it at what the runtime says may have changed (rt_snapshot_plan: the chunks with a page of RAM
// written since, and the runtime's own memory), the rest being as in the one before (`base`: its seq, or 0 for the
// snapshot this run went on from). full(): the next one looks at all of it again
export function snapshotter(memory, exports, { chunk = CHUNK } = {}) {
  let seq = 0, base = -1;
  return {
    restored(manifestChunk) { base = (manifestChunk || CHUNK_S0) === chunk ? 0 : -1; },
    full() { base = -1; },
    take() {
      const t = performance.now(), ex = exports();
      const plan = ex.rt_snapshot_plan ? ex.rt_snapshot_plan(chunk, base < 0 ? 1 : 0) : 0;
      const buf = memory.buffer, n = buf.byteLength / chunk, chunks = [];
      let map = null;
      if (plan) { map = new Uint8Array(buf, plan, n).slice(); for (let i = 0; i < n; i++) if (map[i] === 2) chunks.push({ index: i, data: new Uint8Array(buf, i * chunk, chunk).slice() }); }
      else {
        const w = new Int32Array(buf), per = chunk / 4;
        for (let i = 0; i < n; i++) { let k = i * per; const e = k + per; while (k < e && w[k] === 0) k++; if (k < e) chunks.push({ index: i, data: new Uint8Array(buf, i * chunk, chunk).slice() }); }
      }
      const ms = performance.now() - t, [r0, r1] = ex.rt_snapshot_ram ? (([a, p]) => [a, a + p * 4096])(new Uint32Array(memory.buffer, ex.rt_snapshot_ram(), 2)) : [0, 0];
      const s = { seq: ++seq, base: map && base >= 0 ? base : -1, pages: buf.byteLength / 65536, chunk, chunks, scanned: map && base >= 0 ? map : null,
        looked: map ? map.reduce((a, v) => a + (v !== 0), 0) : n, ms,
        // (of the chunks copied, how many are the guest's RAM, the rest being the runtime's)
        ram: r0 ? chunks.reduce((a, c) => a + (c.index * chunk >= r0 && c.index * chunk < r1), 0) : null };
      base = s.seq;
      return s;
    },
  };
}
// a snapshot's memory into a new instance's (it grows to the snapshot's size; what the snapshot does not hold is zeros).
// What the instance has written before (its data, its programs' modules) is zeroed where the snapshot has nothing:
// with the runtime's plan (exports.rt_snapshot_plan), only the chunks that are not zeros, so that the pages of a fresh
// memory nobody has touched are not touched now (a fill of all of it costs as much as the snapshot's own chunks)
export function restoreMemory(memory, pages, chunks, chunk = CHUNK_S0, exports = null) {
  const at = exports?.rt_snapshot_plan && chunk >= 4096 && chunk <= 65536 ? exports.rt_snapshot_plan(chunk, 1) : 0;   // (it may grow the memory)
  const have = memory.buffer.byteLength / 65536, n = have * 65536 / chunk, map = at ? new Uint8Array(memory.buffer, at, n).slice() : null;
  if (pages > have) memory.grow(pages - have);
  const u8 = new Uint8Array(memory.buffer);
  if (map) { const held = new Uint8Array(n); for (const [i] of chunks) if (i < n) held[i] = 1; for (let i = 0; i < n; i++) if (map[i] === 2 && !held[i]) u8.fill(0, i * chunk, (i + 1) * chunk); }
  else u8.fill(0, 0, have * 65536);   // (what it grew by is zeros already)
  for (const [index, data] of chunks) u8.set(data, index * chunk);
}

const enc = new TextEncoder(), dec = new TextDecoder();
const exists = async (afs, p) => { try { await afs.fs.access(p); return true; } catch { return false; } };
export async function readJSON(afs, p) { try { return JSON.parse(dec.decode(await afs.fs.readFile(p))); } catch { return null; } }
let toBuffer = (u8) => u8;   // (Node's SDK wants a Buffer: state.mjs's caller says how to make one, useBuffer)
export function useBuffer(from) { toBuffer = from; }

// A database of Turso's sync builds (@tursodatabase/sync in Node, sync-wasm in the page), made one agentfs-sdk can use:
// their prepare() returns a promise (a remote write may need one), the SDK's callers want the statement itself. With
// remote writes off, the statement is the local one, which their base class gives without a promise
// a sync server's URL as Turso's clients want it: they add /v2/pipeline and /pull-updates to it as it is, so no slash
// at its end (libsql:// they make https:// themselves)
export const syncUrl = (u) => u.replace(/\/+$/, '');
export function forAgentFS(db) {
  if (typeof db.push !== 'function') return db;
  const prepare = Object.getPrototypeOf(Object.getPrototypeOf(db)).prepare;
  return new Proxy(db, { get: (t, k) => (k === 'prepare' ? (sql) => prepare.call(t, sql) : typeof t[k] === 'function' ? t[k].bind(t) : t[k]) });
}

// Rows two devices can both write. Turso's sync pushes each changed row as an upsert by its primary key, and the last
// push wins (docs/research/state-sync.md). AgentFS numbers inodes, directory entries and log rows by AUTOINCREMENT, so
// two replicas that go on from the same file number their new rows alike, and one device's push overwrites the
// other's: a chunk file's name over another chunk's data. So every row written here is numbered by what it is: a
// file's inode (and its directory entry) by the hash of its path, the same on every device for the same file, and
// different for different files; a log row by a random number. Both are in [2^52, 2^52 + 2^51): above any number
// AgentFS gives itself in a file of this size, exact in JavaScript's numbers (which the SDK reads them as), and with
// 2^51 left above them for the numbers AUTOINCREMENT gives after them (the largest used, plus one). An app's saves
// are written here too (writeSave). (Anything else that writes AgentFS rows through the SDK on two replicas, a file
// of the guest's say, collides as S0's chunks did.)
const SPACE = 2 ** 52, SPAN = 2 ** 51;
const rowId = async (key) => SPACE + (parseInt((await sha256(enc.encode(key))).slice(0, 13), 16) % SPAN);
const randomId = () => SPACE + Number(crypto.getRandomValues(new BigUint64Array(1))[0] >> 13n);
const FILE_MODE = 0o100644, DIR_MODE = 0o040755, ROOT = 1;
// a number for what is at a path, free in its table (fs_inode's ino, or fs_dentry's id): the hash of the path, or of
// `<path>#<k>` when that one is taken, as writer numbers its files (web/p9.mjs numbers the guest's files so)
export async function freeRowId(db, path, table = 'fs_inode', column = 'ino') {
  const taken = db.prepare(`SELECT 1 AS one FROM ${table} WHERE ${column} = ?`);
  let id = await rowId(path); for (let k = 1; await taken.get(id); k++) id = await rowId(`${path}#${k}`);
  return id;
}
async function insertRows(db, head, row, rows, per = 64) {
  const stmt = new Map();
  for (let i = 0; i < rows.length; i += per) {
    const part = rows.slice(i, i + per);
    if (!stmt.has(part.length)) stmt.set(part.length, db.prepare(head + Array(part.length).fill(row).join(', ')));
    await stmt.get(part.length).run(...part.flat());
  }
}
async function writer(afs) {
  const db = afs.getDatabase(), now = Math.floor(Date.now() / 1000);
  const size = +((await db.prepare("SELECT value FROM fs_config WHERE key = 'chunk_size'").get())?.value || 4096);
  const find = db.prepare('SELECT ino FROM fs_dentry WHERE parent_ino = ? AND name = ?');
  const taken = db.prepare('SELECT ino FROM fs_inode WHERE ino = ?');
  const inode = db.prepare('INSERT INTO fs_inode (ino, mode, nlink, uid, gid, size, atime, mtime, ctime) VALUES (?, ?, 1, 0, 0, ?, ?, ?, ?)');
  const dentry = db.prepare('INSERT INTO fs_dentry (id, name, parent_ino, ino) VALUES (?, ?, ?, ?)');
  const data = db.prepare('INSERT INTO fs_data (ino, chunk_index, data) VALUES (?, ?, ?)');
  const dirs = new Map([['', ROOT]]);
  // parent/name, a folder (no bytes) or a file: its inode. One that is there already is kept as it is
  const put = async (parent, path, bytes) => {
    const name = path.slice(path.lastIndexOf('/') + 1), had = await find.get(parent, name);
    if (had) return Number(had.ino);
    let ino = await rowId(path); for (let k = 1; await taken.get(ino); k++) ino = await rowId(`${path}#${k}`);
    await inode.run(ino, bytes ? FILE_MODE : DIR_MODE, bytes ? bytes.length : 0, now, now, now);
    await dentry.run(ino, name, parent, ino);
    if (bytes) for (let k = 0, at = 0; at < bytes.length; k++, at += size) await data.run(ino, k, toBuffer(bytes.subarray(at, Math.min(at + size, bytes.length))));
    return ino;
  };
  const dir = async (path) => {
    if (!dirs.has(path)) dirs.set(path, await put(await dir(path.slice(0, path.lastIndexOf('/'))), path, null));
    return dirs.get(path);
  };
  // new files of one folder, many rows a statement: through Turso's wasm build each statement is a round trip to
  // its worker, and a snapshot is thousands of rows. Their numbers as put's (by path), those taken looked up at once
  const files = async (folder, list) => {
    if (!list.length) return;
    const parent = await dir(folder), had = new Set();
    for (let i = 0; i < list.length; i += 256) {
      const part = list.slice(i, i + 256);
      for (const r of await db.prepare(`SELECT name FROM fs_dentry WHERE parent_ino = ? AND name IN (${part.map(() => '?').join(', ')})`).all(parent, ...part.map(([n]) => n))) had.add(r.name);
    }
    const fresh = list.filter(([n]) => !had.has(n)), inos = await eachOf(fresh, ([n]) => rowId(`${folder}/${n}`), 32), clash = new Set();
    for (let i = 0; i < inos.length; i += 256) {
      const part = inos.slice(i, i + 256);
      for (const r of await db.prepare(`SELECT ino FROM fs_inode WHERE ino IN (${part.map(() => '?').join(', ')})`).all(...part)) clash.add(Number(r.ino));
    }
    const inodes = [], dentries = [], rows = [], mine = new Set();
    for (let k = 0; k < fresh.length; k++) {
      const [name, bytes] = fresh[k]; let ino = inos[k];
      for (let j = 1; clash.has(ino) || mine.has(ino); j++) { ino = await rowId(`${folder}/${name}#${j}`); if (await taken.get(ino)) clash.add(ino); }
      mine.add(ino); inodes.push([ino, FILE_MODE, bytes.length, now, now, now]); dentries.push([ino, name, parent, ino]);
      for (let c = 0, at = 0; at < bytes.length; c++, at += size) rows.push([ino, c, toBuffer(bytes.subarray(at, Math.min(at + size, bytes.length)))]);
    }
    await insertRows(db, 'INSERT INTO fs_inode (ino, mode, nlink, uid, gid, size, atime, mtime, ctime) VALUES ', '(?, ?, 1, 0, 0, ?, ?, ?, ?)', inodes);
    await insertRows(db, 'INSERT INTO fs_dentry (id, name, parent_ino, ino) VALUES ', '(?, ?, ?, ?)', dentries);
    await insertRows(db, 'INSERT INTO fs_data (ino, chunk_index, data) VALUES ', '(?, ?, ?)', rows, 32);
  };
  const log = db.prepare('INSERT INTO tool_calls (id, name, parameters, result, error, status, started_at, completed_at, duration_ms) VALUES (?, ?, ?, ?, NULL, ?, ?, ?, ?)');
  const clear = db.prepare('DELETE FROM fs_data WHERE ino = ?'), resize = db.prepare('UPDATE fs_inode SET size = ?, mtime = ? WHERE ino = ?');
  return {
    dir, files,
    file: async (path, bytes) => put(await dir(path.slice(0, path.lastIndexOf('/'))), path, bytes),
    // a file written whole again (an app's save): its bytes replaced when it is there (its number kept), or else a new
    // file numbered by its path, so that two devices' saves of one file are one row, the last pushed
    replace: async (path, bytes) => {
      const parent = await dir(path.slice(0, path.lastIndexOf('/'))), had = await find.get(parent, path.slice(path.lastIndexOf('/') + 1));
      if (!had) return put(parent, path, bytes);
      const ino = Number(had.ino); await clear.run(ino);
      for (let k = 0, at = 0; at < bytes.length; k++, at += size) await data.run(ino, k, toBuffer(bytes.subarray(at, Math.min(at + size, bytes.length))));
      await resize.run(bytes.length, now, ino);
      return ino;
    },
    json: async (path, v) => put(await dir(path.slice(0, path.lastIndexOf('/'))), path, enc.encode(JSON.stringify(v, null, 1))),
    // a row of the log (agentfs timeline), as the SDK's tools.record writes it
    record: (name, t0, t1, params, result) => log.run(randomId(), name, JSON.stringify(params), JSON.stringify(result), 'success', t0, t1, (t1 - t0) * 1000),
  };
}
// the chunk files of a folder, by name: the ones named (a snapshot's), or all of them
// which of these chunks' names are in the folder
async function readChunkNames(afs, dir, names) {
  const db = afs.getDatabase(), out = [];
  for (let i = 0; i < names.length; i += 256) {
    const part = names.slice(i, i + 256);
    for (const r of await db.prepare(`SELECT name FROM fs_dentry WHERE parent_ino = ? AND name IN (${part.map(() => '?').join(', ')})`).all(dir, ...part)) out.push(r.name);
  }
  return out;
}
async function readChunkFiles(afs, dir, names = null) {
  const db = afs.getDatabase(), parts = new Map();
  if (names) {   // (256 names a statement: one statement each is a round trip each, through Turso's wasm build)
    names = [...names];
    for (let i = 0; i < names.length; i += 256) {
      const part = names.slice(i, i + 256);
      const rows = await db.prepare(`SELECT d.name AS name, f.data AS data FROM fs_dentry d JOIN fs_data f ON f.ino = d.ino WHERE d.parent_ino = ? AND d.name IN (${part.map(() => '?').join(', ')}) ORDER BY d.name, f.chunk_index`).all(dir, ...part);
      for (const r of rows) { if (!parts.has(r.name)) parts.set(r.name, []); parts.get(r.name).push(new Uint8Array(r.data)); }
    }
    return parts;
  }
  const rows = await db.prepare('SELECT d.name AS name, f.data AS data FROM fs_dentry d JOIN fs_data f ON f.ino = d.ino WHERE d.parent_ino = ? ORDER BY d.name, f.chunk_index').all(dir);
  for (const r of rows) { if (!parts.has(r.name)) parts.set(r.name, []); parts.get(r.name).push(new Uint8Array(r.data)); }
  return parts;
}
const join = (list) => { const n = list.reduce((a, b) => a + b.length, 0), out = new Uint8Array(n); let at = 0; for (const b of list) { out.set(b, at); at += b.length; } return out; };
const tick = () => Math.floor(Date.now() / 1000);
// a manifest, read once: one does not change but for its parent, which pruneSnapshots writes (and then sets here)
const manifests = new WeakMap(), seen = (afs) => { if (!manifests.has(afs)) manifests.set(afs, new Map()); return manifests.get(afs); };
async function readManifest(afs, id) {
  const k = seen(afs); if (k.has(id)) return k.get(id);
  const m = await readJSON(afs, `/machine/snapshots/${id}.json`); if (m) k.set(id, m); return m;
}
// a manifest's text: its list of chunks one to a line (it is most of the manifest), not one number to a line
const manifestText = ({ chunks, ...m }) => enc.encode(`${JSON.stringify(m, null, 1).slice(0, -2)},\n "chunks": [\n${chunks.map((c) => `  ${JSON.stringify(c)}`).join(',\n')}\n ]\n}`);
// chunks as they are in memory, by hash, the most recently used kept up to a budget of bytes: what a host that goes
// back to a recent snapshot already has (the page: a timeline scrubbed reads nothing from the file)
export class ChunkCache {
  constructor(bytes = 512 << 20) { this.max = bytes; this.bytes = 0; this.map = new Map(); }
  has(h) { return this.map.has(h); }
  get(h) { const d = this.map.get(h); if (d) { this.map.delete(h); this.map.set(h, d); } return d; }
  set(h, d) {
    if (this.map.has(h)) return this.get(h);
    this.map.set(h, d); this.bytes += d.length;
    for (const [k, v] of this.map) { if (this.bytes <= this.max) break; this.map.delete(k); this.bytes -= v.length; }
  }
}

// The snapshots form a tree by their parents. A branch is a leaf of it: a snapshot no other goes on from. Two devices
// that go on from the same snapshot make two branches, and both are kept: each snapshot is its own file, its chunks
// are named by their hash, so the two pushes write different rows (or the same row twice, alike). The kv keeps where
// each device last was, machine:head:<device> (a snapshot it took or went on from), and machine:head the last
// snapshot taken anywhere (as S0's files have it; with two devices, whichever pushed last)
const headKey = (device) => `machine:head:${device}`;

// a snapshot kept: { pc, pages, chunk, chunks, scanned, seq, base, screen, host, image, side, note, parent, auto } -> its
// id. Its parent is the snapshot the run went on from (null: it booted); when the caller does not say, this device's
// head. A snapshot after the first (base >= 0) holds the chunks it was given and, of the others, its base's (bases:
// each seq kept by this run -> its id, 0 the snapshot it went on from). Only the chunks given are hashed, only those no
// snapshot holds yet are written; the rest is the manifest. One transaction, so that a snapshot is there whole or not
// at all
export const saveSnapshot = (afs, s, opts) => serial(afs, () => snapshotNow(afs, s, opts));
async function snapshotNow(afs, s, { log = () => {}, device = 'local', bases = new Map(), cache = null } = {}) {
  const t0 = Date.now(), db = afs.getDatabase(), chunk = s.chunk || CHUNK_S0;
  // (the machine has moved to a device that holds the lease: no snapshot over it, unless this device forked)
  const lease = await leaseOf(afs, device), forked = !!(await afs.kv.get(forkKey(device)));
  if (lease?.held && !lease.mine && !forked) throw Object.assign(new Error(`moved to ${lease.device}: take it back (claimLease) or fork`), { code: 'MOVED', lease });
  const image = await readJSON(afs, '/machine/image.json');
  if (image && s.image && image.digest !== s.image.digest) throw new Error(`this state is of image ${image.digest}, not ${s.image.digest}`);
  const parent = s.parent !== undefined ? s.parent : (await afs.kv.get(headKey(device))) || (await afs.kv.get('machine:head')) || null;
  let list = [];
  if (s.base >= 0) {
    const id = bases.get(s.base), b = id && await readManifest(afs, id);
    if (!b || (b.chunk || CHUNK_S0) !== chunk) throw Object.assign(new Error(`the snapshot this one adds to (${id || `#${s.base}`}) is not in this state`), { base: true });
    list = b.chunks.filter(([i]) => !s.scanned[i]);
  }
  const tk = Date.now(), hashed = await eachOf(s.chunks, async (c) => [c.index, await sha256(c.data), c.data], 32), th = Date.now();
  // (whether a chunk is stored already: asked of the chunks given, not by listing the folder)
  let known = new Set(); try { known = new Set((await readChunkNames(afs, (await afs.fs.stat('/machine/chunks')).ino, hashed.map(([, h]) => h)))); } catch {}
  const files = new Map();
  for (const [index, h, data] of hashed) { list.push([index, h]); if (!known.has(h) && !files.has(h)) files.set(h, data); cache?.set(h, data); }
  list.sort((x, y) => x[0] - y[0]);
  const zipped = await eachOf([...files], async ([h, data]) => [h, await gzip(data)]);
  const fresh = zipped.length, freshBytes = zipped.reduce((n, [, z]) => n + z.length, 0), t1 = Date.now();
  // (many new chunks, a snapshot's first: written first in transactions of their own, of 256 KiB each, so that no one
  // commit holds the page for seconds (Turso's wasm build runs on its main thread). Should the snapshot not be kept,
  // they are chunks no snapshot holds: the next pruneSnapshots deletes them)
  if (freshBytes > 512 << 10) {
    for (let i = 0; i < zipped.length;) {
      let n = 0, j = i; while (j < zipped.length && n < 256 << 10) n += zipped[j++][1].length;
      await db.exec('BEGIN');
      try { await (await writer(afs)).files('/machine/chunks', zipped.slice(i, j)); await db.exec('COMMIT'); } catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
      i = j; await new Promise((r) => setTimeout(r, 0));
    }
  }
  await db.exec('BEGIN');
  try {
    const w = await writer(afs);
    if (!image && s.image) await w.json('/machine/image.json', s.image);
    await w.dir('/machine/snapshots');
    await w.files('/machine/chunks', zipped);
    const id = `${new Date().toISOString().replace(/[-:]/g, '').replace(/\..*/, '')}-${hex(crypto.getRandomValues(new Uint8Array(3)))}`;
    const m = { id, parent, created: new Date().toISOString(), host: s.host, device, note: s.note || '', auto: !!s.auto,
      pc: '0x' + BigInt.asUintN(64, BigInt(s.pc)).toString(16), pages: s.pages, chunk, side: s.side || [], screen: s.screen || '', chunks: list };
    await w.files('/machine/snapshots', [[`${id}.json`, manifestText(m)]]);
    await afs.kv.set('machine:head', id); await afs.kv.set(headKey(device), id);
    if (!forked) await afs.kv.set(LEASE, leaseFor(device, id));   // (the lease's holder, or a device where no lease is held, holds it on)
    await w.record('snapshot', Math.floor(t0 / 1000), tick(), { host: s.host, device, parent, auto: !!s.auto }, { id, chunks: list.length, copied: s.chunks.length, new: fresh, bytes: freshBytes });
    await db.exec('COMMIT');
    seen(afs).set(id, m); if (s.seq !== undefined) bases.set(s.seq, id);
    log(`snapshot ${id}${s.auto ? ' (autosave)' : ''}: ${list.length} chunks of ${chunk >> 10} KiB, ${s.chunks.length} copied (${fresh} new, ${(freshBytes / 1024).toFixed(0)} KiB gzipped); ${s.ms !== undefined ? `the machine waited ${s.ms.toFixed(1)} ms; ` : ''}read ${tk - t0} ms, hashed ${th - tk} ms, zipped ${t1 - th} ms, written ${Date.now() - t1} ms`);
    return id;
  } catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
}

// Autosaves do not pile up: all but the newest `keep` of them go (never a snapshot someone took, never one a device's
// head or the lease is at), a child of one that goes getting its parent, so that the tree stays a tree; then every
// chunk no snapshot holds
export const pruneSnapshots = (afs, opts) => serial(afs, () => pruneNow(afs, opts));
async function pruneNow(afs, { keep = 30, log = () => {} } = {}) {
  const db = afs.getDatabase();
  let names = []; try { names = (await afs.fs.readdir('/machine/snapshots')).filter((n) => n.endsWith('.json')); } catch { return 0; }
  const all = (await Promise.all(names.map((n) => readManifest(afs, n.slice(0, -5))))).filter(Boolean).sort((a, b) => a.created.localeCompare(b.created));
  const autos = all.filter((m) => m.auto);
  if (autos.length <= keep) return 0;
  const pinned = new Set([await afs.kv.get('machine:head'), (await afs.kv.get(LEASE))?.head, ...(await afs.kv.list('machine:head:').catch(() => [])).map((h) => h.value)]);
  const drop = new Set(autos.slice(0, autos.length - keep).map((m) => m.id).filter((id) => !pinned.has(id)));
  if (!drop.size) return 0;
  const byId = new Map(all.map((m) => [m.id, m])), up = (id) => { while (id && drop.has(id)) id = byId.get(id)?.parent || null; return id; };
  const held = new Set(); for (const m of all) if (!drop.has(m.id)) for (const [, h] of m.chunks) held.add(h);
  const chunks = (await afs.fs.stat('/machine/chunks')).ino, snaps = (await afs.fs.stat('/machine/snapshots')).ino;
  const gone = (await db.prepare('SELECT name, ino FROM fs_dentry WHERE parent_ino = ?').all(chunks)).filter((r) => !held.has(r.name));
  const inoOf = db.prepare('SELECT ino FROM fs_dentry WHERE parent_ino = ? AND name = ?');
  const del = ['DELETE FROM fs_dentry WHERE ino = ?', 'DELETE FROM fs_data WHERE ino = ?', 'DELETE FROM fs_inode WHERE ino = ?'].map((q) => db.prepare(q));
  const remove = async (ino) => { for (const d of del) await d.run(ino); };
  const moved = all.filter((m) => !drop.has(m.id) && drop.has(m.parent)).map((m) => ({ ...m, parent: up(m.parent) }));
  await db.exec('BEGIN');
  try {
    for (const id of [...drop, ...moved.map((m) => m.id)]) { const r = await inoOf.get(snaps, `${id}.json`); if (r) await remove(r.ino); }
    const w = await writer(afs);
    await w.files('/machine/snapshots', moved.map((m) => [`${m.id}.json`, manifestText(m)]));
    for (const r of gone) await remove(r.ino);
    await db.exec('COMMIT');
  } catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
  for (const id of drop) seen(afs).delete(id); for (const m of moved) seen(afs).set(m.id, m);
  log(`pruned ${drop.size} autosave${drop.size === 1 ? '' : 's'} and ${gone.length} chunks no snapshot holds`);
  return drop.size;
}

// the snapshot to go on from (by id, or else where the machine is: the lease's head, or the newest branch): its
// manifest and its chunks
// manifest and its chunks (those in the cache from it, the rest read from the file and unzipped)
export async function loadSnapshot(afs, id = null, { log = () => {}, cache = null } = {}) {
  const t0 = Date.now();
  id = id || await whereNow(afs) || await afs.kv.get('machine:head'); if (!id) return null;
  const m0 = await readManifest(afs, id); if (!m0) throw new Error(`no snapshot ${id} in this state`);
  const m = { ...m0, chunk: m0.chunk || CHUNK_S0 };
  const need = [...new Set(m.chunks.map(([, h]) => h))].filter((h) => !cache?.has(h));
  const stored = need.length ? await readChunkFiles(afs, (await afs.fs.stat('/machine/chunks')).ino, need) : new Map(), tr = Date.now();
  const unzipped = new Map(await eachOf(need, async (h) => { if (!stored.has(h)) throw new Error(`snapshot ${id}: its chunk ${h} is not in this state`); return [h, await gunzip(join(stored.get(h)))]; }));
  for (const [h, d] of unzipped) cache?.set(h, d);
  const chunks = m.chunks.map(([index, h]) => [index, unzipped.get(h) || cache.get(h)]);
  log(`snapshot ${id} (from ${m.host}, ${m.created}): ${chunks.length} chunks of ${m.chunk >> 10} KiB, ${need.length} read from the file in ${tr - t0} ms and unzipped in ${Date.now() - tr} ms`);
  return { manifest: m, chunks };
}
// a run went on from snapshot id: in the log, and as this device's head
export async function noteRestore(afs, id, host, { device = 'local' } = {}) {
  const t = tick(); await afs.kv.set(headKey(device), id); await (await writer(afs)).record('restore', t, t, { host, device }, { id });
}

export async function listSnapshots(afs) {
  let names = []; try { names = await afs.fs.readdir('/machine/snapshots'); } catch { return []; }
  const all = await Promise.all(names.filter((n) => n.endsWith('.json')).map((n) => readManifest(afs, n.slice(0, -5))));
  return all.filter(Boolean).map(({ chunks, screen, ...m }) => ({ ...m, chunks: chunks.length })).sort((a, b) => a.created.localeCompare(b.created));
}
// the branches, the newest first: each a snapshot no other goes on from, with the devices whose head it is, and where
// it parts from the newest branch (fork: the newest snapshot both go on from; null for the newest itself)
export async function listBranches(afs) {
  const all = await listSnapshots(afs), byId = new Map(all.map((s) => [s.id, s])), parents = new Set(all.map((s) => s.parent));
  const heads = await afs.kv.list('machine:head:').catch(() => []);
  const line = (s) => { const ids = []; for (let x = s; x; x = byId.get(x.parent)) ids.push(x.id); return ids; };
  const leaves = all.filter((s) => !parents.has(s.id)).reverse();
  const main = new Set(leaves.length ? line(leaves[0]) : []);
  return leaves.map((s) => ({ ...s, devices: heads.filter((h) => h.value === s.id).map((h) => h.key.slice('machine:head:'.length)),
    fork: s === leaves[0] ? null : line(s).find((id) => main.has(id)) || null }));
}

// The handoff: one device at a time runs the machine and holds machine:lease = { device, until, head }. A device that
// goes on from the state takes the lease (claimLease: the machine hops to it), and each snapshot it takes renews it. A
// device that holds the state but not the lease is told "moved to <device>" (leaseOf) and its snapshots are refused
// (saveSnapshot: code MOVED), until it takes the lease back (claimLease, then go on from the head it gives: the
// newest) or forks (fork: its snapshots go on as a branch of its own, the lease left where it is). A lease not
// renewed within its time (until) is held by nobody. With sync, a lease is only as fresh as the last pull, and two
// claims at once are settled as any row: the last push wins
const LEASE = 'machine:lease', LEASE_MS = 24 * 3600 * 1000;
const forkKey = (device) => `machine:fork:${device}`;
const leaseFor = (device, head, ms = LEASE_MS) => ({ device, until: new Date(Date.now() + ms).toISOString(), head });
// the lease: { device, until, head, held (not expired), mine (this device's) }, or null
export async function leaseOf(afs, device = null) {
  const l = await afs.kv.get(LEASE); if (!l) return null;
  return { ...l, held: Date.parse(l.until) > Date.now(), mine: l.device === device };
}
// where the machine is now: the lease's head when it is held, or else the newest branch
export async function whereNow(afs) {
  const l = await leaseOf(afs); return (l?.held && l.head) || (await listBranches(afs))[0]?.id || null;
}
// this device takes the lease (a teleport, or taking it back): the head to go on from, the newest where the machine
// is (or one given); this device's fork, if it had one, ends
export async function claimLease(afs, device, { head = null, ms = LEASE_MS } = {}) {
  head = head || await whereNow(afs);
  await afs.kv.set(LEASE, leaseFor(device, head, ms)); await afs.kv.delete(forkKey(device)).catch(() => {});
  return { ...leaseFor(device, head, ms), held: true, mine: true };
}
// this device goes on on its own branch: its snapshots are kept (from its own head on), the lease stays with its holder
export async function fork(afs, device) {
  const l = await leaseOf(afs, device);
  await afs.kv.set(forkKey(device), { from: l?.device || null, at: new Date().toISOString() });
  return (await afs.kv.get(headKey(device))) || null;
}
// every device's head, the newest first: { device, id, created, host, lease (it holds it), fork (it forked) }
export async function heads(afs) {
  const l = await leaseOf(afs), out = [];
  for (const { key, value } of await afs.kv.list('machine:head:')) {
    const device = key.slice('machine:head:'.length), m = await readJSON(afs, `/machine/snapshots/${value}.json`);
    out.push({ device, id: value, created: m?.created || '', host: m?.host || '', lease: !!(l?.held && l.device === device), fork: !!(await afs.kv.get(forkKey(device))) });
  }
  return out.sort((a, b) => b.created.localeCompare(a.created));
}

// every snapshot of one state file (another device's, an S0 file, a plain export) kept in this one too: the snapshots
// it lacks, their chunks as they are stored (gzipped), its image when this one has none, its heads where this one has
// none, its lease when it was taken later, its apps' saves this one lacks or has older, and the rows of its log this one
// has not (numbered anew)
export async function importState(to, from, { log = () => {} } = {}) {
  const image = await readJSON(from, '/machine/image.json'), mine = await readJSON(to, '/machine/image.json');
  if (image && mine && image.digest !== mine.digest) throw new Error(`that state is of image ${image.digest}, not ${mine.digest}`);
  const have = new Set((await listSnapshots(to)).map((s) => s.id)), theirs = (await listSnapshots(from)).filter((s) => !have.has(s.id));
  let known = new Set(); try { known = new Set(await to.fs.readdir('/machine/chunks')); } catch {}
  const stored = theirs.length ? await readChunkFiles(from, (await from.fs.stat('/machine/chunks')).ino) : new Map();
  const db = to.getDatabase(); let chunks = 0;
  await db.exec('BEGIN');
  try {
    const w = await writer(to);
    if (image && !mine) await w.json('/machine/image.json', image);
    for (const s of theirs) {
      const m = await readJSON(from, `/machine/snapshots/${s.id}.json`);
      for (const [, h] of m.chunks) if (!known.has(h)) { await w.file(`/machine/chunks/${h}`, join(stored.get(h))); known.add(h); chunks++; }
      await w.json(`/machine/snapshots/${s.id}.json`, m);
    }
    for (const { key, value } of await from.kv.list('machine:head')) if ((await to.kv.get(key)) === undefined) await to.kv.set(key, value);
    for (const f of await filesIn(from, '/saves')) {
      const here = (await filesIn(to, f.path.slice(0, f.path.lastIndexOf('/')))).find((g) => g.path === f.path);
      if (!here || f.mtime > here.mtime) await w.replace(f.path, new Uint8Array(await from.fs.readFile(f.path)));
    }
    const lease = await from.kv.get(LEASE), ours = await to.kv.get(LEASE);   // (the lease taken later: the file's, if it went on elsewhere since)
    if (lease && (!ours || lease.until > ours.until)) await to.kv.set(LEASE, lease);
    const row = (r) => [r.name, r.parameters, r.result, r.started_at].join('\n');
    const mineLog = new Set((await db.prepare('SELECT name, parameters, result, started_at FROM tool_calls').all()).map(row));
    for (const r of await from.getDatabase().prepare('SELECT * FROM tool_calls ORDER BY started_at').all()) {
      if (!mineLog.has(row(r))) await db.prepare('INSERT INTO tool_calls (id, name, parameters, result, error, status, started_at, completed_at, duration_ms) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)')
        .run(randomId(), r.name, r.parameters, r.result, r.error, r.status, r.started_at, r.completed_at, r.duration_ms);
    }
    await db.exec('COMMIT');
  } catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
  log(`imported ${theirs.length} snapshot${theirs.length === 1 ? '' : 's'} (${chunks} chunks)`);
  return theirs.length;
}
// What Turso's sync adds to a replica's database, as tables (docs/research/state-sync.md): its change log (turso_cdc,
// the log's version and each client's last change pushed. Beside the
// file it keeps -info (the client's id, the revision it has), -changes and -wal-revert, which a plain file never
// needs. A plain export is the replica's file once its log is checkpointed into it, these tables dropped: run on a
// plain connection to the copy, never on the replica itself
// (Turso's engines keep AUTOINCREMENT's counters in tables of their own, __turso_internal_seq_*, one for each table,
// in any file they write, synced or not; turso_cdc's is left, one row, as they refuse to drop it: SQLite itself can.)
export const SYNC_TABLES = ['turso_cdc', 'turso_cdc_version', 'turso_sync_last_change_id'];
export async function stripSync(db) {
  for (const t of SYNC_TABLES) await db.exec(`DROP TABLE IF EXISTS "${t}"`);
}

// the snapshots as a tree, by their parents, as rows [snapshot, depth]: oldest first; each boot's first snapshot at
// depth 0, the newest child of a snapshot below it at its depth, older branches indented one more
export function snapshotTree(list) {
  const ids = new Set(list.map((s) => s.id)), kids = new Map(), rows = [];
  for (const s of list) { const p = ids.has(s.parent) ? s.parent : null; if (!kids.has(p)) kids.set(p, []); kids.get(p).push(s); }
  const walk = (s, depth) => { rows.push([s, depth]); const k = kids.get(s.id) || []; k.forEach((c, i) => walk(c, depth + (i < k.length - 1 ? 1 : 0))); };
  for (const r of kids.get(null) || []) walk(r, 0);
  return rows;
}
export { exists };

// One write at a time on a file (a snapshot and a save each run in a transaction of their own, on one connection)
const queues = new WeakMap();
function serial(afs, fn) { const p = (queues.get(afs) || Promise.resolve()).then(fn); queues.set(afs, p.catch(() => {})); return p; }
// everything written so far is in the file (the host waits for this before the process ends)
export const settled = (afs) => queues.get(afs) || Promise.resolve();
// a folder at a path, made with its parents as a snapshot's are (numbered by their paths): its inode
export const makeFolder = (afs, path) => serial(afs, async () => {
  const db = afs.getDatabase(); await db.exec('BEGIN');
  try { const ino = await (await writer(afs)).dir(`/${path.split('/').filter(Boolean).join('/')}`); await db.exec('COMMIT'); return ino; }
  catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
});

// ---- an app's saves (rt/vfs.c: store_info, store_read, store_save, store_remove) ----
// the app's folder: its name as a single path component
export const savesDir = (app) => `/saves/${String(app).replace(/[\/\0]/g, '_') || 'app'}`;
// the files below a folder, at any depth: [{ path, size, mtime }] (none when it is not there)
async function filesIn(afs, top) {
  const out = [];
  const walk = async (dir) => {
    let es = []; try { es = await afs.fs.readdirPlus(dir); } catch { return; }
    for (const e of es) { const p = `${dir}/${e.name}`; if (e.stats.isDirectory()) await walk(p); else out.push({ path: p, size: e.stats.size, mtime: Number(e.stats.mtime) }); }
  };
  await walk(top);
  return out;
}
// every file the app kept, as the store's list: [{ name: "<mount>/<path>", data }] (data: false, only their names and sizes)
export async function readSaves(afs, app, { data = true } = {}) {
  const top = savesDir(app), out = [];
  for (const f of await filesIn(afs, top)) {
    const name = f.path.slice(top.length + 1);
    out.push(data ? { name, data: new Uint8Array(await afs.fs.readFile(f.path)) } : { name, size: f.size });
  }
  return out;
}
// what the app wrote at a path, whole (a transaction: the file is the old one or the new one, never half). Its rows
// numbered as a snapshot's are (writer): the same file saved on two devices is the same rows, and the last push wins
export const writeSave = (afs, app, name, data, host) => serial(afs, async () => {
  const db = afs.getDatabase(), t = tick();
  await db.exec('BEGIN');
  try {
    const w = await writer(afs);
    await w.replace(`${savesDir(app)}/${name}`, data);
    await w.record('save', t, t, { host, app, name }, { bytes: data.length });
    await db.exec('COMMIT');
  } catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
});
export const removeSave = (afs, app, name, host) => serial(afs, async () => {
  const t = tick();
  await afs.fs.rm(`${savesDir(app)}/${name}`, { force: true });
  await (await writer(afs)).record('remove', t, t, { host, app, name }, {});
});
