// SPDX-License-Identifier: GPL-2.0-or-later
// A 9P2000.L server over a folder of an AgentFS database (the machine's state file, web/state.mjs): the guest's side
// is rt/microvm-x64/p9.c, a virtio-9p device, and Linux's v9fs (`mount -t 9p -o trans=virtio,version=9p2000.L state
// /mnt`). The files are AgentFS's own rows (its SPEC.md: fs_inode, fs_dentry, fs_data in chunks of fs_config's
// chunk_size, fs_symlink), written as agentfs-sdk writes them, so that the SDK and the agentfs CLI (`agentfs fs <file>
// cat /files/...`) read what the guest wrote, and the guest reads what they wrote.
//
// It runs where the database is (Node's main thread, the page's), and answers one whole message at a time while the
// machine waits for it (host_p9). A qid's path is the inode's number. The fids are a table in the module's memory
// (p9.c's P9Fid: flags, uid, inode), which this server reads and writes: a snapshot holds them, and a run that goes on
// from it finds the files its guest had open. The files themselves are not in a snapshot: a run that goes on from an
// older snapshot sees them as they are now (docs/linux.md, files).
//
// Not done: extended attributes (none: ENODATA), locks (always granted, as with one client), access checks (the
// guest's own: the server does what it is asked).
//
// Its new rows are numbered as web/state.mjs numbers its own (freeRowId): an inode and its directory entry by the hash
// of the file's path, another name for it (a hard link) by the hash of that name's path, so that new files on two
// replicas of one state file that have diverged do not take each other's rows (Turso's sync keeps the last push of each
// row): a file made at one path on both is the same rows, the last push's.
import { freeRowId, makeFolder } from './state.mjs';

const S_IFMT = 0o170000, S_IFDIR = 0o040000, S_IFREG = 0o100000, S_IFLNK = 0o120000;
const E = { PERM: 1, NOENT: 2, IO: 5, BADF: 9, EXIST: 17, XDEV: 18, NOTDIR: 20, ISDIR: 21, INVAL: 22, MFILE: 24, NOSYS: 38, NOTEMPTY: 39, NODATA: 61, OPNOTSUPP: 95, STALE: 116 };
class P9Error extends Error { constructor(code) { super(`9P error ${code}`); this.code = code; } }
const fail = (code) => { throw new P9Error(code); };
const F_USED = 1, F_OPEN = 2, F_APPEND = 8;   // a fid's flags (p9.c)
const O_TRUNC = 0o1000, O_APPEND = 0o2000;    // Linux's open flags, as Tlopen and Tlcreate carry them
const enc = new TextEncoder(), dec = new TextDecoder();

// a T-message read in order
class Reader {
  constructor(bytes) { this.b = bytes; this.v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength); this.at = 7; }
  u8() { return this.v.getUint8(this.at++); }
  u16() { const x = this.v.getUint16(this.at, true); this.at += 2; return x; }
  u32() { const x = this.v.getUint32(this.at, true); this.at += 4; return x; }
  u64n() { const x = this.v.getBigUint64(this.at, true); this.at += 8; return x; }
  u64() { return Number(this.u64n()); }   // (sizes and offsets: below 2^53)
  str() { const n = this.u16(), s = dec.decode(this.b.subarray(this.at, this.at + n)); this.at += n; return s; }
  bytes(n) { const s = this.b.subarray(this.at, this.at + n); this.at += n; return s; }
}
// an R-message written in order into `out`
class Writer {
  constructor(out) { this.b = out; this.v = new DataView(out.buffer, out.byteOffset, out.byteLength); this.at = 7; }
  room(n) { if (this.at + n > this.b.length) throw new RangeError('9P: the answer does not fit'); }
  u8(x) { this.room(1); this.v.setUint8(this.at++, x); return this; }
  u16(x) { this.room(2); this.v.setUint16(this.at, x, true); this.at += 2; return this; }
  u32(x) { this.room(4); this.v.setUint32(this.at, x >>> 0, true); this.at += 4; return this; }
  u64(x) { this.room(8); this.v.setBigUint64(this.at, BigInt.asUintN(64, BigInt(x)), true); this.at += 8; return this; }
  str(s) { const b = enc.encode(s); this.u16(b.length); this.raw(b); return this; }
  raw(b) { this.room(b.length); this.b.set(b, this.at); this.at += b.length; return this; }
  qid(row) { const t = row.mode & S_IFMT; return this.u8(t === S_IFDIR ? 0x80 : t === S_IFLNK ? 0x02 : 0).u32(0).u64(row.ino); }
}
const dirent = (mode) => { const t = mode & S_IFMT; return t === S_IFDIR ? 4 : t === S_IFLNK ? 10 : t === S_IFREG ? 8 : t === 0o010000 ? 1 : t === 0o020000 ? 2 : t === 0o060000 ? 6 : t === 0o140000 ? 12 : 0; };

