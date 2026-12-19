// SPDX-License-Identifier: GPL-2.0-or-later
// tests/pipelines.mjs: web/gpu/pipelines.js, without a GPU (docs/rendering.md#pipelines):
//   - the policies: wait (the default, and what an unknown one is), skip, a budget in milliseconds
//   - a frame's budget: a wait that ends in time, the frame's own work counted, one cut at what is left of the
//     frame's time, none left, a new frame's; the counters of waits and of the time waited
//   - the record: a pipeline drawn with in a frame is counted once a frame, the text is the header and a line each,
//     most used first (then the first met first), at most `max` lines; read back the same; a line that is not a
//     record's is left out, and so is a text of another kind; two records added up
//   - keys and names: a stage's module by name, put back by name (none, when a module is not there); a name's digest
//     and what was done to its translation
//   - the warm-up: the record's pipelines asked for most used first, at most `concurrency` at once, at most `max` of
//     them; the counters of those made, failed, drawn with before and without their shaders
//   - the null back end's count: a pipeline each different (state, topology, strides of the slots read, a strip's
//     index format, targets, depth bias), a draw replayed as state only not counted
const P = await import(new URL('../web/gpu/pipelines.js', import.meta.url));
const { GPU } = await import(new URL('../web/gpu/cmd.gen.js', import.meta.url));
const { leave } = await import(new URL('../web/leave.mjs', import.meta.url));
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; if (fails <= 20) console.log(`FAIL ${what}`); } };
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// ---- the policies ----
check(same(P.pipelinePolicy(), { name: 'wait', budget: Infinity }), 'no policy: wait');
check(same(P.pipelinePolicy('wait'), { name: 'wait', budget: Infinity }), 'wait');
check(same(P.pipelinePolicy(' Skip '), { name: 'skip', budget: 0 }), 'skip, any case');
check(same(P.pipelinePolicy('8'), { name: '8 ms', budget: 8 }), 'a budget of 8 ms');
check(P.pipelinePolicy('soon').name === 'wait' && P.pipelinePolicy('soon').unknown === 'soon', 'an unknown policy: wait, and said');
check(P.pipelinePolicy('-3').name === 'wait', 'a negative budget: wait');

// ---- a frame's budget (a clock of our own): until 10 ms after the last present, its own work counted ----
{
  let now = 0; const clock = () => now;
  const s = P.pipelineStats(), b = new P.FrameBudget(P.pipelinePolicy('10'), s, clock);
  const after = (ms, v) => new Promise((r) => setTimeout(() => { now += ms; r(v); }, 1));
  check(b.waits(), 'a frame starts with its budget');
  check(await b.wait(after(4, 'a')) === true && s.waits === 1 && s.waited === 4 && s.longest === 4, 'a wait in time: counted, 4 ms');
  now += 3;   // (the frame's own work)
  check(b.waits() && b.left() === 3, "3 ms left: the frame's own work counts");
  // a wait longer than what is left: cut when the timer of 3 ms fires (the clock is moved as it would be)
  const slow = new Promise(() => {});
  const t0 = Date.now(); const timed = b.wait(slow); setTimeout(() => { now += 3; }, 0);
  check(await timed === false && Date.now() - t0 < 1000, "a wait past the frame's time is cut");
  check(!b.waits() && s.waits === 2 && s.waited === 7 && s.longest === 4, 'no time left; 2 waits, 7 ms');
  b.present();
  check(b.waits() && b.left() === 10, 'a new frame: 10 ms');
  const w = new P.FrameBudget(P.pipelinePolicy('wait'), P.pipelineStats(), clock);
  check(await w.wait(after(500, 1)) === true && w.waits(), 'wait: no limit');
  const k = new P.FrameBudget(P.pipelinePolicy('skip'), P.pipelineStats(), clock);
  check(!k.waits(), 'skip: never waits');
}

// ---- the record ----
{
  const r = new P.PipelineRecord();
  const A = P.keyOf({ vertex: { module: 'aa', entryPoint: 'main' } }), B = P.keyOf({ vertex: { module: 'bb', entryPoint: 'main' }, fragment: { module: 'cc|s', entryPoint: 'main' } }), C = P.keyOf({ vertex: { module: 'dd' } });
  r.use(A, 1); r.use(A, 1); r.use(A, 2); r.use(B, 0); r.use(C, 5); r.use(C, 6);
  check(r.size === 3 && r.map.get(A).frames === 2 && r.map.get(B).frames === 1, 'a pipeline is counted once a frame');
  const t = r.text();
  const lines = t.trim().split('\n');
  check(lines[0] === P.RECORD && lines.length === 4, 'the header and a line each');
  check(lines[1] === `2 1 ${A}` && lines[2] === `2 5 ${C}` && lines[3] === `1 0 ${B}`, 'most used first, then the first met first');
  check(r.text(2).trim().split('\n').length === 3, 'at most max lines');
  const back = P.PipelineRecord.parse(t);
  check(back.text() === t, 'read back the same');
  check(P.PipelineRecord.parse(`${t}nonsense\n3 1 {not json\n`).size === 3, 'lines that are not a record\'s are left out');
  check(P.PipelineRecord.parse('pisco pipelines 0\n1 0 {}\n').size === 0 && P.PipelineRecord.parse('').size === 0, 'a text of another kind: nothing');
  const sum = new P.PipelineRecord().add(back).add(P.PipelineRecord.parse(`${P.RECORD}\n4 0 ${A}\n`));
  check(sum.map.get(A).frames === 6 && sum.map.get(A).first === 0 && sum.size === 3, 'two records added up');
  check(r.changed, 'a new pipeline changes the record');
}

