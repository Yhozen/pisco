// SPDX-License-Identifier: GPL-2.0-or-later
// A slow disk for a run in Node (tests/file-waits.mjs): node --import tests/slow-reads.mjs web/run-node.mjs ...: a read
// of a file whose name starts with "slow" takes SLOW_READS_MS more, on the thread that reads (each thread of the app
// is a worker, and each loads this).
import fs from 'node:fs'; import path from 'node:path';
const ms = +(process.env.SLOW_READS_MS || 0), slow = new Set(), { openSync, closeSync, readSync } = fs;
fs.openSync = (p, ...a) => { const fd = openSync(p, ...a); if (path.basename(String(p)).startsWith('slow')) slow.add(fd); return fd; };
fs.closeSync = (fd) => { slow.delete(fd); closeSync(fd); };
fs.readSync = (fd, ...a) => { if (slow.has(fd)) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms); return readSync(fd, ...a); };