// db: the AgentFS database (afs.getDatabase()), or a function that gives it (the page opens it again); root: the inode of the folder shared; toBuffer: what the database
// binds a blob as (Node's engine wants a Buffer). Returns { open(memory, fids, n, msize), handle(memory, req, len,
// reply, cap) -> the answer's length, changes }
export function createP9Server({ db, root, toBuffer = (u8) => u8, log = () => {} }) {
  const stmts = new Map(), dbNow = typeof db === 'function' ? db : () => db; let prepared = null;
  const q = (sql) => { const d = dbNow(); if (d !== prepared) { stmts.clear(); prepared = d; } if (!stmts.has(sql)) stmts.set(sql, d.prepare(sql)); return stmts.get(sql); };
  let chunkSize = 0, fidAt = 0, nfids = 0, maxSize = 0, mem = null, changes = 0;
  const now = () => { const ms = Date.now(); return [Math.floor(ms / 1000), (ms % 1000) * 1e6]; };

  // ---- the fids, in the module's memory: { flags, uid, ino } ----
  const view = () => new DataView(mem.buffer, fidAt, nfids * 16);
  const fid = (n, want = true) => {
    if (n >= nfids) fail(want ? E.BADF : E.MFILE);
    const v = view(), flags = v.getUint32(n * 16, true);
    if (want && !(flags & F_USED)) fail(E.BADF);
    return { flags, uid: v.getUint32(n * 16 + 4, true), ino: Number(v.getBigUint64(n * 16 + 8, true)) };
  };
  const setFid = (n, f) => { if (n >= nfids) fail(E.MFILE); const v = view(); v.setUint32(n * 16, f.flags, true); v.setUint32(n * 16 + 4, f.uid, true); v.setBigUint64(n * 16 + 8, BigInt(f.ino), true); };
  const clunk = (n) => { if (n < nfids) new Uint8Array(mem.buffer, fidAt + n * 16, 16).fill(0); };

  // ---- the database: AgentFS's rows, as agentfs-sdk writes them ----
  const inode = async (ino) => { const r = await q('SELECT * FROM fs_inode WHERE ino = ?').get(ino); if (!r) fail(E.STALE); return r; };
  const lookup = async (dir, name) => (await q('SELECT ino FROM fs_dentry WHERE parent_ino = ? AND name = ?').get(dir, name))?.ino ?? null;
  const parentOf = async (ino) => ino === root ? root : (await q('SELECT parent_ino FROM fs_dentry WHERE ino = ? LIMIT 1').get(ino))?.parent_ino ?? fail(E.STALE);
  const isDir = (r) => (r.mode & S_IFMT) === S_IFDIR;
  const dirOf = async (n) => { const r = await inode(fid(n).ino); if (!isDir(r)) fail(E.NOTDIR); return r; };
  const touchDir = (ino) => { const [s, ns] = now(); return q('UPDATE fs_inode SET mtime = ?, mtime_nsec = ?, ctime = ?, ctime_nsec = ? WHERE ino = ?').run(s, ns, s, ns, ino); };
  // a folder's path in the database, from its root (inode 1), by its names
  const pathOf = async (ino) => {
    const names = [];
    for (let at = ino; at !== 1;) { const d = await q('SELECT parent_ino, name FROM fs_dentry WHERE ino = ? LIMIT 1').get(at); if (!d) fail(E.STALE); names.unshift(d.name); at = Number(d.parent_ino); }
    return `/${names.join('/')}`;
  };
  const create = async (dir, name, mode, uid, gid, rdev = 0) => {
    if (!name || name === '.' || name === '..' || name.includes('/')) fail(E.INVAL);
    if (await lookup(dir, name) !== null) fail(E.EXIST);
    const [s, ns] = now(), path = `${(await pathOf(dir)).replace(/\/$/, '')}/${name}`, ino = await freeRowId(dbNow(), path);
    await q('INSERT INTO fs_inode (ino, mode, nlink, uid, gid, size, atime, mtime, ctime, rdev, atime_nsec, mtime_nsec, ctime_nsec) VALUES (?, ?, 1, ?, ?, 0, ?, ?, ?, ?, ?, ?, ?)')
      .run(ino, mode, uid, gid, s, s, s, rdev, ns, ns, ns);
    await q('INSERT INTO fs_dentry (id, name, parent_ino, ino) VALUES (?, ?, ?, ?)').run(await freeRowId(dbNow(), path, 'fs_dentry', 'id'), name, dir, ino);
    await touchDir(dir);
    return inode(ino);
  };
  // a name gone from its folder: its inode too when no other name has it
  const unlink = async (dir, name, ino) => {
    await q('DELETE FROM fs_dentry WHERE parent_ino = ? AND name = ?').run(dir, name);
    await q('UPDATE fs_inode SET nlink = nlink - 1 WHERE ino = ?').run(ino);
    if (((await q('SELECT nlink FROM fs_inode WHERE ino = ?').get(ino))?.nlink ?? 0) <= 0) {
      await q('DELETE FROM fs_inode WHERE ino = ?').run(ino); await q('DELETE FROM fs_data WHERE ino = ?').run(ino); await q('DELETE FROM fs_symlink WHERE ino = ?').run(ino);
    }
    await touchDir(dir);
  };
  const remove = async (dir, name, wantDir) => {
    const ino = await lookup(dir, name); if (ino === null) fail(E.NOENT);
    const r = await inode(ino);
    if (wantDir && !isDir(r)) fail(E.NOTDIR);
    if (!wantDir && isDir(r)) fail(E.ISDIR);
    if (isDir(r) && await q('SELECT 1 AS one FROM fs_dentry WHERE parent_ino = ? LIMIT 1').get(ino)) fail(E.NOTEMPTY);
    await unlink(dir, name, ino);
  };
  // bytes at an offset: every chunk but the last is chunkSize bytes, so a write past the end fills the gap with zeros
  const writeAt = async (ino, off, data) => {
    for (let k = Math.floor(off / chunkSize); k * chunkSize < off + data.length; k++) {
      const start = k * chunkSize, from = Math.max(off, start) - start, to = Math.min(off + data.length, start + chunkSize) - start;
      const old = (await q('SELECT data FROM fs_data WHERE ino = ? AND chunk_index = ?').get(ino, k))?.data;
      let chunk;
      if (from === 0 && to === chunkSize) chunk = data.subarray(start - off, start - off + chunkSize);
      else { chunk = new Uint8Array(Math.max(to, old ? old.length : 0)); if (old) chunk.set(new Uint8Array(old.buffer, old.byteOffset, old.length)); chunk.set(data.subarray(start + from - off, start + to - off), from); }
      await q('INSERT INTO fs_data (ino, chunk_index, data) VALUES (?, ?, ?) ON CONFLICT(ino, chunk_index) DO UPDATE SET data = excluded.data').run(ino, k, toBuffer(chunk));
    }
  };
  const write = async (ino, off, data) => {
    const r = await inode(ino);
    if (off > r.size) await writeAt(ino, r.size, new Uint8Array(off - r.size));
    if (data.length) await writeAt(ino, off, data);
    const [s, ns] = now();
    await q('UPDATE fs_inode SET size = ?, mtime = ?, mtime_nsec = ?, ctime = ?, ctime_nsec = ? WHERE ino = ?').run(Math.max(r.size, off + data.length), s, ns, s, ns, ino);
  };
  const truncate = async (ino, size) => {
    const r = await inode(ino);
    if (size > r.size) return write(ino, size, new Uint8Array(0));
    const last = Math.ceil(size / chunkSize) - 1;   // the last chunk kept (-1: none)
    await q('DELETE FROM fs_data WHERE ino = ? AND chunk_index > ?').run(ino, last);
    if (size % chunkSize) {
      const old = (await q('SELECT data FROM fs_data WHERE ino = ? AND chunk_index = ?').get(ino, last))?.data;
      if (old && old.length > size % chunkSize) await q('UPDATE fs_data SET data = ? WHERE ino = ? AND chunk_index = ?').run(toBuffer(new Uint8Array(old.buffer, old.byteOffset, size % chunkSize).slice()), ino, last);
    }
    const [s, ns] = now();
    await q('UPDATE fs_inode SET size = ?, mtime = ?, mtime_nsec = ?, ctime = ?, ctime_nsec = ? WHERE ino = ?').run(size, s, ns, s, ns, ino);
  };
  const read = async (ino, off, count) => {
    const r = await inode(ino); if (isDir(r)) fail(E.ISDIR);
    const n = Math.max(0, Math.min(count, r.size - off)), out = new Uint8Array(n); if (!n) return out;
    const rows = await q('SELECT chunk_index, data FROM fs_data WHERE ino = ? AND chunk_index >= ? AND chunk_index <= ? ORDER BY chunk_index').all(ino, Math.floor(off / chunkSize), Math.floor((off + n - 1) / chunkSize));
    for (const { chunk_index: k, data } of rows) {
      const start = k * chunkSize, d = new Uint8Array(data.buffer, data.byteOffset, data.length);
      const from = Math.max(off, start), to = Math.min(off + n, start + d.length);
      if (to > from) out.set(d.subarray(from - start, to - start), from - off);
    }
    return out;
  };

  // ---- the messages (9P2000.L: Linux's include/net/9p/9p.h); each answers into w, or fails with an errno ----
  const ops = {
    async 100(m, w) {   // Tversion: a new session, no fids
      const msize = m.u32(), version = m.str();
      new Uint8Array(mem.buffer, fidAt, nfids * 16).fill(0);
      w.u32(Math.min(msize, maxSize)).str(version.startsWith('9P2000.L') ? '9P2000.L' : 'unknown');
    },
    async 104(m, w) {   // Tattach: fid afid uname aname n_uname
      const f = m.u32(); m.u32(); m.str(); m.str(); let uid = m.u32(); if (uid === 0xFFFFFFFF) uid = 0;
      const r = await inode(root); setFid(f, { flags: F_USED, uid, ino: root }); w.qid(r);
    },
    async 110(m, w) {   // Twalk: fid newfid nwname wname...
      const from = fid(m.u32()), nf = m.u32(), names = Array.from({ length: m.u16() }, () => m.str());
      let ino = from.ino; const qids = [];
      for (const name of names) {
        const r = await inode(ino); if (!isDir(r)) { if (!qids.length) fail(E.NOTDIR); break; }
        const next = name === '..' ? await parentOf(ino) : name === '.' ? ino : await lookup(ino, name);
        if (next === null) { if (!qids.length) fail(E.NOENT); break; }
        ino = next; qids.push(await inode(ino));
      }
      if (qids.length === names.length) { if (!names.length) await inode(ino); setFid(nf, { flags: F_USED, uid: from.uid, ino }); }
      w.u16(qids.length); for (const r of qids) w.qid(r);
    },
    async 24(m, w) {    // Tgetattr: fid request_mask
      const r = await inode(fid(m.u32()).ino);
      w.u64(0x7FF).qid(r).u32(r.mode).u32(r.uid).u32(r.gid).u64(r.nlink).u64(r.rdev || 0).u64(r.size).u64(4096).u64(Math.ceil(r.size / 512))
        .u64(r.atime).u64(r.atime_nsec || 0).u64(r.mtime).u64(r.mtime_nsec || 0).u64(r.ctime).u64(r.ctime_nsec || 0).u64(0).u64(0).u64(0).u64(0);
    },
    async 26(m, w) {    // Tsetattr: fid valid mode uid gid size atime mtime
      const f = fid(m.u32()), valid = m.u32(), mode = m.u32(), uid = m.u32(), gid = m.u32(), size = m.u64();
      const as = m.u64(), ans = m.u64(), ms = m.u64(), mns = m.u64(), [s, ns] = now(), r = await inode(f.ino);
      if (valid & 8) { if (isDir(r)) fail(E.ISDIR); await truncate(f.ino, size); }
      const set = [], args = [];
      if (valid & 1) { set.push('mode = ?'); args.push((r.mode & S_IFMT) | (mode & 0o7777)); }
      if (valid & 2) { set.push('uid = ?'); args.push(uid); }
      if (valid & 4) { set.push('gid = ?'); args.push(gid); }
      if (valid & 0x10) { set.push('atime = ?, atime_nsec = ?'); args.push(...(valid & 0x80 ? [as, ans] : [s, ns])); }
      if (valid & 0x20) { set.push('mtime = ?, mtime_nsec = ?'); args.push(...(valid & 0x100 ? [ms, mns] : [s, ns])); }
      set.push('ctime = ?, ctime_nsec = ?'); args.push(s, ns);
      await q(`UPDATE fs_inode SET ${set.join(', ')} WHERE ino = ?`).run(...args, f.ino);
    },
    async 12(m, w) {    // Tlopen: fid flags
      const n = m.u32(), f = fid(n), flags = m.u32(), r = await inode(f.ino);
      if ((flags & O_TRUNC) && !isDir(r)) await truncate(f.ino, 0);
      setFid(n, { ...f, flags: F_USED | F_OPEN | (flags & O_APPEND ? F_APPEND : 0) }); w.qid(r).u32(0);
    },
    async 14(m, w) {    // Tlcreate: fid name flags mode gid (the fid is then the new file's, open)
      const n = m.u32(), d = fid(n), name = m.str(), flags = m.u32(), mode = m.u32(), gid = m.u32();
      await dirOf(n);
      const r = await create(d.ino, name, S_IFREG | (mode & 0o7777), d.uid, gid);
      setFid(n, { flags: F_USED | F_OPEN | (flags & O_APPEND ? F_APPEND : 0), uid: d.uid, ino: r.ino }); w.qid(r).u32(0);
    },
    async 116(m, w) {   // Tread: fid offset count
      const f = fid(m.u32()), off = m.u64(), count = Math.min(m.u32(), w.b.length - 11);
      const data = await read(f.ino, off, count); w.u32(data.length).raw(data);
    },
    async 118(m, w) {   // Twrite: fid offset count data
      const f = fid(m.u32()); let off = m.u64(); const count = m.u32(), data = m.bytes(count);
      if (f.flags & F_APPEND) off = (await inode(f.ino)).size;
      await write(f.ino, off, data); w.u32(data.length);
    },
    async 40(m, w) {    // Treaddir: fid offset count. Offsets: 1 after ".", 2 after "..", then 2 + the entry's id
      const n = m.u32(), off = m.u64(), count = Math.min(m.u32(), w.b.length - 11), dir = await dirOf(n);
      const start = w.at; w.u32(0);
      const fits = (name) => w.at - start - 4 + 13 + 8 + 1 + 2 + enc.encode(name).length <= count;
      const put = (r, next, name) => { w.qid(r).u64(next).u8(dirent(r.mode)).str(name); };
      if (off < 1 && fits('.')) put(dir, 1, '.');
      if (off < 2 && fits('..')) put(await inode(await parentOf(dir.ino)), 2, '..');
      const rows = await q('SELECT d.id AS id, d.name AS name, i.ino AS ino, i.mode AS mode FROM fs_dentry d JOIN fs_inode i ON i.ino = d.ino WHERE d.parent_ino = ? AND d.id > ? ORDER BY d.id LIMIT 512').all(dir.ino, Math.max(0, off - 2));
      for (const e of rows) { if (!fits(e.name)) break; put(e, e.id + 2, e.name); }
      w.v.setUint32(start, w.at - start - 4, true);
    },
    async 120(m) { const n = m.u32(); fid(n); clunk(n); },   // Tclunk
    async 122(m) {      // Tremove: fid (clunked whatever happens)
      const n = m.u32(), f = fid(n);
      try {
        const d = await q('SELECT parent_ino, name FROM fs_dentry WHERE ino = ? LIMIT 1').get(f.ino); if (!d || f.ino === root) fail(E.PERM);
        await remove(d.parent_ino, d.name, isDir(await inode(f.ino)));
      } finally { clunk(n); }
    },
    async 72(m, w) {    // Tmkdir: dfid name mode gid
      const n = m.u32(), d = fid(n), name = m.str(), mode = m.u32(), gid = m.u32(); await dirOf(n);
      w.qid(await create(d.ino, name, S_IFDIR | (mode & 0o7777), d.uid, gid));
    },
    async 16(m, w) {    // Tsymlink: fid name target gid
      const n = m.u32(), d = fid(n), name = m.str(), target = m.str(), gid = m.u32(); await dirOf(n);
      const r = await create(d.ino, name, S_IFLNK | 0o777, d.uid, gid);
      await q('INSERT INTO fs_symlink (ino, target) VALUES (?, ?)').run(r.ino, target);
      await q('UPDATE fs_inode SET size = ? WHERE ino = ?').run(enc.encode(target).length, r.ino);
      w.qid(await inode(r.ino));
    },
    async 18(m, w) {    // Tmknod: dfid name mode major minor gid
      const n = m.u32(), d = fid(n), name = m.str(), mode = m.u32(), major = m.u32(), minor = m.u32(), gid = m.u32(); await dirOf(n);
      w.qid(await create(d.ino, name, mode, d.uid, gid, (major << 8) | minor));
    },
    async 22(m, w) {    // Treadlink: fid
      const r = await q('SELECT target FROM fs_symlink WHERE ino = ?').get(fid(m.u32()).ino); if (!r) fail(E.INVAL); w.str(r.target);
    },
    async 70(m) {       // Tlink: dfid fid name
      const dn = m.u32(), d = fid(dn), f = fid(m.u32()), name = m.str(); await dirOf(dn);
      if (isDir(await inode(f.ino))) fail(E.PERM);
      if (await lookup(d.ino, name) !== null) fail(E.EXIST);
      await q('INSERT INTO fs_dentry (id, name, parent_ino, ino) VALUES (?, ?, ?, ?)').run(await freeRowId(dbNow(), `${(await pathOf(d.ino)).replace(/\/$/, '')}/${name}`, 'fs_dentry', 'id'), name, d.ino, f.ino);
      const [s, ns] = now(); await q('UPDATE fs_inode SET nlink = nlink + 1, ctime = ?, ctime_nsec = ? WHERE ino = ?').run(s, ns, f.ino); await touchDir(d.ino);
    },
    async 76(m) {       // Tunlinkat: dirfid name flags (AT_REMOVEDIR)
      const dn = m.u32(), d = fid(dn), name = m.str(), flags = m.u32(); await dirOf(dn);
      await remove(d.ino, name, !!(flags & 0x200));
    },
    async 74(m) {       // Trenameat: olddirfid oldname newdirfid newname
      const on = m.u32(), o = fid(on), oldName = m.str(), nn = m.u32(), n = fid(nn), newName = m.str();
      await dirOf(on); await dirOf(nn); await rename(o.ino, oldName, n.ino, newName);
    },
    async 20(m) {       // Trename: fid dfid name
      const f = fid(m.u32()), dn = m.u32(), d = fid(dn), name = m.str(); await dirOf(dn);
      const at = await q('SELECT parent_ino, name FROM fs_dentry WHERE ino = ? LIMIT 1').get(f.ino); if (!at) fail(E.PERM);
      await rename(at.parent_ino, at.name, d.ino, name);
    },
    async 8(m, w) {     // Tstatfs: fid
      fid(m.u32());
      const used = (await q('SELECT COALESCE(SUM((size + ? - 1) / ?), 0) AS n FROM fs_inode').get(chunkSize, chunkSize)).n, files = (await q('SELECT COUNT(*) AS n FROM fs_inode').get()).n;
      const blocks = Math.max(used * 2, 1 << 20);   // (no limit but the host's disk: a size that leaves room)
      w.u32(0x01021997).u32(chunkSize).u64(blocks).u64(blocks - used).u64(blocks - used).u64(files + (1 << 20)).u64(1 << 20).u64(0).u32(255);
    },
    async 50(m) { fid(m.u32()); },                            // Tfsync: each message is its own transaction already
    async 108() {},                                           // Tflush: nothing is in flight
    async 30(m) { fid(m.u32()); fail(E.NODATA); },            // Txattrwalk: no extended attributes
    async 32() { fail(E.OPNOTSUPP); },                        // Txattrcreate
    async 52(m, w) { fid(m.u32()); w.u8(0); },                // Tlock: granted
    async 54(m, w) {    // Tgetlock: nothing holds a lock
      fid(m.u32()); m.u8(); const start = m.u64n(), len = m.u64n(), pid = m.u32(), client = m.str();
      w.u8(2).u64(start).u64(len).u32(pid).str(client);
    },
  };
  const rename = async (fromDir, oldName, toDir, newName) => {
    const ino = await lookup(fromDir, oldName); if (ino === null) fail(E.NOENT);
    if (!newName || newName.includes('/') || newName === '.' || newName === '..') fail(E.INVAL);
    if (fromDir === toDir && oldName === newName) return;
    const r = await inode(ino);
    if (isDir(r)) for (let at = toDir; at !== root; at = await parentOf(at)) if (at === ino) fail(E.INVAL);   // (into itself)
    const there = await lookup(toDir, newName);
    if (there !== null) {
      const t = await inode(there);
      if (isDir(t) && !isDir(r)) fail(E.ISDIR);
      if (!isDir(t) && isDir(r)) fail(E.NOTDIR);
      await remove(toDir, newName, isDir(t));
    }
    await q('UPDATE fs_dentry SET parent_ino = ?, name = ? WHERE parent_ino = ? AND name = ?').run(toDir, newName, fromDir, oldName);
    const [s, ns] = now(); await q('UPDATE fs_inode SET ctime = ?, ctime_nsec = ? WHERE ino = ?').run(s, ns, ino);
    await touchDir(fromDir); if (toDir !== fromDir) await touchDir(toDir);
  };
  const reads = new Set([100, 104, 110, 24, 116, 40, 120, 22, 8, 50, 108, 30, 52, 54]);   // (no writes to the database)

  return {
    get changes() { return changes; },
    async open(memory, fids, n, msize) {
      mem = memory; fidAt = fids; nfids = n; maxSize = msize;
      chunkSize = +((await q("SELECT value FROM fs_config WHERE key = 'chunk_size'").get())?.value || 4096);
    },
    // a T-message at req (len bytes) -> its R-message at reply (at most cap bytes): its length
    async handle(memory, req, len, reply, cap) {
      mem = memory;
      const bytes = new Uint8Array(memory.buffer, req, len).slice(), type = bytes[4], tag = bytes[5] | bytes[6] << 8;
      const out = new Uint8Array(Math.max(cap, 11)), w = new Writer(out), op = ops[type];
      const write = !reads.has(type);
      try {
        if (len < 7) fail(E.INVAL);
        if (!op) fail(E.NOSYS);
        if (write) await dbNow().exec('BEGIN');
        try { await op(new Reader(bytes), w); if (write) { await dbNow().exec('COMMIT'); changes++; } }
        catch (e) { if (write) await dbNow().exec('ROLLBACK').catch(() => {}); throw e; }
        out[4] = type + 1;
      } catch (e) {
        if (!(e instanceof P9Error)) log(`9p: message ${type}: ${e.stack || e.message}`);
        w.at = 7; w.u32(e instanceof P9Error ? e.code : E.IO); out[4] = 7;   // Rlerror
      }
      new DataView(out.buffer).setUint32(0, w.at, true); out[5] = tag & 0xFF; out[6] = tag >> 8;
      new Uint8Array(memory.buffer, reply, w.at).set(out.subarray(0, w.at));
      return w.at;
    },
  };
}

// an answer when there is no server (a page without a state file): Rlerror with that errno
export function p9Refuse(memory, req, reply, code = E.NOSYS) {
  const tag = new Uint8Array(memory.buffer, req + 5, 2).slice(), out = new Uint8Array(memory.buffer, reply, 11), v = new DataView(memory.buffer, reply, 11);
  v.setUint32(0, 11, true); out[4] = 7; out.set(tag, 5); v.setUint32(7, code, true);
  return 11;
}

// the shared folder's inode: `path` in the database, made (with its parents, numbered by their paths) when it is not there
export async function shareRoot(afs, path) {
  const parts = path.split('/').filter(Boolean);
  try { await makeFolder(afs, path); } catch {}   // (a file there: said below)
  const st = await afs.fs.stat('/' + parts.join('/'));
  if (!st.isDirectory()) throw new Error(`SW_9P: ${path} in the state file is not a folder`);
  return st.ino;
}