// ---- keys and names ----
{
  const key = P.keyOf({ layout: 'auto', vertex: { module: 'v1', entryPoint: 'main', buffers: [] }, fragment: { module: 'p1|s', entryPoint: 'main', targets: [{ format: 'rgba8unorm' }] } });
  check(same(P.stageNames(key), ['v1', 'p1|s']), 'the stages\' names');
  const mods = new Map([['v1', { m: 1 }], ['p1|s', { m: 2 }]]);
  const d = P.fromKey(key, mods);
  check(d.vertex.module === mods.get('v1') && d.fragment.module === mods.get('p1|s') && d.fragment.targets[0].format === 'rgba8unorm', 'modules put back by name');
  check(P.fromKey(key, new Map([['v1', {}]])) === null, 'a module not there: none');
  check(same(P.parseName('abc'), ['abc', { shift: false, alias: '' }]) && same(P.parseName('abc|s'), ['abc', { shift: true, alias: '' }])
    && same(P.parseName('abc|a=17=8,20=8|s'), ['abc', { shift: true, alias: '17=8,20=8' }]), 'a name\'s digest, shift and alias');
}

// ---- the warm-up ----
{
  const r = new P.PipelineRecord();
  for (let i = 0; i < 20; i++) for (let f = 0; f <= i; f++) r.use(`{"k":${i}}`, f);   // pipeline i: i + 1 frames
  const asked = []; let inFlight = 0, most = 0;
  const make = (key) => { asked.push(JSON.parse(key).k); inFlight++; most = Math.max(most, inFlight);
    return new Promise((res) => setTimeout(() => { inFlight--; const k = JSON.parse(key).k; res(k === 3 ? null : k === 5 ? undefined : k === 7 ? true : { k }); }, 2)); };
  const s = P.pipelineStats().warm, logged = [];
  await P.warmUp(r, { make, concurrency: 3, max: 15, stats: s, log: (m) => logged.push(m) });
  check(same(asked.slice(0, 3), [19, 18, 17]), `most used first (${asked.slice(0, 3)})`);
  check(asked.length === 15 && !asked.includes(4), 'at most max of them');
  check(most === 3, `at most concurrency at once (${most})`);
  check(s.records === 20 && s.asked === 15 && s.noShader === 0 && s.failed === 1 && s.made === 13 && s.before === 1, `the counters (${JSON.stringify(s)})`);
  const s2 = P.pipelineStats().warm;
  await P.warmUp(r, { make, concurrency: 2, stats: s2 });
  check(s2.asked === 20 && s2.made === 17 && s2.noShader === 1 && s2.failed === 1 && s2.before === 1, `made, without shaders, failed, before (${JSON.stringify(s2)})`);
  check(logged.length === 1 && /13 of the record's 15 pipelines made in [0-9.]+ s, 1 drawn with before, 1 failed$/.test(logged[0]), `said once (${logged})`);
  let stopped = 0; const s3 = P.pipelineStats().warm;
  await P.warmUp(r, { make: async () => { stopped++; return {}; }, stop: () => stopped >= 4, stats: s3 });
  check(s3.asked === 4, 'stop() ends it');
}

// ---- the null back end's count ----
{
  const n = P.nullPipelines(GPU), u = (...a) => Uint32Array.from(a);
  n.pso(1, [0], 0); n.pso(2, [0, 1], 0); n.pso(3, [], 1);
  n.resource(10, 28, 1); n.resource(11, 40, 1);
  const rts = (id, ds) => { const a = new Uint32Array(1 + 16); a[0] = 1; a[1] = 1; a[2] = id; if (ds) { a[9] = 1; a[10] = ds; } return a; };
  const vb = (slot, stride) => u(slot, 1, 4096, 0, 64, stride);
  const draw = (op = GPU.L_DRAW, work = true) => n.word(op, u(3, 1, 0, 0, 0), work);
  n.begin();
  n.word(GPU.L_SET_RTS, rts(10, 11)); n.word(GPU.L_PSO, u(1)); n.word(GPU.L_TOPOLOGY, u(4)); n.word(GPU.L_VB, vb(0, 16));
  draw(); draw();
  check(n.stats.made === 1, 'two draws of the same: one pipeline');
  n.word(GPU.L_VB, vb(1, 32)); draw();
  check(n.stats.made === 1, 'a slot the input layout does not read: the same');
  n.word(GPU.L_VB, vb(0, 32)); draw();
  check(n.stats.made === 2, 'another stride: another');
  n.word(GPU.L_TOPOLOGY, u(5)); n.word(GPU.L_IB, u(0, 0, 64, 57)); draw(GPU.L_DRAW_INDEXED); draw(GPU.L_DRAW);
  check(n.stats.made === 4, 'a strip, indexed and not: two');
  n.word(GPU.L_PSO, u(2)); draw(GPU.L_DRAW, false);
  check(n.stats.made === 4, 'a draw replayed as state only: not counted');
  draw();
  n.word(GPU.L_PSO, u(3)); draw();
  check(n.stats.made === 5, 'another pipeline state; a compute one draws nothing');
  n.word(GPU.L_PSO, u(2)); n.word(GPU.L_DEPTH_BIAS, new Uint32Array(new Float32Array([1, 0, 2]).buffer)); draw();
  check(n.stats.made === 6, 'a depth bias: another');
}

console.log(`${fails ? 'FAIL' : 'PASS'} pipelines: ${checks - fails} of ${checks} checks`);
leave(fails ? 1 : 0);
