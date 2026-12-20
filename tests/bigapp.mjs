// SPDX-License-Identifier: GPL-2.0-or-later
// tests/bigapp.sh's helper, for an app of gigabytes made on the fly (docs/images.md#large-apps):
//   node tests/bigapp.mjs make <folder> <MB>          its files: pseudo-random (AES-CTR from each file's name, so the
//                                                     same every time), a large one (big.bin, an eighth of them), many
//                                                     of 1 to 48 MB, small ones, an empty one, a long name; config.ini
//   node tests/bigapp.mjs tree <folder> <at>          the tree digest of the folder's files put at <at> (docs/spec/image.md)
//   node tests/bigapp.mjs expect <folder>             what fixtures/bigread prints of each file: "file <path> <size> <hash>"
//   node tests/bigapp.mjs ranges <file> <o> <l>...    and of those ranges of a file: "range <offset> <length> <hash>"
// Each file is read a MiB at a time.
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto';
const [cmd, ...a] = process.argv.slice(2);
const MiB = 1 << 20;
const walk = (dir, rel = '', out = { files: [], dirs: [] }) => {
  for (const e of fs.readdirSync(path.join(dir, rel), { withFileTypes: true }).sort((x, y) => (x.name < y.name ? -1 : 1))) {
    const r = rel ? `${rel}/${e.name}` : e.name;
    if (e.isDirectory()) { out.dirs.push(r); walk(dir, r, out); } else out.files.push(r);
  }
  return out;
};
// each MiB of a file, in turn
const chunks = function* (p, from = 0, len = Infinity) {
  const fd = fs.openSync(p, 'r'), b = Buffer.alloc(MiB);
  try { for (let at = from, left = len; left > 0;) { const n = fs.readSync(fd, b, 0, Math.min(MiB, left), at); if (!n) break; yield b.subarray(0, n); at += n; left -= n; } } finally { fs.closeSync(fd); }
};
// fixtures/bigread's hash: FNV-1a over 32-bit little-endian words (MiB chunks keep them whole; the last is padded)
const fnv = (p, from, len) => {
  let h = 2166136261, n = 0;
  for (const b of chunks(p, from, len)) {
    const w = b.length >> 2, u = new Uint32Array(b.buffer, b.byteOffset, w);
    for (let i = 0; i < w; i++) h = Math.imul(h ^ u[i], 16777619) >>> 0;
    if (b.length & 3) { let x = 0; for (let i = b.length & ~3, s = 0; i < b.length; i++, s += 8) x |= b[i] << s; h = Math.imul(h ^ x, 16777619) >>> 0; }
    n += b.length;
  }
  return [n, h.toString(16).padStart(8, '0')];
};
if (cmd === 'make') {
  const [dir, mb] = [a[0], +a[1]];
  const bytes = (name, size) => {
    const p = path.join(dir, name); fs.mkdirSync(path.dirname(p), { recursive: true });
    const key = crypto.createHash('sha256').update(name).digest();
    const c = crypto.createCipheriv('aes-128-ctr', key.subarray(0, 16), key.subarray(16, 32)), zero = Buffer.alloc(MiB), fd = fs.openSync(p, 'w');
    for (let left = size; left > 0; left -= MiB) fs.writeSync(fd, c.update(zero.subarray(0, Math.min(MiB, left))));
    fs.closeSync(fd);
  };
  fs.writeFileSync(path.join(dir, 'config.ini'), '[bigapp]\r\nname=bigapp\r\n');
  let left = mb * MiB;
  const big = Math.floor(left / 8) + 12345; bytes('big.bin', big); left -= big;
  // many files of 1 to 48 MB (above 64 MiB they would have hashes by piece: from a drive.json these are fetched whole by the page)
  for (let i = 0; left > 64 * 1024; i++) { const s = Math.min(left, MiB + ((i * 7919) % 47) * MiB + i * 131); bytes(`data/${String(i % 16).padStart(2, '0')}/part-${String(i).padStart(4, '0')}.bin`, s); left -= s; }
  for (let i = 0; i < 64; i++) bytes(`small/s${i}.txt`, 1 + i * 61);
  fs.writeFileSync(path.join(dir, 'small/empty.dat'), '');
  bytes(`${'a long folder name '.repeat(4).trim()}/${'and a long file name '.repeat(4).trim()}.bin`, 3 * MiB + 7);
  const w = walk(dir); let total = 0; for (const f of w.files) total += fs.statSync(path.join(dir, f)).size;
  console.log(`${w.files.length} files, ${total} bytes in ${dir}`);
} else if (cmd === 'tree') {
  const [dir, at] = a, w = walk(dir), lines = [];
  const parts = at.split('/'); for (let i = 1; i <= parts.length; i++) lines.push([parts.slice(0, i).join('/'), 'd', '-']);
  for (const d of w.dirs) lines.push([`${at}/${d}`, 'd', '-']);
  for (const f of w.files) { const h = crypto.createHash('sha256'); for (const b of chunks(path.join(dir, f))) h.update(b); lines.push([`${at}/${f}`, 'f', h.digest('hex')]); }
  lines.sort((x, y) => Buffer.compare(Buffer.from(x[0]), Buffer.from(y[0])));
  console.log(`sha256:${crypto.createHash('sha256').update(lines.map(([p, t, d]) => `${t}\t${d}\t${p}\n`).join('')).digest('hex')}`);
} else if (cmd === 'expect') {
  const dir = a[0];
  let n = 0, all = 0;
  for (const f of walk(dir).files) { const [size, h] = fnv(path.join(dir, f)); console.log(`file ${f} ${size} ${h}`); n++; all += size; }
  console.log(`files ${n} ${all}`);
} else if (cmd === 'ranges') {
  const [p, ...r] = a;
  for (let i = 0; i + 1 < r.length; i += 2) { const [n, h] = fnv(p, +r[i], +r[i + 1]); console.log(`range ${r[i]} ${n} ${h}`); }
} else { console.error('node tests/bigapp.mjs make|tree|expect|ranges ...'); process.exit(2); }
