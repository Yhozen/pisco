// SPDX-License-Identifier: GPL-2.0-or-later
// tests/replay.mjs: a GPU capture's replay (web/gpu/replay.js) with back ends of our own, on a capture made here (five
// records: two marks, bytes to put, a mark, a present). Each said as ok or FAIL:
// - a back end that reads every record gets each once, in order, with the bytes that come before it already there
// - a present with a period (it waited for the display): the back end gets it with none, and the capture is not changed
// - a back end that writes to memory later than it reads on (a query's count: Ring.owe): the capture's bytes come after
// - a back end that stops at a record, and an onPresent that does not come back: the replay throws within its limit and
//   says where it stands (the record, the tail and the head, the records written)
// - the null back end (web/gpu/null.js, the one tools/gpu-replay.mjs replays with), on records that wait for nothing
//   (Direct3D 9's: a buffer made and destroyed, a mark): it gives the ring's reader no promise for them (ring.js run),
//   so the writer is woken a few times for 3,000 of them, not once a record; its trace (SW_GPU_TRACE) has the lines it
//   had, and SW_GPU_TRACE_FRAME=1 only those between presents 1 and 2
// - a pipeline with the stencil test: the null back end finds one whose depth format has no stencil; the page's
//   (web/gpu/explicit.js, on a device that only notes what it is asked) sets a pipeline and a draw's stencil reference
//   in a pass when they change
// - a pipeline whose fragment stage asks for its target's scale (`override pisco_scale`), recorded in a later pass than
//   a draw that waits for its own pipeline: the page's back end looks ahead meanwhile, and still gives it the scale of
//   the pass it is recorded in
//   node tests/replay.mjs
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { replay, replayMemory } from '../web/gpu/replay.js';
import { startNull } from '../web/gpu/null.js';
import { startExplicit } from '../web/gpu/explicit.js';
import { FrameBudget, pipelinePolicy, pipelineStats } from '../web/gpu/pipelines.js';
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
// a present that waited for the display when it was captured (its fifth word, the period in microseconds) is shown at
// once in a replay; the capture's own bytes stay what they were, and a present of four words is put as it is
{
  const shown = [], window = entry(KIND.WINDOW, [0]), held = entry(KIND.RECORD, [GPU.R_PRESENT, 7, 1, 0, 1, 16667]), capture = Buffer.concat([header, window, held, entry(KIND.RECORD, [GPU.R_PRESENT, 7, 2, 0, 1])]);
  const { memory, ring } = replayMemory({ memoryBytes: 65536 }), r = new Ring(memory, ring);
  r.run((op, at, n) => { if (op === GPU.R_PRESENT) shown.push(Array.from(r.g.u32.subarray(at / 4, (at + n) / 4)).join(' ')); });
  let error = ''; try { await replay({ memory, ring, data: capture, limit: 2 }); } catch (e) { error = e.message; }
  const kept = new DataView(capture.buffer, capture.byteOffset).getUint32(header.length + window.length + held.length - 4, true);
  say(!error && shown.join(', ') === '7 1 0 1 0, 7 2 0 1' && kept === 16667, 'a present that waited for the display is replayed with no period, the capture left as it was', `${shown.join(', ')}; the capture's period ${kept} ${error}`);
}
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

// ---- pipelines with a stencil test, or with a fragment stage that asks for its target's scale ----
const shader = (id, text) => { const b = new TextEncoder().encode(text); return entry(KIND.RECORD, [GPU.R_SHADER, id, b.length], b); };
const pixel = '@fragment fn main() -> @location(0) vec4f { return vec4f(0); }';
const stages = [shader(1, '@vertex fn main() -> @builtin(position) vec4f { return vec4f(0); }'), shader(2, pixel), shader(12, `override pisco_scale: f32 = 1.0;\n${pixel}`)];
// (a triangle list into BGRA8 and the depth format, a uniform block, no vertex buffer. pass: with a stencil test, "equal", what its pass does; fs: the fragment stage)
const pipeline = (id, depth, pass = 0, fs = 2) => rec(GPU.R_PIPELINE, id, 1, fs, 4, 0, 0, 87, 15, 0, 0, 0, 0, 0, 0, 0, depth, depth && 8, 0, 0, 0, 1, 0, 0, pass ? 1 : 0, 0, GPU.BIND_UNIFORM, 16,
  ...(pass ? [0x3011 | pass << 8, 0x3011 | pass << 8, 255 | 255 << 8] : []));
const D24S8 = 45, D32 = 40, end = rec(GPU.R_PRESENT, 0, 1);
const right = await nullRun([...stages, pipeline(3, D24S8), pipeline(4, D24S8, 1), end]), none = await nullRun([...stages, pipeline(3, D32), pipeline(4, D32, 1), end]);
say(!right.error && right.gpu.pipelines === 2 && !right.gpu.errors, 'the null back end: a pipeline with a stencil test', `${right.gpu.pipelines} pipelines, ${right.gpu.errors} inconsistent ${right.error}`);
say(!none.error && none.gpu.errors === 1, 'the null back end: a stencil test with a depth format that has none is inconsistent', `${none.gpu.errors} inconsistent ${none.error}`);

