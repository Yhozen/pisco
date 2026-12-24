// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/busy-reader.mjs <command> [args...]: runs the command with pipes for its output, as a tool that reads a
// run's lines does (tools/perf/frames.mjs), and is busy for its first 3 s, from the moment the command is started:
// what it writes in them meets a pipe nobody reads. Prints the command's exit code
// and how much it wrote: `exit <code>; <bytes> bytes, <lines> lines`. For tests/gfx/d3d9-interval.sh's `pipe` part:
// the Node host (web/run-node.mjs) must wait for a full pipe, not fail.
import { spawn } from 'node:child_process';
const [cmd, ...args] = process.argv.slice(2);
const child = spawn(cmd, args, { stdio: ['ignore', 'pipe', 'pipe'] });
let bytes = 0, lines = 0;
for (const s of [child.stdout, child.stderr]) s.on('data', (d) => { bytes += d.length; for (const c of d) if (c === 10) lines++; });
child.on('close', (code) => console.log(`exit ${code}; ${bytes} bytes, ${lines} lines`));
// (not after a while: a command whose lines were out by then met a reader that read, and a host that failed on a
// full pipe passed in 3 runs of 8)
Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 3000);
