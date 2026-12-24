// SPDX-License-Identifier: GPL-2.0-or-later
// tests/vfs/host.mjs <module> <case> [arguments]: runs one case of tests/vfs/cases.c with a host of its own: WASI, and
// the functions rt/vfs.c asks of a host (docs/spec/host.md), over a few small files. Environment: VFS_EXE (the app's
// SW_EXE), VFS_MAX_MIB (the memory's maximum, default 256).
// The app's folder has readme.txt, x.dll, data/a.txt and big.dat (100 MiB of 0xEE) and huge.dat (4 GiB and 100 bytes),
// whose bytes are made as they are asked for; its drive C: has readme.txt and app/data/a.pak. The store has
// pls/small.sav, pls/profile/slot1.sav, and pls/kept.dat (100 MiB of 0x4B).
// A copy is written where the app says, as web/run-node.mjs and the page do. One asked to an address below 64 KiB or
// past the memory's end is to no block of the app's: it is said and the run ends with status 1.
// What the app tells the host to keep or to forget is printed, in the order it comes.
import { WASI } from 'node:wasi';
import fs from 'node:fs';
const [, , wasmFile, ...args] = process.argv;
const say = (s) => fs.writeSync(1, s + '\n');   // (in order with what the module writes)
const big = 100 << 20, huge = 2 ** 32 + 100;
const env = process.env.VFS_EXE ? { SW_EXE: process.env.VFS_EXE } : {};
const wasi = new WASI({ version: 'preview1', args: ['vfs', ...args], env });
const memory = new WebAssembly.Memory({ initial: 1024, maximum: +(process.env.VFS_MAX_MIB ?? 256) * 16, shared: true });
const u8 = () => new Uint8Array(memory.buffer);
const text = (p, n) => Buffer.from(u8().subarray(p, p + n)).toString();
const game = { '': null, 'data': null, 'data/a.txt': 'hello-a', 'readme.txt': 'readme', 'x.dll': 'dll', 'big.dat': big, 'huge.dat': huge,
  'c:': null, 'c:/readme.txt': 'root readme', 'c:/app': null, 'c:/app/bin': null, 'c:/app/data': null, 'c:/app/data/a.pak': 'pak' };
const store = [{ name: 'pls/small.sav', data: 'a save' }, { name: 'pls/profile/slot1.sav', data: 'slot one' }, { name: 'pls/kept.dat', fill: 0x4B, size: big }];
const sizeOf = (f) => (typeof f === 'number' ? f : f.length);
// `len` bytes for the app at `to`: only into its memory, above the first 64 KiB (address 0 is what a failed malloc gives)
const copy = (what, to, len, bytes) => {
  if (to < 65536 || to + len > memory.buffer.byteLength) { say(`  host: asked to copy ${len} bytes of ${what} to address ${to}, where the app has no block (its memory is ${memory.buffer.byteLength >> 20} MiB)`); process.exit(1); }
  if (typeof bytes === 'number') u8().fill(bytes, to, to + len); else u8().set(bytes, to);
};
const list = (dir) => { const pre = dir ? dir + '/' : ''; return Object.keys(game).filter((k) => k && k.startsWith(pre) && !k.slice(pre.length).includes('/') && k !== 'c:').map((k) => k.slice(pre.length) + (game[k] === null ? '/' : '')).join('\n'); };
const host = {
  stat: (name, n) => { const t = text(name, n); return !(t in game) ? -1n : game[t] === null ? -2n : BigInt(sizeOf(game[t])); },
  mtime: () => 0n,
  list: (name, n, buf, cap) => { const b = Buffer.from(list(text(name, n)) + '\n'); if (b.length <= 1) return 0; if (cap >= b.length) u8().set(b, buf); return b.length; },
  read_file: (name, nlen, off, len, dst) => {
    const t = text(name, nlen), f = game[t]; if (f === undefined || f === null) return 0;
    const at = Number(off), l = Math.max(0, Math.min(Number(len), sizeOf(f) - at));
    copy(t, Number(dst), l, typeof f === 'number' ? 0xEE : Buffer.from(f).subarray(at, at + l));
    return l;
  },
  store_info: (i, name, cap) => { const f = store[i]; if (!f) return -1n; const b = Buffer.from(f.name + '\0'); if (b.length <= cap) u8().set(b, name); return BigInt(f.data ? f.data.length : f.size); },
  store_read: (i, dst) => { const f = store[i]; copy(f.name, dst, f.data ? f.data.length : f.size, f.data ? Buffer.from(f.data) : f.fill); },
  store_read_at: (i, off, len, dst) => { const f = store[i], size = f.data ? f.data.length : f.size, at = Number(off), l = Math.max(0, Math.min(len, size - at)); copy(f.name, dst, l, f.data ? Buffer.from(f.data).subarray(at, at + l) : f.fill); return l; },
  store_time: () => 0n,
  store_save: (name, len, data, n) => say(`  host: keep ${text(name, len)}, ${n} bytes "${text(data, Math.min(n, 16))}"`),
  store_remove: (name, len) => say(`  host: forget ${text(name, len)}`),
};
const inst = await WebAssembly.instantiate(await WebAssembly.compile(fs.readFileSync(wasmFile)), { wasi_snapshot_preview1: wasi.wasiImport, host, env: { memory } });
try { process.exitCode = wasi.start({ exports: { memory, _start: inst.exports._start } }) ?? 0; }   // (the memory is imported, and WASI looks for it among the exports)
catch (e) { say(`  the module stopped: ${e.constructor.name}: ${e.message}`); process.exitCode = 1; }
