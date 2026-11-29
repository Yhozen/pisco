// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state as one file: an AgentFS database (https://github.com/tursodatabase/agentfs, MIT: a file system, a
// key-value store and a log of calls, in one SQLite file). Either host keeps it: Node in a file of this machine
// (agentfs-sdk on Turso's engine), the page in OPFS (agentfs-sdk on Turso's wasm build), and the same file goes from
// one to the other, or through Turso's cloud. What is in it, all of it readable with AgentFS's own tools:
//
//   /machine/image.json             the image the machine runs (its manifest's digest): a snapshot goes on only in it
//   /machine/snapshots/<id>.json    a snapshot: where the CPU goes on (pc), the memory's size, its 64 KiB chunks by
//                                   hash (the chunks of zeros left out), the console's last screen, its programs'
//                                   modules in the order they were loaded, which host and device took it and when,
//                                   its parent (the snapshots are a tree: its leaves are the branches, listBranches)
//   /machine/chunks/<sha256>        a chunk of memory, gzipped: kept once however many snapshots hold it
//   kv machine:head:<device>        where each device last was (a snapshot it took or went on from)
//   kv machine:head                 the last snapshot taken (S0's files have only this one)
//   /saves/<app>/<mount>/<path>     what an app keeps between runs (rt/vfs.c's store: "pls" is S:\, "game" a desktop
//                                   app's own folder), by the app's name: any build of it finds them, another app has
//                                   its own folder, and a machine's snapshots can share the file
//   tool_calls                      every snapshot and every restore, every save and removal, by which host
// Every row is numbered so that two devices' replicas of one file can both write and push it (writer, below).
//
// The machine's side (rt/microvm-x64/snapshot.c): all it is is in the module's memory at the points it snapshots at.
export const CHUNK = 65536;

const hex = (b) => [...new Uint8Array(b)].map((x) => x.toString(16).padStart(2, '0')).join('');
export const sha256 = async (bytes) => hex(await crypto.subtle.digest('SHA-256', bytes));
const pipe = async (bytes, stream) => new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(stream)).arrayBuffer());
let gzip = (bytes) => pipe(bytes, new CompressionStream('gzip'));
let gunzip = (bytes) => pipe(bytes, new DecompressionStream('gzip'));
// (a host's own gzip, faster than the streams: Node's zlib takes a fifth of their time for a chunk)
export function useGzip(z, unz) { gzip = async (b) => z(b); gunzip = async (b) => unz(b); }

