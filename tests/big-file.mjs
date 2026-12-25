// SPDX-License-Identifier: GPL-2.0-or-later
// tests/big-file.sh's file: 7.66 GB with nothing in it (a hole, which takes no disk) but marks around 2 GiB, 4 GiB,
// its middle and its end.
//   node tests/big-file.mjs make <file>   it is made; refused, and removed, where the disk keeps no holes
//   node tests/big-file.mjs ranges        the ranges the test reads, "<offset> <length>..."
//   node tests/big-file.mjs size          its size
import fs from 'node:fs'; import crypto from 'node:crypto';
const GiB = 2 ** 30, size = 7_660_000_003, places = [0, 2 * GiB, 4 * GiB, 5 * GiB + 12345, 7 * GiB, size];
const [cmd, file] = process.argv.slice(2);
if (cmd === 'make') {
  const fd = fs.openSync(file, 'w'); fs.ftruncateSync(fd, size);
  // 8 KiB on each side of a place, other bytes at each
  places.forEach((at, i) => { const c = crypto.createCipheriv('aes-128-ctr', Buffer.alloc(16, i + 1), Buffer.alloc(16)), from = Math.max(0, at - 8192); fs.writeSync(fd, c.update(Buffer.alloc(Math.min(size, at + 8192) - from)), 0, undefined, from); });
  fs.closeSync(fd);
  const took = fs.statSync(file).blocks * 512;
  if (took > 64 << 20) { fs.rmSync(file); console.error(`the disk here keeps no holes: ${size} bytes take ${took}`); process.exit(1); }
  console.log(`${size} bytes, ${took} on the disk`);
} else if (cmd === 'ranges') {
  const r = [[0, 5000], [2 * GiB - 3000, 3000], [2 * GiB - 1, 2], [2 * GiB, 4096], [2 * GiB - 600000, 1000000], [4 * GiB - 3000, 3000], [4 * GiB - 1, 2], [4 * GiB, 4096], [4 * GiB - 500000, 1000000], [4 * GiB + 1, 1 << 20], [5 * GiB + 12345 - 77, 777], [7 * GiB - 4096, 8192], [size - 4096, 4096], [size - 1, 1], [3 * GiB + 5, 65536]];
  console.log(r.flat().join(' '));
} else if (cmd === 'size') console.log(size);
else { console.error('node tests/big-file.mjs make <file> | ranges | size'); process.exit(2); }
