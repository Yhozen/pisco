// SPDX-License-Identifier: GPL-2.0-or-later
// tests/replay.mjs: a GPU capture's replay (web/gpu/replay.js) with back ends of our own, on a capture made here (five
// records: two marks, bytes to put, a mark, a present). Each said as ok or FAIL:
// - a back end that reads every record gets each once, in order, with the bytes that come before it already there
// - a back end that writes to memory later than it reads on (a query's count: Ring.owe): the capture's bytes come after
// - a back end that stops at a record, and an onPresent that does not come back: the replay throws within its limit and
//   says where it stands (the record, the tail and the head, the records written)
// - the null back end (web/gpu/null.js, the one tools/gpu-replay.mjs replays with), on records that wait for nothing
//   (Direct3D 9's: a buffer made and destroyed, a mark): it gives the ring's reader no promise for them (ring.js run),
//   so the writer is woken a few times for 3,000 of them, not once a record; its trace (SW_GPU_TRACE) has the lines it
//   had, and SW_GPU_TRACE_FRAME=1 only those between presents 1 and 2
//   node tests/replay.mjs
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { replay, replayMemory } from '../web/gpu/replay.js';
import { startNull } from '../web/gpu/null.js';
import { Ring } from '../web/gpu/ring.js';
import { GPU } from '../web/gpu/cmd.gen.js';
import { KIND, MAGIC, VERSION, entry } from '../web/gpu/capture.js';
import { leave } from '../web/leave.mjs';

const header = new Uint8Array(12); header.set(new TextEncoder().encode(MAGIC)); new DataView(header.buffer).setUint32(8, VERSION, true);
const mark = (s) => entry(KIND.RECORD, [GPU.R_MARK], new TextEncoder().encode(s + '\0'));
const data = Buffer.concat([header, mark('one'), mark('two'), entry(KIND.BYTES, [4096, 0], new Uint8Array([7, 8, 9])), entry(KIND.WINDOW, [0]), mark('three'), entry(KIND.RECORD, [GPU.R_PRESENT, 0, 1])]);
let failed = 0;
const say = (ok, what, more = '') => { console.log(`${ok ? 'ok  ' : 'FAIL'}  ${what}${ok ? '' : `: ${more}`}`); if (!ok) failed = 1; };

async function run({ stopAt = -1, limit = 0.4, owes = false, ...calls } = {}) {
  const { memory, ring } = replayMemory({ memoryBytes: 65536 }), seen = [], r = new Ring(memory, ring);
  r.run((op, at) => {
    if (seen.length === stopAt) return new Promise(() => {});
    if (owes && seen.length === 1) r.owe(new Promise((ok) => { setTimeout(() => { r.g.u8[4096] = 99; ok(); }, 50); }));
    seen.push(op === GPU.R_MARK ? `${r.g.str(at)} ${r.g.u8[4096]}` : op === GPU.R_PRESENT ? 'present' : `record ${op}`);
  });
  const t = performance.now(); let error = '';
  try { await replay({ memory, ring, data, limit, ...calls }); } catch (e) { error = e.message; }
  const ms = performance.now() - t; if (owes) await new Promise((ok) => setTimeout(ok, 100));
  return { seen: seen.join(', '), error, ms, byte: r.g.u8[4096] };
}

const all = await run();
say(!all.error && all.seen === 'one 0, two 0, three 7, present', 'every record once, in order, its bytes before it', `${all.seen} ${all.error}`);
const later = await run({ owes: true });
say(!later.error && later.seen === 'one 0, two 0, three 7, present' && later.byte === 7, 'a back end that owes the memory a write: the bytes are put there after it', `${later.seen} ${later.error}; then ${later.byte}`);
const stop = await run({ stopAt: 2 });
say(/stands still for 0.4 s: the back end is at a record MARK of 16 bytes; tail 24, head 56; 4 of the capture's records written, 0 presents handled, in the window/.test(stop.error) && stop.ms < 5000,
  'a back end that stops at the third record: the replay throws and names it', `${stop.error || 'no error'} (${stop.ms.toFixed(0)} ms)`);