// the memory as it is now: its size in wasm pages and its chunks that are not all zeros (copies). Synchronous: the
// machine waits in host_snapshot while this runs
export function captureMemory(memory) {
  const buf = memory.buffer, pages = buf.byteLength / 65536, words = new BigUint64Array(buf), chunks = [];
  const per = CHUNK / 8;
  for (let i = 0; i < buf.byteLength / CHUNK; i++) {
    let any = false; for (let k = i * per, e = k + per; k < e; k++) if (words[k] !== 0n) { any = true; break; }
    if (any) chunks.push({ index: i, data: new Uint8Array(buf, i * CHUNK, CHUNK).slice() });
  }
  return { pages, chunks };
}
// a snapshot's memory into a new instance's (it grows to the snapshot's size; what the snapshot does not hold is zeros)
export function restoreMemory(memory, pages, chunks) {
  const have = memory.buffer.byteLength / 65536; if (pages > have) memory.grow(pages - have);
  const u8 = new Uint8Array(memory.buffer); u8.fill(0);
  for (const [index, data] of chunks) u8.set(data, index * CHUNK);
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
  const log = db.prepare('INSERT INTO tool_calls (id, name, parameters, result, error, status, started_at, completed_at, duration_ms) VALUES (?, ?, ?, ?, NULL, ?, ?, ?, ?)');
  const clear = db.prepare('DELETE FROM fs_data WHERE ino = ?'), resize = db.prepare('UPDATE fs_inode SET size = ?, mtime = ? WHERE ino = ?');
  return {
    dir,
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
async function readChunkFiles(afs, dir, names = null) {
  const db = afs.getDatabase(), parts = new Map();
  if (names) {
    const one = db.prepare('SELECT f.data AS data FROM fs_dentry d JOIN fs_data f ON f.ino = d.ino WHERE d.parent_ino = ? AND d.name = ? ORDER BY f.chunk_index');
    for (const name of names) { const rows = await one.all(dir, name); if (rows.length) parts.set(name, rows.map((r) => new Uint8Array(r.data))); }
    return parts;
  }
  const rows = await db.prepare('SELECT d.name AS name, f.data AS data FROM fs_dentry d JOIN fs_data f ON f.ino = d.ino WHERE d.parent_ino = ? ORDER BY d.name, f.chunk_index').all(dir);
  for (const r of rows) { if (!parts.has(r.name)) parts.set(r.name, []); parts.get(r.name).push(new Uint8Array(r.data)); }
  return parts;
}
const join = (list) => { const n = list.reduce((a, b) => a + b.length, 0), out = new Uint8Array(n); let at = 0; for (const b of list) { out.set(b, at); at += b.length; } return out; };
const tick = () => Math.floor(Date.now() / 1000);

// The snapshots form a tree by their parents. A branch is a leaf of it: a snapshot no other goes on from. Two devices
// that go on from the same snapshot make two branches, and both are kept: each snapshot is its own file, its chunks
// are named by their hash, so the two pushes write different rows (or the same row twice, alike). The kv keeps where
// each device last was, machine:head:<device> (a snapshot it took or went on from), and machine:head the last
// snapshot taken anywhere (as S0's files have it; with two devices, whichever pushed last)
const headKey = (device) => `machine:head:${device}`;

// a snapshot kept: { pc, pages, chunks, screen, host, image, side, note, parent } -> its id. Its parent is the snapshot
// the run went on from (null: it booted); when the caller does not say, this device's head. Only chunks no snapshot
// holds yet are written; the rest is the manifest. One transaction, so that a snapshot is there whole or not at all
export const saveSnapshot = (afs, s, opts) => serial(afs, () => snapshotNow(afs, s, opts));
async function snapshotNow(afs, s, { log = () => {}, device = 'local' } = {}) {
  const t0 = Date.now(), db = afs.getDatabase();
  // (the machine has moved to a device that holds the lease: no snapshot over it, unless this device forked)
  const lease = await leaseOf(afs, device), forked = !!(await afs.kv.get(forkKey(device)));
  if (lease?.held && !lease.mine && !forked) throw Object.assign(new Error(`moved to ${lease.device}: take it back (claimLease) or fork`), { code: 'MOVED', lease });
  const image = await readJSON(afs, '/machine/image.json');
  if (image && s.image && image.digest !== s.image.digest) throw new Error(`this state is of image ${image.digest}, not ${s.image.digest}`);
  const parent = s.parent !== undefined ? s.parent : (await afs.kv.get(headKey(device))) || (await afs.kv.get('machine:head')) || null;
  let known = new Set(); try { known = new Set(await afs.fs.readdir('/machine/chunks')); } catch {}
  const list = [], files = new Map();
  const hashed = await Promise.all(s.chunks.map(async (c) => [c.index, await sha256(c.data), c.data]));
  for (const [index, h, data] of hashed) { list.push([index, h]); if (!known.has(h) && !files.has(h)) files.set(h, data); }
  const zipped = await Promise.all([...files].map(async ([h, data]) => [h, await gzip(data)]));
  const fresh = zipped.length, freshBytes = zipped.reduce((n, [, z]) => n + z.length, 0);
  await db.exec('BEGIN');
  try {
    const w = await writer(afs);
    if (!image && s.image) await w.json('/machine/image.json', s.image);
    await w.dir('/machine/snapshots');
    for (const [h, z] of zipped) await w.file(`/machine/chunks/${h}`, z);
    await w.dir('/machine/chunks');
    const id = `${new Date().toISOString().replace(/[-:]/g, '').replace(/\..*/, '')}-${hex(crypto.getRandomValues(new Uint8Array(3)))}`;
    await w.json(`/machine/snapshots/${id}.json`, { id, parent, created: new Date().toISOString(), host: s.host, device, note: s.note || '',
      pc: '0x' + BigInt.asUintN(64, BigInt(s.pc)).toString(16), pages: s.pages, side: s.side || [], screen: s.screen || '', chunks: list });
    await afs.kv.set('machine:head', id); await afs.kv.set(headKey(device), id);
    if (!forked) await afs.kv.set(LEASE, leaseFor(device, id));   // (the lease's holder, or a device where no lease is held, holds it on)
    await w.record('snapshot', Math.floor(t0 / 1000), tick(), { host: s.host, device, parent }, { id, chunks: list.length, new: fresh, bytes: freshBytes });
    await db.exec('COMMIT');
    log(`snapshot ${id}: ${list.length} chunks of 64 KiB (${fresh} new, ${(freshBytes / 1048576).toFixed(1)} MiB gzipped) in ${Date.now() - t0} ms`);
    return id;
  } catch (e) { await db.exec('ROLLBACK').catch(() => {}); throw e; }
}

// the snapshot to go on from (by id, or else where the machine is: the lease's head, or the newest branch): its
// manifest and its chunks
export async function loadSnapshot(afs, id = null, { log = () => {} } = {}) {
  const t0 = Date.now();
  id = id || await whereNow(afs) || await afs.kv.get('machine:head'); if (!id) return null;
  const m = await readJSON(afs, `/machine/snapshots/${id}.json`); if (!m) throw new Error(`no snapshot ${id} in this state`);
  const stored = await readChunkFiles(afs, (await afs.fs.stat('/machine/chunks')).ino, new Set(m.chunks.map(([, h]) => h))), cache = new Map();
  const chunks = await Promise.all(m.chunks.map(async ([index, h]) => {
    if (!stored.has(h)) throw new Error(`snapshot ${id}: its chunk ${h} is not in this state`);
    if (!cache.has(h)) cache.set(h, gunzip(join(stored.get(h))));
    return [index, await cache.get(h)];
  }));
  log(`snapshot ${id} (from ${m.host}, ${m.created}): ${chunks.length} chunks read in ${Date.now() - t0} ms`);
  return { manifest: m, chunks };
}
// a run went on from snapshot id: in the log, and as this device's head
export async function noteRestore(afs, id, host, { device = 'local' } = {}) {
  const t = tick(); await afs.kv.set(headKey(device), id); await (await writer(afs)).record('restore', t, t, { host, device }, { id });
}

export async function listSnapshots(afs) {
  let names = []; try { names = await afs.fs.readdir('/machine/snapshots'); } catch { return []; }
  const all = await Promise.all(names.filter((n) => n.endsWith('.json')).map((n) => readJSON(afs, `/machine/snapshots/${n}`)));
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
