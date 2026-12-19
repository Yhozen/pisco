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
//   - the record's count of keys new since it was last saved
//   - foresight: a translation's pixel inputs and outputs read from its WGSL, a vertex shader that gives those inputs,
//     the state most drawn with in a record, and a guessed descriptor: the common state's targets where an output's
//     kind fits, plain ones where not (and one sample), a depth buffer where the shader writes depth or has no target;
//     a vertex shader's inputs, and its guessed descriptor: an attribute of each input's kind, a depth buffer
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

// ---- the record's fresh keys ----
{
  const r = new P.PipelineRecord(); r.use('{"a":1}', 0); r.use('{"a":1}', 1); r.use('{"b":2}', 1);
  check(r.fresh === 2, 'fresh: the keys new, not the uses'); r.fresh = 0; r.use('{"a":1}', 2);
  check(r.fresh === 0, 'fresh: none new since it was reset');
}

// ---- foresight ----
{
  const ps = 'struct PsIn {\n  @builtin(position) pos: vec4<f32>,\n  @location(1) @interpolate(linear, centroid) l1: vec4<f32>,\n  @location(3) @interpolate(flat) l3: vec4<u32>,\n}\n'
    + 'struct PsOut {\n  @location(0) t0: vec4<f32>,\n  @location(1) t1: vec4<u32>,\n  @builtin(frag_depth) depth: f32,\n}\n@fragment\nfn main(i: PsIn) -> PsOut {\n  var o: PsOut;\n  return o;\n}\n';
  const io = P.pixelIo(ps);
  check(same(io.inputs, [{ location: 1, interpolation: 'linear, centroid', type: 'vec4<f32>' }, { location: 3, interpolation: 'flat', type: 'vec4<u32>' }]), 'pixelIo: the inputs at their locations, a builtin not');
  check(same(io.outputs.map((o) => [o.location, o.type]), [[0, 'vec4<f32>'], [1, 'vec4<u32>']]) && io.depth, 'pixelIo: the outputs, and depth written');
  const vs = P.vertexFor(io);
  check(vs.includes('@location(1) @interpolate(linear, centroid) l1: vec4<f32>') && vs.includes('@location(3) @interpolate(flat) l3: vec4<u32>') && vs.includes('@builtin(position)') && vs.includes('@vertex'), 'vertexFor: what the pixel shader takes, as it takes it');
  check(same(P.pixelIo('').inputs, []) && !P.pixelIo('').depth, 'pixelIo: nothing in another kind of WGSL');
  const key = (fmt, depth, frames) => [frames, JSON.stringify({ layout: 'auto', vertex: { module: 'v' }, primitive: { topology: 'triangle-list', cullMode: 'back', frontFace: 'cw' }, multisample: { count: 1, mask: 4294967295, alphaToCoverageEnabled: false },
    fragment: { module: 'p|s', targets: [{ format: fmt, writeMask: 15 }] }, ...(depth ? { depthStencil: { format: depth, depthWriteEnabled: true, depthCompare: 'less' } } : {}) })];
  const rec = P.PipelineRecord.parse(['pisco pipelines 1', ...[key('bgra8unorm', null, 5), key('rg11b10ufloat', 'depth24plus-stencil8', 3), key('rg11b10ufloat', 'depth24plus-stencil8', 4), '7 0 {"layout":"auto","vertex":{"module":"v"}}'].map(([f, k]) => `${f} 0 ${k}`)].join('\n'));
  const c = P.commonState(rec);
  check(c.targets[0].format === 'rg11b10ufloat' && c.depthStencil.format === 'depth24plus-stencil8' && c.primitive.cullMode === 'back', 'commonState: the state of the most frames (7 against 5; a pipeline without a pixel stage not counted)');
  check(P.commonState(new P.PipelineRecord()) === null, 'commonState: none in an empty record');
  const d = P.guessDescriptor(io, c);
  check(d.fragment.targets[0].format === 'rg11b10ufloat' && d.fragment.targets[1].format === 'rgba32uint' && d.multisample.count === 1, 'guessDescriptor: the common target where the kind fits, a plain uint one where not');
  check(d.depthStencil.format === 'depth24plus-stencil8' && d.primitive.cullMode === 'back' && d.primitive.topology === 'triangle-list', 'guessDescriptor: the common depth and primitive');
  const plain = P.guessDescriptor(io, null);
  check(plain.fragment.targets[0].format === 'rgba16float' && plain.depthStencil?.format === 'depth32float' && plain.depthStencil.depthWriteEnabled === true, 'guessDescriptor without a common state: plain targets, a depth buffer for the depth written');
  const none = P.guessDescriptor({ inputs: [], outputs: [], depth: false }, null);
  check(none.fragment.targets.length === 0 && none.depthStencil?.format === 'depth32float', 'guessDescriptor: no output, a depth buffer to draw into');
  const gap = P.guessDescriptor({ inputs: [], outputs: [{ location: 2, type: 'vec4<f32>' }], depth: false }, null);
  check(same(gap.fragment.targets.map((t) => t && t.format), [null, null, 'rgba16float']) && !gap.depthStencil, 'guessDescriptor: no target where there is no output');
  // the vertex buffers: an input layout's elements matched by semantic, with the draw's strides and without them
  const fmt = (f) => ({ 6: ['float32x3', 12], 16: ['float32x2', 8], 28: ['unorm8x4', 4], 10: ['float16x4', 8] })[f];
  const el = (name, index, format, slot, offset, instance = false) => ({ name, index, format, slot, offset, instance });
  const els = [el('POSITION', 0, 6, 0, 0), el('TexCoord', 0, 16, 0, 0xFFFFFFFF), el('COLOR', 0, 28, 0, 20), el('WORLD', 1, 10, 2, 0, true)];
  const ins = [{ semantic: 'Position', index: 0, location: 0 }, { semantic: 'TEXCOORD', index: 0, location: 2 }, { semantic: 'WORLD', index: 1, location: 5 }];
  const bufs = (strides) => P.vertexBuffers(els, ins, fmt, strides);
  const attrs = [[{ shaderLocation: 0, offset: 0, format: 'float32x3' }, { shaderLocation: 2, offset: 12, format: 'float32x2' }], [], [{ shaderLocation: 5, offset: 0, format: 'float16x4' }]];
  check(same(bufs([32, 32, 32, 64]), [{ arrayStride: 32, stepMode: 'vertex', attributes: attrs[0] }, { arrayStride: 0, attributes: [] }, { arrayStride: 64, stepMode: 'instance', attributes: attrs[2] }]), "vertexBuffers: the draw's strides, an offset after the element before, an empty slot between, an element the shader does not take left out");
  check(same(bufs(null).map((b) => b.arrayStride), [24, 0, 8]), "vertexBuffers without strides: a slot's end (with the element the shader does not take)");
  check(same(P.vertexBuffers([], [], fmt), []), 'vertexBuffers: no elements, no buffers');
  const vd = P.guessVertexDescriptor(bufs(null));
  check(same(vd.vertex.buffers, bufs(null)) && !vd.fragment && vd.depthStencil.format === 'depth32float', 'guessVertexDescriptor: those buffers, a depth buffer, no pixel stage');
  // the input signature of a container: a layout's and the shaders' it fits
  const dxbc = (tag, entries) => {
    const v1 = tag === 'ISG1', step = v1 ? 32 : 24, names = entries.map(([n]) => n + '\0').join(''), size = 8 + step * entries.length + names.length, b = new Uint8Array(36 + 8 + size), dv = new DataView(b.buffer);
    const put = (o, t) => { for (let i = 0; i < t.length; i++) b[o + i] = t.charCodeAt(i); };
    put(0, 'DXBC'); dv.setUint32(28, 1, true); dv.setUint32(32, 36, true); put(36, tag); dv.setUint32(40, size, true); dv.setUint32(44, entries.length, true); dv.setUint32(48, 8, true);
    let at = 8 + step * entries.length;
    entries.forEach(([n, ix, reg], i) => { const e = 52 + step * i + (v1 ? 4 : 0); dv.setUint32(e, at, true); dv.setUint32(e + 4, ix, true); dv.setUint32(e + 16, reg, true); put(44 + at, n); at += n.length + 1; });
    return b;
  };
  const sig = [['POSITION', 0, 0], ['TEXCOORD', 3, 1]];
  check(P.inputSignature(dxbc('ISGN', sig)) === 'POSITION0,TEXCOORD3' && P.inputSignature(dxbc('ISG1', sig)) === 'POSITION0,TEXCOORD3', 'inputSignature: semantics and indices, of ISGN and ISG1');
  check(P.inputSignature(dxbc('OSGN', sig)) === '' && P.inputSignature(new Uint8Array(8)) === '', 'inputSignature: none without the chunk, or in too short a container');
}

console.log(`${fails ? 'FAIL' : 'PASS'} pipelines: ${checks - fails} of ${checks} checks`);
leave(fails ? 1 : 0);
