// SPDX-License-Identifier: GPL-2.0-or-later
// tests/replay.mjs: a GPU capture's replay (web/gpu/replay.js) with back ends of our own, on a capture made here (five
// records: two marks, bytes to put, a mark, a present). Each said as ok or FAIL:
// - a back end that reads every record gets each once, in order, with the bytes that come before it already there
// - a back end that writes to memory later than it reads on (a query's count: Ring.owe): the capture's bytes come after
// - a back end that stops at a record, and an onPresent that does not come back: the replay throws within its limit and
//   says where it stands (the record, the tail and the head, the records written)
//   node tests/replay.mjs
import { replay, replayMemory } from '../web/gpu/replay.js';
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
leave(failed);
