// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state as one file: an AgentFS database (https://github.com/tursodatabase/agentfs, MIT: a file system, a
// key-value store and a log of calls, in one SQLite file). Either host keeps it: Node in a file of this machine
// (agentfs-sdk on Turso's engine), the page in OPFS (agentfs-sdk on Turso's wasm build), and the same file goes from
// one to the other. What is in it, all of it readable with AgentFS's own tools:
//
//   /saves/<app>/<mount>/<path>     what an app keeps between runs (rt/vfs.c's store: "pls" is S:\, "game" a desktop
//                                   app's own folder), by the app's name: any build of it finds them, and another app
//                                   has its own folder
//   tool_calls                      every save and removal, by which host
// (A file made before 2026-12-21 may have a /machine folder too: a lifted Linux's snapshots, docs/folded.md#microvm-removed.
// Nothing reads it now.)
// Every row is numbered by what it is (writer, below), so that a file can later be synced between devices
// (docs/research/state-sync.md: researched, not here).

const hex = (b) => [...new Uint8Array(b)].map((x) => x.toString(16).padStart(2, '0')).join('');
let hash = async (bytes) => hex(await crypto.subtle.digest('SHA-256', bytes));
export const sha256 = (bytes) => hash(bytes);
// (a host's own sha256: Node's node:crypto)
export function useSha256(f) { hash = f; }

const enc = new TextEncoder();
let toBuffer = (u8) => u8;   // (Node's SDK wants a Buffer: state.mjs's caller says how to make one, useBuffer)
export function useBuffer(from) { toBuffer = from; }

// Rows numbered by what they are. A sync of the file between devices (Turso's, researched in
// docs/research/state-sync.md, not here) pushes each changed row as an upsert by its primary key, and the last push
// wins; AgentFS numbers inodes, directory entries and log rows by AUTOINCREMENT, so two copies that go on from the same
// file would number their new rows alike. So every row written here is numbered by what it is: a
// file's inode (and its directory entry) by the hash of its path, the same on every device for the same file, and
// different for different files; a log row by a random number. Both are in [2^52, 2^52 + 2^51): above any number
// AgentFS gives itself in a file of this size, exact in JavaScript's numbers (which the SDK reads them as), and with
// 2^51 left above them for the numbers AUTOINCREMENT gives after them (the largest used, plus one). An app's saves
// are written here (writeSave).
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
    // a file written whole again (an app's save): its bytes replaced when it is there (its number kept), or else a new
    // file numbered by its path
    replace: async (path, bytes) => {
      const parent = await dir(path.slice(0, path.lastIndexOf('/'))), had = await find.get(parent, path.slice(path.lastIndexOf('/') + 1));
      if (!had) return put(parent, path, bytes);
      const ino = Number(had.ino); await clear.run(ino);
      for (let k = 0, at = 0; at < bytes.length; k++, at += size) await data.run(ino, k, toBuffer(bytes.subarray(at, Math.min(at + size, bytes.length))));
      await resize.run(bytes.length, now, ino);
      return ino;
    },
    // a row of the log (agentfs timeline), as the SDK's tools.record writes it
    record: (name, t0, t1, params, result) => log.run(randomId(), name, JSON.stringify(params), JSON.stringify(result), 'success', t0, t1, (t1 - t0) * 1000),
  };
}
const tick = () => Math.floor(Date.now() / 1000);

// One write at a time on a file (each save runs in a transaction of its own, on one connection)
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
// numbered by what they are (writer)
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
