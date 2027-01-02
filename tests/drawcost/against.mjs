// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/drawcost/against.mjs <captures>... [--commit C] [--most R] [--here <another web/>]: this tree's page back end against a frozen one's.
// A capture (tests/drawcost/run.sh made it) is drawn again by the back end of the commit in tests/drawcost/frozen and by
// this tree's, in turn, over the same counting device. A line a capture, FAIL where this tree
//   leaves a draw or a dispatch out, or has a WebGPU error
//   asks the device for more: any call more often, or more bytes written, copied or mapped for writing (each the least of five runs). When an
//     upload's buffer is free again and which submits are joined is a matter of time, so of what uploads and submits 2 in 100 more
//     and 8 are let pass
//   takes more than R times as long a frame (default 1.3): the median of five pairs of runs, one after the other
// To ask for less is no fault. A change that has to ask for more says why and moves `frozen` to a commit that has it; so
// does one that changes the ring's records, which the frozen back end then cannot read.
import { execFileSync } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import { fileURLToPath } from 'node:url';
const args = process.argv.slice(2), root = fileURLToPath(new URL('../..', import.meta.url)), option = (n, or) => { const i = args.indexOf(n); return i < 0 ? or : args.splice(i, 2)[1]; };
const commit = option('--commit', fs.readFileSync(path.join(root, 'tests/drawcost/frozen'), 'utf8').split('\n').find((l) => /^[0-9a-f]{40}$/.test(l))), most = +option('--most', 1.3), here = option('--here', path.join(root, 'web')), PAIRS = 5;
const TIMED = new Set(['submit', 'getMappedRange', 'unmap', 'mapAsync', 'createCommandEncoder', 'finish', 'writeBuffer', 'copyBufferToBuffer', 'createBuffer', 'destroy', 'onSubmittedWorkDone']), over = (y, x, n) => y > (TIMED.has(n) ? 1.02 * x + 8 : x);
if (!args.length || !(most > 0) || !commit) { console.error('usage: node tests/drawcost/against.mjs <captures>... [--commit C] [--most R]'); process.exit(2); }
try { execFileSync('git', ['-C', root, 'cat-file', '-e', `${commit}^{commit}`], { stdio: 'ignore' }); } catch { console.error(`tests/drawcost/against.mjs: ${commit} is not in this clone (a shallow one?)`); process.exit(2); }
const old = path.join(root, 'out/drawcost/frozen', commit);
if (!fs.existsSync(path.join(old, 'whole'))) {
  fs.mkdirSync(old, { recursive: true }); execFileSync('tar', ['x', '-C', old], { input: execFileSync('git', ['-C', root, 'archive', commit, 'web'], { maxBuffer: 2 ** 30 }) }); fs.writeFileSync(path.join(old, 'whole'), '');
}
const run = (capture, web) => JSON.parse(execFileSync('node', [path.join(root, 'tests/drawcost/replay.mjs'), capture, '--rounds', '2', '--web', web], { maxBuffer: 2 ** 28, stdio: ['ignore', 'pipe', 'inherit'] }));
const middle = (l) => [...l].sort((a, b) => a - b)[l.length >> 1], time = (j) => { const n = j.frames.length / 2; return middle([0, 1].flatMap((r) => j.frames.slice(r * n + Math.max(0, n - 20), (r + 1) * n))); };
const DREW = /^(draw|dispatch)/; let bad = false;
for (const capture of args) {
  const was = [], is = [], ratio = [];
  for (let k = 0; k < PAIRS; k++) {
    const pair = k & 1 ? [run(capture, here), run(capture, path.join(old, 'web'))].reverse() : [run(capture, path.join(old, 'web')), run(capture, here)];
    was.push(pair[0]); is.push(pair[1]); ratio.push(time(pair[1]) / time(pair[0]));
  }
  // (of draws the first run's: those are the same in each)
  const least = (l, of) => Object.fromEntries([...new Set(l.flatMap((j) => Object.keys(j[of])))].map((n) => [n, Math.min(...l.map((j) => j[of][n] ?? 0))])), of = (l) => ({ ...l[0], calls: least(l, 'calls'), bytes: least(l, 'bytes'), errors: Math.max(...l.map((j) => j.errors)) });
  const a = of(was), b = of(is), faults = [], names = new Set([...Object.keys(a.calls), ...Object.keys(b.calls)]), less = [];
  if (!b.draws || b.draws !== a.draws) faults.push(`${b.draws} draws, ${a.draws} before`);
  if (b.errors) faults.push(`${b.errors} WebGPU errors`);
  for (const n of names) { const [x, y] = [a.calls[n] ?? 0, b.calls[n] ?? 0]; if (over(y, x, n) || y < x && DREW.test(n)) faults.push(`${n} ${y} times, ${x} before`); else if (y < x) less.push(`${n} ${y} for ${x}`); }
  for (const n of Object.keys(b.bytes)) if (b.bytes[n] > 1.02 * (a.bytes[n] ?? 0) + 4194304) faults.push(`${b.bytes[n]} bytes by ${n}, ${a.bytes[n] ?? 0} before`);
  const r = middle(ratio); if (r > most) faults.push(`${r.toFixed(2)} times as long a frame, ${most} at most`);
  bad ||= faults.length > 0;
  console.log(`${path.basename(capture).padEnd(7)} frozen ${faults.length ? 'FAIL' : 'PASS'} (${faults.length ? faults.join('; ') : `${b.draws} draws as ${commit.slice(0, 8)}'s, nothing asked for more often${less.length ? `, less of ${less.length}: ${less.slice(0, 3).join(', ')}` : ''}`}; ${middle(is.map(time)).toFixed(2)} ms a frame, ${middle(was.map(time)).toFixed(2)} before)`);
}
process.exit(bad ? 1 : 0);