// what the page's back end asks of a device whose pipelines take 20 ms: `calls` in passes (a pipeline by the order they were asked for), `scales` of the pipelines
async function explicitRun(records) {
  const calls = [], scales = [], { memory, ring } = replayMemory({ memoryBytes: 65536 }), r = new Ring(memory, ring), pipes = pipelineStats(); let error = '';
  const pass = new Proxy({}, { get: (_, name) => (...a) => { if (/^(setPipeline|setStencilReference|draw)$/.test(name)) calls.push(name === 'draw' ? 'draw' : `${name === 'setPipeline' ? 'pipeline' : 'reference'} ${a[0]}`); } });
  const device = new Proxy({ limits: { minUniformBufferOffsetAlignment: 256 }, queue: { writeBuffer() {}, submit() {} },
    createShaderModule: () => ({ getCompilationInfo: async () => ({ messages: [] }) }), createRenderPipelineAsync: (d) => { const k = scales.push(d.fragment.constants?.pisco_scale ?? 0); return new Promise((done) => setTimeout(done, 20, k)); },
    createCommandEncoder: () => ({ beginRenderPass: () => { calls.push('pass'); return pass; }, finish() {} }) }, { get: (o, name) => o[name] ?? (() => ({})) });
  Object.assign(globalThis, { GPUShaderStage: {}, GPUBufferUsage: {}, GPUTextureUsage: {} });
  const color = (id, scale) => [id, { id, dim: 2, format: 'bgra8unorm', width: 64, height: 64, mips: 1, scale }];
  const res = new Map([color(7, 2), color(8, 1), [9, { id: 9, dim: 2, format: 'depth24plus-stencil8', width: 64, height: 64, mips: 1 }]]);
  const e = startExplicit({ device, g: r.g, res, view: () => ({}), writeBuf() {}, log: (t) => { error += t; }, stats: {}, texelBytes: () => 4, ring: r, budget: new FrameBudget(pipelinePolicy('wait'), pipes), pipes,
    tables: { FORMATS: { 87: 'bgra8unorm', [D24S8]: 'depth24plus-stencil8' }, VERTEX_FORMATS: {}, BLEND: [], BLEND_OP: [], COMPARE: [], STENCIL_OP: [], TOPOLOGY: {}, ADDRESS: [] } });
  r.run((op, at) => e.handle(op, at));
  try { await replay({ memory, ring, data: Buffer.concat([header, ...records]), limit: 10 }); } catch (x) { error += x.message; }
  return { calls: calls.join(', '), scales, error };
}
const begin = (color, depth) => rec(GPU.R_PASS, color, 0, depth, 0, 0, 0, 0, 0, 0, 0), draw = ([id, ref = 0]) => rec(GPU.R_DRAW, id, ref << GPU.DRAW_STENCIL_REF_SHIFT, 3, 1, 0, 0, 0, 0, 0, 0, 1, 16, 0, 1, 2, 3, 4);
// 3: no stencil test; 4: a test; 5: the same with another operation
const stencil = await explicitRun([...stages, pipeline(3, D24S8), pipeline(4, D24S8, 1), pipeline(5, D24S8, 3), begin(8, 9), ...[[4, 128], [4, 128], [3], [4, 128], [4, 1], [5, 1]].map(draw), begin(8, 9), draw([5, 1])]);
say(!stencil.error && stencil.scales.length === 3 && stencil.calls === 'pass, pipeline 2, reference 128, draw, draw, pipeline 1, draw, pipeline 2, draw, reference 1, draw, pipeline 3, draw, pass, pipeline 3, reference 1, draw',
  'the page\'s back end: a pipeline and a stencil reference are set when they change', `${stencil.scales.length} made; ${stencil.calls} ${stencil.error}`);
// 4 is recorded and drawn in the pass on the scaled target, while the draw of 3 waits; 5, which asks for no scale, is made meanwhile
const scaled = await explicitRun([...stages, begin(8, 0), pipeline(3, 0, 0, 12), draw([3]), begin(7, 0), pipeline(4, 0, 0, 12), draw([4]), pipeline(5, 0), draw([5])]);
say(!scaled.error && scaled.scales.join() === '1,0,2' && scaled.calls === 'pass, pipeline 1, draw, pass, pipeline 3, draw, pipeline 2, draw',
  'and a pipeline made ahead of its draw has the scale of its own pass', `scales ${scaled.scales}; ${scaled.calls} ${scaled.error}`);
leave(failed);