const call = await run({ onPresent: () => new Promise(() => {}) });
say(/stands still for 0.4 s: in onPresent; .* 4 of the capture's records written, 1 presents handled/.test(call.error) && call.ms < 5000, 'an onPresent that does not come back: the same', `${call.error || 'no error'} (${call.ms.toFixed(0)} ms)`);

// the null back end with `env` for its variables (none of the others); woken: the times the writer was woken (the
// tail notified)
const VARS = ['SW_GPU_TRACE', 'SW_GPU_TRACE_FRAME', 'SW_GPU_DRAWS', 'SW_GPU_VERIFY', 'SW_GPU_COUNTS'], outside = VARS.map((k) => process.env[k]);
const setVars = (o) => VARS.forEach((k, i) => { const v = Array.isArray(o) ? o[i] : o[k]; if (v === undefined) delete process.env[k]; else process.env[k] = v; });
async function nullRun(records, env = {}) {
  const { memory, ring } = replayMemory({ memoryBytes: 65536 }), tailAt = ring / 4 + GPU.H_TAIL;
  setVars(env); const gpu = startNull(memory, ring, { log: () => {} }); setVars(outside);
  const notify = Atomics.notify; let woken = 0, error = '';
  Atomics.notify = (a, i, n) => { if (i === tailAt) woken++; return notify(a, i, n); };
  try { await replay({ memory, ring, data: Buffer.concat([header, ...records]), limit: 10 }); } catch (e) { error = e.message; } finally { Atomics.notify = notify; }
  return { gpu, woken, error };
}
const rec = (op, ...w) => entry(KIND.RECORD, [op, ...w]);
const buffer = (id) => rec(GPU.R_RESOURCE, id, 0, 0, 256, 0, 1, 1, 1, 1, 0, 1, 0, 0, 0);   // (Direct3D 9's: no GPU address, no backing)
const many = []; for (let id = 1; id <= 1000; id++) many.push(buffer(id), rec(GPU.R_DESTROY, id), mark(`m${id}`));
const quick = await nullRun([...many, rec(GPU.R_PRESENT, 0, 1)]);
say(!quick.error && quick.gpu.presents === 1 && !quick.gpu.errors && quick.woken <= 10, 'the null back end: 3,000 records that wait for nothing wake the writer a few times, not once each',
  `woken ${quick.woken} times; ${quick.gpu.presents} presents, ${quick.gpu.errors} inconsistent ${quick.error}`);
const file = path.join(os.tmpdir(), `pisco-replay-${process.pid}.trace`), frames = [buffer(5), rec(GPU.R_DESTROY, 5), rec(GPU.R_PRESENT, 0, 1), mark('one'), rec(GPU.R_PRESENT, 0, 2)];
const traced = async (env) => { const r = await nullRun(frames, { SW_GPU_TRACE: file, ...env }); const t = fs.readFileSync(file, 'utf8').split('\n').filter(Boolean); fs.rmSync(file); return { ...r, t }; };
const lines = (t, want) => t.length === want.length && want.every((re, k) => re.test(t[k]));
const whole = await traced({}), one = await traced({ SW_GPU_TRACE_FRAME: '1' });
say(!whole.error && lines(whole.t, [/^resource 5 dim 0 format 0 256x1x1 mips 1 flags 0 heap 1$/, /^destroy 5$/, /^present 0 token 1$/, /^sent 0 bytes in 0 writes: /, /^record MARK \(4 bytes\)$/, /^present 0 token 2$/, /^sent /]),
  'its trace: a line a record, and what was sent at each present', `${whole.error} ${JSON.stringify(whole.t)}`);
say(!one.error && lines(one.t, [/^sent /, /^record MARK \(4 bytes\)$/, /^present 0 token 2$/]), 'SW_GPU_TRACE_FRAME=1: the lines between presents 1 and 2', `${one.error} ${JSON.stringify(one.t)}`);
leave(failed);
