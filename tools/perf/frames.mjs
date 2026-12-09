#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// tools/perf/frames.mjs <log> -- <command> [args...]: runs the command (a session: `pisco run <image> --session ...`
// with SW_CLOCK set) and stamps each of its `pisco: checkpoint <name> frame <n>` lines (web/run-node.mjs prints them on
// stderr) and its `pisco: session done` line with the wall time and the CPU time spent so far, in milliseconds:
//   checkpoint <name> frame <n>: <the rest> | wall <ms> cpu <ms>
// on stdout, one line each as it comes. The CPU time is that of the command and every process under it (Linux's
// /proc; elsewhere `cpu -`). Everything the command prints goes to <log>. Exit status: the command's. Nothing of the
// app changes: the lines are the ones it prints anyway (tools/perf/ab.sh reads them).
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import readline from 'node:readline';

const [log, dash, ...cmd] = process.argv.slice(2);
if (!log || dash !== '--' || !cmd.length) { console.error('usage: frames.mjs <log> -- <command> [args...]'); process.exit(2); }
const out = fs.createWriteStream(log);
const linux = process.platform === 'linux';
const tick = linux ? 1000 / Number(execFileSync('getconf', ['CLK_TCK']).toString().trim() || 100) : 0;

// the CPU time (ms) of pid and the processes under it, all their threads: each thread's time on a CPU in ns
// (/proc/<pid>/task/<tid>/schedstat), or the process's user and system time in clock ticks if that is more: the
// ticks (10 ms, coarse for a window of a few hundred ms) keep the time of threads that have ended, which the
// threads' own counts lose, so the sum never goes back
function threads(p) {
  let sum = 0;
  try { for (const t of fs.readdirSync(`/proc/${p}/task`)) sum += Number(fs.readFileSync(`/proc/${p}/task/${t}/schedstat`, 'latin1').split(' ')[0]) / 1e6; }
  catch { return null; }
  return sum;
}
function cpu(root) {
  if (!linux) return '-';
  const parent = new Map(), used = new Map();
  for (const p of fs.readdirSync('/proc')) {
    if (!/^\d+$/.test(p)) continue;
    let s; try { s = fs.readFileSync(`/proc/${p}/stat`, 'latin1'); } catch { continue; }
    const f = s.slice(s.lastIndexOf(')') + 2).split(' ');   // (the name may hold spaces) state ppid ... utime stime
    parent.set(+p, +f[1]); used.set(+p, (+f[11] + +f[12]) * tick);
  }
  let sum = 0;
  for (const [p, t] of used) { for (let q = p; q; q = parent.get(q)) if (q === root) { sum += Math.max(threads(p) ?? 0, t); break; } }
  return sum.toFixed(1);
}

const t0 = performance.now();
const child = spawn(cmd[0], cmd.slice(1), { stdio: ['ignore', 'pipe', 'pipe'] });
child.stdout.pipe(out, { end: false });
const lines = readline.createInterface({ input: child.stderr });
lines.on('line', (l) => {
  if (/^pisco: (checkpoint \S+ frame \d+|session done)/.test(l)) {
    const wall = Math.round(performance.now() - t0);
    console.log(`${l.slice(7)} | wall ${wall} cpu ${cpu(child.pid)}`);
  }
  out.write(l + '\n');
});
child.on('close', (code, signal) => { out.end(); process.exitCode = code ?? (signal ? 128 : 1); });
for (const s of ['SIGINT', 'SIGTERM']) process.on(s, () => child.kill(s));
