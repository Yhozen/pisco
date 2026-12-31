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
//   - the warm-up: the record's pipelines asked for in the order they were first met, then most used first, at most
//     `concurrency` at once, at most `max` of them (the least used are left out, however early they were met); the
//     counters of those made, failed, drawn with before and without their shaders
//   - a shader from its two files, or why it cannot be had (no such file, another answer, a request that failed or was
//     cut short, not JSON), said once a shader for the first few; the record of pipelines an image ships: read, none,
//     one that breaks off
//   - the record's count of keys new since it was last saved
//   - the shader modules kept: one a pipeline is being made of stays, whatever its age; of the others the last used
//     stay, and the oldest is let go first, once; a stage without letGo is left alone; when a
//     collection is asked for
//   - the null back end's count: one pipeline for each state drawn with; a resource destroyed is forgotten (its id as
//     a target is unknown after), not kept for the run (six buffers made and destroyed a frame in Narbacular Drop)
//   - foresight: a translation's pixel inputs and outputs read from its WGSL, a vertex shader that gives those inputs,
//     the state most drawn with in a record, and a guessed descriptor: the common state's targets where an output's
//     kind fits, plain ones where not (and one sample), a depth buffer where the shader writes depth or has no target
//   - what a device is asked for a compute shader's thread group, and which limit a shader is over
//     (web/gpu/compute-limits.js); and as large a texture as the adapter has (web/browser/gpu-device.js)
//   - a Direct3D 11 pipeline's own layout (web/gpu/layouts.js): whose pipelines get one, by the pipeline state's id; the
//     entry of each kind of binding, the constant buffers at dynamic offsets; the textures read through a sampler;
//     what both stages read; and when WebGPU's own is taken (no constants, more than the device allows, a binding of
//     another kind, constants in a group with something else)
//   - geometry shaders joined to a vertex shader that make triangles (web/gpu/dxbc2wgsl.js): how many calls a primitive
//     takes, and the vertex and index buffers they read
//   - a vertex buffer's slot (web/gpu/backend.js, vertexSlot): one told what it has stays the same object, with the
//     place found for it; another address, size or stride alone makes a new one
//   - the null back end's count: a pipeline each different (state, topology, strides of the slots read, a strip's
//     index format, targets, depth bias), a draw replayed as state only not counted
//   - what a back end that waits sees of the ring (web/gpu/ring.js, ahead): the records after the one being run, each
//     once, those written since, across the ring's end; none when the app has written none; the same when the last
//     look was 2 GiB or more of the ring ago, or 4 GiB, where its place is between the reader and the writer again;
//     and over place 2^32, where a place wraps: the writer at it, the reader before it and the last look after it, one
//     walk over it
//   - tools/pipelines-record.mjs: two records made into one, its shaders that have no translation, and what is no record
//     refused with its line (another version, a text cut short, a module with another name than a digest, a text)
//   - Direct3D 9's record (tools/d3d9-record.mjs): out of a log and out of a record, the stages and pipelines of two
//     runs once each with the places put right, a stage no pipeline has left out, another version refused; two runs
//     in one text as two texts
const P = await import(new URL('../web/gpu/pipelines.js', import.meta.url));
const { GPU } = await import(new URL('../web/gpu/cmd.gen.js', import.meta.url));
const { merge, lacking, fault } = await import(new URL('../tools/pipelines-record.mjs', import.meta.url));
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

// ---- the shader modules kept ----
{
  const gone = [], stage = (name) => ({ letGo: () => { gone.push(name); return {}; } }), [a, b, c, d] = ['a', 'b', 'c', 'd'].map(stage), k = new P.KeptModules({ keep: 2 });
  k.hold([a, b]); k.hold([a, c]); k.hold([a, d]);
  k.release([a, b]); k.release([a, c]);
  check(same(gone, []) && k.recent.size === 2, 'two that are done with stay');
  k.release([a, d]);
  check(same(gone, ['b', 'c']), `those used longest ago go, not one with more pipelines (${gone})`);
  k.hold([c]); k.hold([b]); k.release([b]);
  check(same(gone, ['b', 'c', 'a']) && k.held.size === 1, 'one a pipeline is being made of is not let go, nor counted among those kept');
  k.hold([{}, a]); k.release([{}, a]); k.release([c]);
  check(same(gone, ['b', 'c', 'a', 'd', 'b']) && k.held.size === 0, `then the oldest again, made again meanwhile or not (${gone})`);
  // a collection is asked for when many are let go and still there, one at a time; not again where it is refused
  let asked = 0, answer; const m = new P.KeptModules({ keep: 0, many: 2, collect: () => { asked++; return new Promise((ok, no) => { answer = [ok, no]; }); } });
  const go = () => { m.hold([a]); m.release([a]); };
  go(); check(asked === 0, 'one let go: no collection'); go(); go(); check(asked === 1 && m.waiting === 3, `asked once while it runs (${asked})`);
  answer[0](); await new Promise((r) => setTimeout(r)); m.waiting = 0; go(); check(asked === 1, 'not again when they were collected'); go(); check(asked === 2, 'again for the next many');
  answer[1](new Error('no')); await new Promise((r) => setTimeout(r)); go(); check(asked === 2 && m.waiting === 3, 'refused: not asked again');
}

// ---- the ring, looked at ahead of the record being run ----
{
  const { Ring } = await import(new URL('../web/gpu/ring.js', import.meta.url));
  const pages = Math.ceil((4 * GPU.H_WORDS + GPU.RING_BYTES + GPU.RING_TAIL) / 65536);
  const memory = new WebAssembly.Memory({ initial: pages, maximum: pages, shared: true }), i32 = new Int32Array(memory.buffer), SIZE = GPU.RING_BYTES;
  const from = (SIZE - 48) >>> 0;   // (the third record goes past the ring's end: a GPU_R_WRAP fills what is left)
  i32[GPU.H_HEAD] = i32[GPU.H_TAIL] = from;
  const ring = new Ring(memory, 0), data = GPU.H_WORDS;
  let head = from;
  const put = (op, bytes) => { i32[data + (head % SIZE) / 4] = op; i32[data + (head % SIZE) / 4 + 1] = bytes; head += bytes; };
  const seen = [], look = () => { const at = seen.length; ring.ahead((op, a, place) => seen.push([op, a, place])); return seen.slice(at).map((x) => x[0]); };
  put(GPU.R_DRAW, 16); i32[GPU.H_HEAD] = head;
  check(same(look(), []), 'nothing after the record being run');
  put(GPU.R_SHADER, 16); i32[GPU.H_HEAD] = head;
  check(same(look(), [GPU.R_SHADER]) && seen[0][2] === from + 16 && seen[0][1] === 4 * data + SIZE - 32 + 8, 'a record written since, its place and where its words are');
  put(GPU.R_WRAP, 16); put(GPU.R_PIPELINE, 24); i32[GPU.H_HEAD] = head;
  check(same(look(), [GPU.R_PIPELINE]) && seen[1][1] === 4 * data + 8, "past the ring's end, the filler left out");
  check(same(look(), []), 'each record once');
  put(GPU.R_DRAW, 16); put(GPU.R_SHADER, 16); i32[GPU.H_HEAD] = head; ring.at = from + 16 + 16 + 16 + 24;   // (the reader went on, to the first of these)
  check(same(look(), [GPU.R_SHADER]), 'from the record after the one being run, not from where the last look ended');
  // nothing looked at for long: 2 GiB and more of the ring later (a menu at 7,000 frames a second is there in 7 s) the
  // place the last look ended at is no place to begin from. What the ring holds is old records, without an end
  for (let k = 0; k < SIZE / 4; k += 2) { i32[data + k] = GPU.R_DRAW; i32[data + k + 1] = 16; }
  for (const gone of [2 ** 31 - 64, 2 ** 31 + 64, 2 ** 32 - 64]) {
    ring.at = (ring.looked + gone) >>> 0; i32[GPU.H_HEAD] = ring.at + 48; let n = 0, last = 0;
    try { ring.ahead((op, a, place) => { last = place; if (++n > 9) throw new Error('without an end'); }); } catch (e) { n = e.message; }
    check(n === 2 && last === ((ring.at + 32) >>> 0), `${gone} bytes after the last look: the two records there are (${n})`);
  }
  // 4 GiB of the ring later that place is between the reader and the writer again, here in the middle of a record,
  // where the words read as a record of no length. The reader, which got there a record at a time, took it along
  {
    const was = 4096 + 32, now = (was + 2 ** 32 - 32) >>> 0, w = data + (now % SIZE) / 4;
    ring.here(was); ring.looked = was;
    for (let k = 0; k < 3; k++) { i32[w + 6 * k] = GPU.R_DRAW; i32[w + 6 * k + 1] = 24; i32[w + 6 * k + 2] = GPU.R_DRAW; i32[w + 6 * k + 3] = 0; }
    for (let k = 1; k < 256; k++) ring.here((was + k * SIZE) >>> 0);
    ring.here(now); i32[GPU.H_HEAD] = now + 72;
    let n = 0; try { ring.ahead(() => { if (++n > 9) throw new Error('without an end'); }); } catch (e) { n = e.message; }
    check(n === 2, `4 GiB after the last look, a record at a time: the two records after the one being run (${n})`);
  }
  // The place 2^32 itself, which is the ring's end too (its size divides 2^32): a ring of its own that begins 32 bytes
  // before it, old records everywhere, so a walk that runs away is seen to
  {
    const start = 2 ** 32 - 32, mem = new WebAssembly.Memory({ initial: pages, maximum: pages, shared: true }), w32 = new Int32Array(mem.buffer);
    for (let k = 0; k < SIZE / 4; k += 2) { w32[data + k] = GPU.R_DRAW; w32[data + k + 1] = 16; }
    let at = start;
    const write = (op, bytes) => { const w = data + (at % SIZE) / 4; w32[w] = op; w32[w + 1] = bytes; at = (at + bytes) >>> 0; };
    const begin = () => { w32[GPU.H_HEAD] = w32[GPU.H_TAIL] = start; at = start; return new Ring(mem, 0); };
    const places = (r) => { const got = []; try { r.ahead((op, a, place) => { got.push(`${op}@${place}`); if (got.length > 9) throw new Error('without an end'); }); } catch (e) { return e.message; } return got.join(' '); };
    const S = GPU.R_SHADER, P = GPU.R_PIPELINE, D = GPU.R_DRAW;
    let r = begin(); write(D, 16); write(S, 16); w32[GPU.H_HEAD] = at;   // (the writer is at place 0 exactly)
    let got = places(r); check(at === 0 && got === `${S}@${2 ** 32 - 16}`, `the writer at place 2^32: the record before it, once (${got})`);
    write(P, 24); write(D, 16); w32[GPU.H_HEAD] = at;
    got = places(r); check(got === `${P}@0 ${D}@24`, `two written past place 2^32, the last look having ended at it: those two alone (${got})`);
    r.here(2 ** 32 - 16);   // (the reader goes on to the shader: it is before that place, the last look's end after it)
    got = places(r); check(got === '', `the reader before place 2^32 and the last look's end after it: nothing again (${got})`);
    write(S, 16); w32[GPU.H_HEAD] = at; r.here(0);
    got = places(r); check(got === `${S}@40`, `the reader over place 2^32: the one record written since (${got})`);
    r = begin(); write(D, 16); write(S, 16); write(P, 24); write(D, 16); w32[GPU.H_HEAD] = at;
    got = places(r); check(got === `${S}@${2 ** 32 - 16} ${P}@0 ${D}@24`, `one walk over place 2^32: each record once (${got})`);
  }
}

// ---- Direct3D 9's record ----
{
  const { merge } = await import(new URL('../tools/d3d9-record.mjs', import.meta.url));
  const head = 'pisco d3d9 pipelines 1 37 49 36 172';
  const a = [head, 'v 01', 'f 02', 'f 03', 'p 0 1 5700', 'p 0 2 57'].join('\n'), log = ['a game: hello', ...[head, 'v 09', 'v 01', 'f 03', 's 0a 5 -', 'p 1 2 57', 'p 0 2 -'].map((l) => `pisco: d3d9 record: ${l}`), 'exit 0'].join('\r\n');
  const m = merge([a, log]);
  check(m.text === [head, 'v 01', 'f 02', 'f 03', 'v 09', 'p 0 1 5700', 'p 0 2 57', 'p 3 2 -', ''].join('\n'), 'two runs: what both have once, the places put right, a stage without a pipeline left out');
  check(m.pipelines === 3 && m.stages === 4 && merge([m.text]).text === m.text, 'a record of its own is the same record');
  let said = ''; try { merge([a, a.replace(' 1 37 ', ' 1 38 ')]); } catch (e) { said = e.message; }
  check(/two versions/.test(said), 'two versions: refused');
  // one text that holds two runs (two logs joined, a console kept over a reload): each header begins its own stages
  check(merge([`${a}\n${log}`]).text === m.text && merge([`${m.text}${m.text}`]).text === m.text, 'two runs in one text: as two texts');
  said = ''; try { merge([`${a}\n${a.replace(' 1 37 ', ' 1 38 ')}`]); } catch (e) { said = e.message; }
  check(/two versions/.test(said), 'two versions in one text: refused');
}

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
  check(same([...P.PipelineRecord.parse(`${P.RECORD}\n900 700 ${A}\n${P.RECORD}\n5 2 ${A}\n`).map.values()].map((e) => [e.frames, e.first]), [[905, 2]]), 'a pipeline twice in one text: the frames added up, the lowest first');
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
    && same(P.parseName('abc|a=17=8,20=8|s'), ['abc', { shift: true, alias: '17=8,20=8' }])
    && same(P.parseName('abc|f=5=rgb10a2unorm|s'), ['abc', { shift: true, alias: '', formats: '5=rgb10a2unorm' }])
    && same(P.parseName('abc|e=less|o=0:u,2:i|i=1,3|c=3,5|s'), ['abc', { shift: true, alias: '', early: 'less', kinds: '0:u,2:i', lacks: '1,3', stored: '3,5' }])
    && same(P.parseName('abc|m=1:l,2:pc,7:-|l'), ['abc', { shift: false, alias: '', read: '1:l,2:pc,7:-', layered: true }])
    && same(P.parseName('d+e|g=4h,0:0:0:16:12:v,3:1:8:42:16:1|l'), ['d+e', { shift: false, alias: '', fetch: '4h,0:0:0:16:12:v,3:1:8:42:16:1', layered: true }])
    && same(P.parseName('abc|p=2:x|e=less|s'), ['abc', { shift: true, alias: '', primitiveId: '2:x', early: 'less' }])
    && same(P.parseName('abc|l|c=3'), ['abc', { shift: false, alias: '', layered: true, stored: '3' }])
    && same(P.parseName('abc|m=1:l|l=4:2|c=3'), ['abc', { shift: false, alias: '', read: '1:l', layered: '4:2', stored: '3' }]) && same(P.parseName('abc|l=4:2:2|s'), ['abc', { shift: true, alias: '', layered: '4:2:2' }])
    && same(P.parseName('abc|m=1:l|t=3|c=3'), ['abc', { shift: false, alias: '', read: '1:l', strip: '3', stored: '3' }]) && same(P.parseName('abc|t'), ['abc', { shift: false, alias: '', strip: '' }])
    && same(P.parseName('abc|b|a=17=8|s'), ['abc', { shift: true, alias: '17=8', anywhere: true }]), 'a name\'s digest, shift, alias, storage formats, early test, outputs, inputs not given, the ways outputs are interpolated, stored constants, views that start anywhere, vertices read by the shader, the primitive\'s number, the layer, the layers of a pass of several, and the strip');
}

// ---- several layers of the targets in one pass (docs/spec/shaders.md#a-layer-of-the-target) ----
{
  const part = (srcFactor, dstFactor, operation = 'add') => ({ srcFactor, dstFactor, operation }), blend = (c, a = c) => ({ color: c, alpha: a }), add = blend(part('one', 'one'));
  const t = (format, b = add, writeMask = 15) => ({ format, writeMask, ...(b ? { blend: b } : {}) }), of = (targets, limits = { maxColorAttachments: 8, maxColorAttachmentBytesPerSample: 128 }, more = {}) => P.layersAPass({ fragment: { targets }, multisample: { count: 1 }, ...more }, limits), F = 'rgba16float';
  check(same(of([t(F), t(F)]), { layers: 4, targets: 2 }) && same(of([t(F), null, t(F), null]), { layers: 2, targets: 3 }) && same(of([t(F), t(F)], { maxColorAttachments: 8, maxColorAttachmentBytesPerSample: 32 }), { layers: 2, targets: 2 }) && of([t('rgba32float'), t('rgba32float')], {}) === null, 'as many layers a pass as the device has attachments and bytes a pixel for');
  check(of([t(F, blend(part('src-alpha', 'one-minus-src-alpha')))])?.layers === 8 && of([t(F, blend(part('one', 'one', 'reverse-subtract')))])?.layers === 8 && of([t(F, null, 0), t(F)])?.layers === 4 && of([t(F, blend(part('one', 'one'), part('one', 'zero')), 7)])?.layers === 8, 'blending that zeros change nothing by, and targets that are not written');
  check([[t(F, null)], [t(F), t(F, null)], [t(F, blend(part('one', 'one'), part('one', 'zero')))], [t(F, blend(part('one', 'one', 'subtract')))], [t(F, blend(part('one', 'one', 'max')))], [t(F, blend(part('dst', 'one')))], [t(F, blend(part('zero', 'src')))], []].every((x) => of(x) === null)
    && of([t(F)], undefined, { depthStencil: {} }) === null && of([t(F)], undefined, { multisample: { count: 4 } }) === null, 'none for a target that zeros would change, a depth buffer or several samples');
  {   // (what is drawn: 200 layers of 320 by 180 may have 1,820 triangles, however few draws they are in)
    const list = { several: { layers: 4, targets: 2, topology: 'triangle-list' } }, strip = { several: { layers: 4, targets: 2, topology: 'triangle-strip' } }, now = (pl, ...ops) => P.severalNow([['setPipeline', [pl]], ...ops], 200, 320 * 180) === pl.several;
    check(now(list, ...Array(14).fill(['draw', [6, 20, 0, 0]])) && now(list, ['draw', [6, 910, 0, 0]]) && now(strip, ['draw', [4, 910, 0, 0]]) && now(list, ['drawIndexed', [5460, 1, 0, 0, 0]]), 'several layers a pass for draws of few triangles');
    check(!now(list, ['draw', [6, 911, 0, 0]]) && !now(strip, ['draw', [4, 911, 0, 0]]) && !now(list, ['drawIndexed', [5463, 1, 0, 0, 0]]) && !now(list, ['draw', [6, 6200, 0, 0]]) && !now(list, ['draw', [6, 500, 0, 0]], ['draw', [6, 500, 0, 0]]), 'a layer a pass where they could cover the layers many times, in one draw too');
    check(!now(list, ['drawIndirect', [{}, 0]]) && !now(list, ['draw', [6, 1, 0, 0]], ['drawIndexedIndirect', [{}, 0]]), 'and for an indirect draw');
    check(P.severalNow([['setPipeline', [list]], ['draw', [3, 1, 0, 0]]], 3, 64) === null && P.severalNow([['setPipeline', [list]], ['draw', [3, 1, 0, 0]], ['setPipeline', [{}]]], 200, 64) === null, 'and for fewer layers than a pass has, or a pipeline that has no other for it');
  }
  const { layered, severalLayers } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url));
  const vs = 'struct VsOut {\n  @builtin(position) pos: vec4<f32>,\n}\n@vertex\nfn main() -> VsOut {\n  var o: VsOut;\n  // (the layer: o1.x)\n  return o;\n}\n', v = layered(vs, 3, { layers: 4, slot: 5 });
  check(v.includes('@location(3) layer: vec2<u32>,') && v.includes('@location(5) @interpolate(flat) slot: u32,') && v.includes('o.slot = select(0u, o1.x, o1.x < i.layer.y) - i.layer.x;') && v.includes('if (o.slot >= 4u)') && !layered(vs, 3).includes('slot'), 'a vertex shader that says which of the pass\'s layers it is');
  const ps = (at, type = 'vec4<f32>') => `struct PsOut {\n  @location(0) t0: vec4<f32>,\n  @location(${at}) t${at}: ${type},\n}\n@fragment\nfn main() -> PsOut {\n  run();\n  var o: PsOut;\n  return o;\n}\n`, q = severalLayers(ps(1), { layers: 2, slot: 5, targets: 2 });
  check(q.includes('@location(3) t3: vec4<f32>,') && q.includes('o.t3 = select(vec4<f32>(), o.t1, i.slot == 1u);') && q.indexOf('o.t2 = ') < q.indexOf('o.t0 = ') && q.includes('struct PsIn {\n  @location(5) @interpolate(flat) slot: u32,\n}') && q.includes('fn main(i: PsIn)'), 'a pixel shader that gives each layer its outputs or zeros');
  check(severalLayers(ps(2), { layers: 2, slot: 5, targets: 2 }) === null && severalLayers(ps(1, 'vec4<u32>'), { layers: 2, slot: 5, targets: 2 }) === null, 'none of an output past the targets, or of whole numbers');
}

// ---- depth alone into several layers, over a strip (the same place) ----
{
  const desc = (depthStencil = {}, more = {}) => ({ depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'less-equal', ...depthStencil }, multisample: { count: 1 }, primitive: { topology: 'triangle-list' }, ...more });
  check(P.depthAlone(desc()) && P.depthAlone(desc({ depthCompare: 'greater-equal' }, { fragment: { targets: [] } })) && P.depthAlone(desc({ depthCompare: 'always' }, { fragment: { targets: [null, null] }, primitive: { topology: 'triangle-strip' } })), 'depth alone, with and without a pixel shader');
  check([desc({ depthCompare: 'equal' }), desc({ depthCompare: 'not-equal' }), desc({ stencilFront: {} }), desc({}, { multisample: { count: 4 } }), desc({}, { primitive: { topology: 'line-list' } }), desc({}, { fragment: { targets: [null, { format: 'r8unorm', writeMask: 0 }] } }), desc({}, { depthStencil: undefined })].every((d) => !P.depthAlone(d)), 'not with a test for equal depth, a stencil, several samples, lines, a target or no depth');
  const has = { strip: {} }, ind = ['drawIndirect', [{}, 0]], whole = (n) => [['setPipeline', [has]], ['setViewport', [0, 0, n, n, 0.25, 0.5]], ['setScissorRect', [0, 0, n, n]]], now = (n, ...ops) => P.stripNow([...whole(n), ...ops], 6, n, n), few = { why: 'too little is drawn' }, yes = { lacks: [] };
  check(same(now(256, ind), yes) && same(now(512, ind), few) && same(now(512, ind, ind), yes) && same(now(1024, ind, ind, ind, ind), few) && same(now(1024, ind, ind, ind, ind, ind), yes), 'a strip for indirect draws: one at 256, two at 512, five at 1024');
  check(same(now(256, ['draw', [209716, 1, 0, 0]]), yes) && same(now(256, ['draw', [209715, 1, 0, 0]]), few) && same(now(64, ['drawIndexed', [36, 5826, 0, 0, 0]]), yes) && same(now(64, ['drawIndexed', [36, 5825, 0, 0, 0]]), few) && same(P.stripNow([...whole(64), ind], 4, 64, 64), few), 'and for as many vertices as it saves');
  const other = { why: 'a viewport or scissor other than the whole layer' };
  check(same(now(256, ['setViewport', [0, 0, 128, 256, 0, 1]], ind), other) && same(now(256, ['setScissorRect', [0, 1, 256, 255]], ind), other) && same(P.stripNow([['setPipeline', [has]], ind], 6, 256, 256), yes), 'none for a part of the layer');
  const not = { strip: null }, asks = {};
  check(same(now(256, ['setPipeline', [not]], ind), { why: 'a pipeline that cannot be drawn so' }) && P.stripNow([['setPipeline', [asks]], ind, ['setPipeline', [has]], ind, ['setPipeline', [asks]], ind], 6, 256, 256).lacks[0] === asks, 'the pipelines it lacks yet, and one that has no such form');
  const { overStrip, inItsRow, pitchOf, ROOM } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url));
  check(ROOM === 8 && pitchOf(256) === 272 && pitchOf(255) === 272 && pitchOf(1) === 18, "a layer's rows and the room beside them, an even number");
  const vs = (k = 0) => `// a shader\n${k ? 'enable clip_distances;\n' : ''}struct VsOut {\n  @builtin(position) @invariant pos: vec4<f32>,\n${k ? `  @builtin(clip_distances) clip: array<f32, ${k}>,\n` : ''}}\n@vertex\nfn main() -> VsOut {\n  var o: VsOut;\n${k ? `  o.clip = array<f32, ${k}>(${Array(k).fill('bitcast<f32>(o2.x)').join(', ')});\n` : ''}  // (the layer: o1.x)\n  return o;\n}\n`;
  const plain = overStrip(vs(), 3), own = overStrip(vs(2), 3, 5), count = (s, x) => s.split(x).length - 1;
  check(count(plain, 'enable clip_distances;') === 1 && plain.startsWith('enable') && plain.includes('clip: array<f32, 2>') && plain.includes('@location(3) layer: vec2<u32>,') && plain.includes('let row = select(0u, o1.x, o1.x < i.layer.y);') && !plain.includes('down'), 'a vertex shader over a strip');
  check(count(own, 'enable clip_distances;') === 1 && count(own, 'clip_distances) clip') === 1 && count(own, 'o.clip = ') === 1 && own.includes('o.clip = array<f32, 4>(bitcast<f32>(o2.x), bitcast<f32>(o2.x), edge - o.pos.y, edge + o.pos.y);') && own.includes('@location(5) @interpolate(flat) down: f32,') && own.includes('o.down = top;'), 'with clip distances of its own, and a pixel shader that reads its position');
  check(overStrip(vs(6), 3)?.includes('array<f32, 8>') && overStrip(vs(7), 3) === null && overStrip(vs().replace('// (the layer', '// (no'), 3) === null, 'none past eight clip distances, or without a layer');
  const ps = (...lines) => `struct PsIn {\n  @builtin(position) pos: vec4<f32>,\n}\n@fragment\nfn main(i: PsIn) {\n${lines.map((x) => `  ${x}\n`).join('')}}\n`, q = inItsRow(ps('v0 = i.pos;', 'v1 = i.pos.xyz;'), 5);
  check(q.includes('struct PsIn {\n  @location(5) @interpolate(flat) down: f32,\n') && q.includes('fn main(given: PsIn) {\n  var i = given; i.pos.y -= i.down;\n  v0 = i.pos;\n  v1 = i.pos.xyz;') && inItsRow(ps('run();'), 5) === null, 'a pixel shader whose position is its layer\'s, and one that reads none');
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
  check(same(asked.slice(0, 3), [19, 18, 17]), `all met in the same frame: most used first (${asked.slice(0, 3)})`);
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
  // a menu's pipelines, drawn in few frames, before a later place's, drawn in many; the text says most used first all the same
  const met = P.PipelineRecord.parse([P.RECORD, '900 700 {"k":"cave"}', '800 700 {"k":"cave, less"}', '700 5000 {"k":"village"}', '9 20 {"k":"menu"}', '3 0 {"k":"logo"}', '2 0 {"k":"logo, once"}'].join('\n'));
  const order = async (max) => { const got = []; await P.warmUp(met, { make: async (key) => { got.push(JSON.parse(key).k); return {}; }, concurrency: 1, max, stats: P.pipelineStats().warm }); return got; };
  check(same(await order(), ['logo', 'logo, once', 'menu', 'cave', 'cave, less', 'village']), `those met first first, then most used first (${await order()})`);
  check(same(await order(5), ['logo', 'menu', 'cave', 'cave, less', 'village']), `at most max: the least used is left out, though it was met first (${await order(5)})`);
  check(same(met.sorted().map(([k]) => JSON.parse(k).k), ['cave', 'cave, less', 'village', 'menu', 'logo', 'logo, once']), 'the record itself stays most used first');
}

// ---- a shader's files, and why the warm-up could not have one ----
{
  const file = (text) => new Response(text), none = (status) => new Response('', { status });
  const from = (files) => P.shaderFiles(async (name) => { const f = files[name.slice(name.lastIndexOf('.') + 1)]; if (f instanceof Error) throw f; return f; }, 'abc');
  check(same(await from({ wgsl: file('fn main() {}'), json: file('{"a":1}') }), { code: 'fn main() {}', info: { a: 1 } }), 'a shader from its two files');
  const why = async (files, want) => { const r = await from(files); check(same(r, { why: want }), `why: ${want} (${JSON.stringify(r)})`); };
  await why({ wgsl: none(404), json: none(404) }, 'shaders/abc.wgsl: no such file (404)');
  await why({ wgsl: file('x'), json: none(503) }, 'shaders/abc.json: the server\'s answer was 503');
  await why({ wgsl: { ok: false, why: 'the request failed: Failed to fetch' }, json: file('{}') }, 'shaders/abc.wgsl: the request failed: Failed to fetch');
  await why({ wgsl: new Response(new ReadableStream({ start(c) { c.error(new TypeError('network error')); } })), json: file('{}') }, 'shaders/abc.wgsl: the request failed: network error');
  check(/^shaders\/abc\.json: not JSON: /.test((await from({ wgsl: file('x'), json: file('{') })).why), 'why: a file that is not JSON');
  let lines = []; const log = (m) => lines.push(m), say = P.sayFirst(log, 2); for (const d of ['a', 'a', 'b', 'c']) say(d, `no shader ${d}`);
  check(same(lines, ['no shader a', 'no shader b (the next ones are not said)']), `each shader once, the first few (${lines})`);
  // the record an image ships: none is no fault; one that breaks off is said, and the warm-up goes on without it
  const cut = () => new Response(new ReadableStream({ start(c) { c.enqueue(new TextEncoder().encode(P.RECORD)); c.error(new TypeError('network error')); } }));
  const shipped = async (f) => { lines = []; return P.shippedRecord(async () => f(), log); };
  check(await shipped(() => file('a record')) === 'a record' && !lines.length, 'the image\'s record');
  check(await shipped(() => none(404)) === '' && !lines.length && await shipped(() => ({ ok: false, absent: true, why: 'the image has no such file' })) === '' && !lines.length, 'an image without a record: nothing said');
  check(await shipped(cut) === '' && same(lines, ['gpu: the image\'s record of pipelines is not used: shaders/pipelines.txt: the request failed: network error']), `a record that breaks off (${lines})`);
  check(await shipped(() => ({ ok: false, why: 'the request failed: Failed to fetch' })) === '' && lines.length === 1, 'a record whose request failed');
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
  n.destroyed(10); n.word(GPU.L_SET_RTS, rts(10, 11)); draw();
  check(n.stats.made === 7, 'a target destroyed is forgotten: its id names no format after, so another pipeline');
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
}

// ---- a compute shader's thread group (compute-limits.js) ----
{
  const C = await import(new URL('../web/gpu/compute-limits.js', import.meta.url)), least = { maxComputeWorkgroupSizeX: 256, maxComputeWorkgroupSizeY: 256, maxComputeWorkgroupSizeZ: 64, maxComputeInvocationsPerWorkgroup: 256, maxComputeWorkgroupStorageSize: 16384 };
  check(same(C.computeLimits(least), least), 'computeLimits: never more than the adapter has');
  check(same(C.computeLimits({ ...C.COMPUTE_LIMITS, maxComputeInvocationsPerWorkgroup: 4096, maxComputeWorkgroupStorageSize: 65536 }), C.COMPUTE_LIMITS), "computeLimits: no more than Direct3D 11's");
  check(same(C.computeLimits({ maxComputeWorkgroupSizeX: 512 }), { maxComputeWorkgroupSizeX: 512 }), 'computeLimits: a limit the adapter does not name is not asked for');
  // (what the page's device is asked for beside those: the adapter's own of Direct3D's larger numbers)
  { const { openDevice } = await import('../web/browser/gpu-device.js'); let got = null;
    await openDevice({ features: new Set(['clip-distances', 'shader-f16']), limits: { maxTextureDimension2D: 16384, maxTextureArrayLayers: 2048, maxComputeWorkgroupSizeX: 2048, maxBindGroups: 4 }, requestDevice: async (d) => { got = d; return {}; } });
    check(same(got, { requiredFeatures: ['clip-distances'], requiredLimits: { maxComputeWorkgroupSizeX: 1024, maxTextureArrayLayers: 2048, maxTextureDimension2D: 16384 } }), `openDevice: the adapter's largest textures and layers, and no more than is used (${JSON.stringify(got)})`); }
  check(C.overComputeLimits(C.COMPUTE_LIMITS, [1024, 1, 1], 'var<workgroup> g0: array<u32, 8192>;\n') === '' && C.overComputeLimits(least, [16, 16, 1], '') === '' && C.overComputeLimits(least, undefined, null) === '', "overComputeLimits: Direct3D 11's largest group on a device with its limits; a small one on any");
  check(C.overComputeLimits(least, [1024, 1, 1], '') === 'maxComputeWorkgroupSizeX is 256 here, it needs 1024, maxComputeInvocationsPerWorkgroup is 256 here, it needs 1024', 'overComputeLimits: 1,024 threads in a row');
  check(C.overComputeLimits(least, [32, 32, 1], '') === 'maxComputeInvocationsPerWorkgroup is 256 here, it needs 1024', 'overComputeLimits: 1,024 threads in a square');
  check(C.overComputeLimits(least, [8, 8, 1], 'var<workgroup> g0: array<u32, 4096>;\nvar<workgroup> g1: array<atomic<u32>, 1>;\n') === 'maxComputeWorkgroupStorageSize is 16384 here, it needs 16400', "overComputeLimits: a group's memory, each variable in whole 16 bytes");
}

// ---- the GPU's time at timestamps (times.js), over a device of our own whose passes take the times it is given ----
{
  const { Times, timeOf } = await import(new URL('../web/gpu/times.js', import.meta.url));
  globalThis.GPUBufferUsage ??= { QUERY_RESOLVE: 512, COPY_SRC: 4, COPY_DST: 8, MAP_READ: 1 }; globalThis.GPUMapMode ??= { READ: 1 }; globalThis.GPUTextureUsage ??= { RENDER_ATTACHMENT: 16 };
  const device = (has = true, full = false) => ({ features: new Set(has ? ['timestamp-query'] : []), pushErrorScope() {}, popErrorScope: async () => full && { message: 'full' }, createQuerySet: () => ({ t: [] }), createTexture: () => ({ createView() {} }),
    createBuffer: () => ({ mapAsync: async function () { if (this.lost) throw new Error('lost'); }, getMappedRange: function (o, n) { return new BigUint64Array(Array.from({ length: n / 8 }, (_, i) => this.t[i] ?? 0n)).buffer; }, unmap() {} }) });
  // a submission: a pass is [begin, end] in milliseconds, null a timestamp; the times of its timestamps, in milliseconds
  const send = async (times, list, lost = false) => {
    const give = [...list.filter(Boolean)], begun = (d) => { const w = d?.timestampWrites, t = give.shift() ?? [0, 0]; if (w) { w.querySet.t[w.beginningOfPassWriteIndex] = BigInt(t[0] * 1e6); w.querySet.t[w.endOfPassWriteIndex] = BigInt(t[1] * 1e6); } return { end() {} }; };
    const enc = times.encoder({ beginRenderPass: begun, beginComputePass: begun, resolveQuerySet: (set, f, n, b) => { b.t = set.t.slice(0, n); }, copyBufferToBuffer: (a, x, b) => { b.t = a.t; b.lost = lost; } }), marks = [];
    for (const p of list) if (p) enc.beginRenderPass({}).end(); else marks.push(times.mark());
    const w = times.take(enc); if (w) await times.read(w);
    return marks.map((m) => Number(timeOf(m)) / 1e6);
  };
  const near = (a, b) => a.length === b.length && a.every((v, i) => Math.abs(v - b[i]) < 0.01), from = (v) => v.map((x) => x - v[0]);
  const T = new Times(device()); const first = T.first(); await T.start(); check(first && !T.first(), 'times: the first timestamp is said to be the first, once');
  const a = await send(T, [null, [100, 110], null, [108, 130], null, null]);
  check(near(from(a), [0, 10, 30, 30]), `times: a pass that begins before the last ends adds what it takes longer; nothing between two: 0 (${from(a)})`);
  const b = await send(T, [null, [200, 220], [0, 0], null, [219, 210], null]);
  check(near(b.map((x) => x - a[0]), [100, 120, 120]), `times: after a wait, the time the work began; a pass with no times, and one that ends before the last, change nothing (${b.map((x) => x - a[0])})`);
  check((await send(T, [[220, 230]])).length === 0 && near((await send(T, [null, [225, 260], null])).map((x) => x - a[0]), [130, 160]), 'times: a submission with no timestamp is not read back, and the next knows when its passes ended');
  const c = await send(T, [null, [5, 7], null]);   // (the GPU's clock from 0 again: less than a minute off, the line stands)
  check(near(c.map((x) => x - a[0]), [160, 160]), `times: never back (${c.map((x) => x - a[0])})`);
  const d = await send(T, [null, [1e6, 1e6 + 5], null]);
  check(d[0] >= c[1] && near(from(d), [0, 5]) && d[1] - a[0] < 1e5, `times: a clock that jumps: the line goes on (${d.map((x) => x - a[0])})`);
  const e = await send(T, [null, [1e6 + 9, 1e6 + 12], null], true);
  check(e.length === 2 && e[0] >= d[1] && e[1] >= e[0], 'times: the device lost: the page\'s time, not before the last');
  for (let i = 0; i < 65; i++) T.presented(); const plain = {}; check(!T.on && T.encoder(plain) === plain && !Object.keys(plain).length && T.first(), 'times: 65 presents without a timestamp: no pass is timed, and the next timestamp is a first one again');
  const no = new Times(device(true, true)); await no.start(); check(!no.on && !no.first() && timeOf(no.mark()) > 0n, 'times: no room for a query set: the page\'s time');
  const none = new Times(device(false)); check(!none.first() && none.encoder(plain) === plain && !Object.keys(plain).length && timeOf(none.mark()) > 0n, 'times: a device without timestamp-query: the page\'s time');
}

// ---- a layout of our own (layouts.js) ----
{
  const L = await import(new URL('../web/gpu/layouts.js', import.meta.url));
  check(same([1, 0x3FFFFFFF, 0x40000000, 0x5FFFFFFF, 0x60000000, 0xFFFFFFFF].map(L.ofDirect3D11), [false, false, true, true, false, false]), "a layout of our own: Direct3D 11's ids only, not those below nor Vulkan's");
  const wgsl = `@group(1) @binding(0) var t0: texture_2d<f32>;
@group(1) @binding(1) var t1: texture_2d<f32>;
@group(1) @binding(2) var t2: texture_cube<f32>;
@group(1) @binding(3) var t3: texture_depth_2d;
@group(1) @binding(14) var t14: texture_2d<f32>;
@group(3) @binding(0) var s0: sampler;
@group(3) @binding(1) var s1: sampler_comparison;
  x = textureSample(t0, s0, v); y = textureLoad(t1, p, 0); z = textureGather(1, t2, s0, v); w = textureSampleCompareLevel( t3, s1, v.xy, v.z); q = textureLoad(t14, p, 0);`;
  check(same([...L.sampledIn(wgsl)], [['1/0', ['3/0']], ['1/2', ['3/0']], ['1/3', ['3/1']]]), 'sampledIn: sampled, gathered and compared, not loaded, each with its samplers');
  // (of the translator's own text: one load a statement)
  const { translate } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url)), { assembleAll } = await import(new URL('../tools/dxbc-wgsl/dxbc-asm.mjs', import.meta.url));
  const loads = (...lines) => { const s = `ps_5_0\nin  v0.xyzw SV_Position 0\nout o0.xyzw SV_Target 0\ndcl_resource_texture2d (float,float,float,float) t3\ndcl_resource_texture2darray (float,float,float,float) t5\ndcl_resource_texture2d (uint,uint,uint,uint) t6\ndcl_output o0.xyzw\ndcl_temps 3\nmov r0.xyzw, l(0.0, 0.0, 0.0, 0.0)\n${lines.join('\n')}\nmov o0.xyzw, r1.xyzw\nret\n`; return [...L.firstOnly(translate(assembleAll(s)[0]).wgsl)]; };
  check(same(loads('ld r1.x, r0.xyzw, t3.xyzw'), ['1/3']) && same(loads('ld r1.y, r0.xyzw, t3.yxzw', 'ld r1.zw, r0.xyzw, t3.xxxx', 'ld_aoffimmi(0,1,0) r2.z, r0.xyzw, t3.yzxw', 'ld r2.x, r0.xyzw, t5.xyzw'), ['1/3', '1/5']), 'firstOnly: textures loaded for their first component, wherever it goes');
  check(same(loads('ld r1.x, r0.xyzw, t3.xyzw', 'ld r2.xy, r0.xyzw, t3.xyzw'), []) && same(loads('ld r1.x, r0.xyzw, t3.wxyz'), []) && same(loads('ld r1.xyzw, r0.xyzw, t3.xyzw'), []) && same(loads('ld r1.x, r0.xyzw, t6.xyzw'), []), 'firstOnly: not one of whose loads takes another, nor one of integers');
  check(same([...L.firstOnly(wgsl)], []), 'firstOnly: not a form it does not know');
  // (an array filled with constants, a table; and the forms that are none)
  const array = (...lines) => translate(assembleAll(`ps_5_0\nin  v0.xyzw SV_Position 0\nout o0.xyzw SV_Target 0\ndcl_input_ps_siv linear noperspective v0.xyzw, position\ndcl_output o0.xyzw\ndcl_temps 1\ndcl_indexabletemp x0[3], 4\nftou r0.xyzw, v0.xyzw\n${lines.join('\n')}\nmov o0.xyzw, x0[r0.x + 1].xyzw\nret\n`)[0]).wgsl;
  const table = array('mov x0[0].x, l(1.0)', 'mov x0[2].yz, l(1, 2, 3, 4)', 'mov x0[2].z, l(7)');
  check(table.includes('const x0: array<vec4<u32>, 3> = array<vec4<u32>, 3>(vec4<u32>(0x3f800000u, 0x0u, 0x0u, 0x0u), vec4<u32>(0x0u, 0x0u, 0x0u, 0x0u), vec4<u32>(0x0u, 0x2u, 0x7u, 0x0u));') && !/var x0|x0\[\d+\]\./.test(table), 'an array filled with constants is a constant of the module, 0 where nothing is written');
  const isVar = (...lines) => { const c = array(...lines); return c.includes('var x0: array') && !c.includes('const x0'); };
  check(isVar('mov x0[0].x, r0.x') && isVar('mov x0[r0.x].x, l(1)') && isVar('if_nz r0.x', 'mov x0[0].x, l(1)', 'endif') && isVar('mov x0[0].x, l(1)', 'mov r0.y, x0[0].x', 'mov x0[0].x, l(2)') && isVar('mov_sat x0[0].x, l(2.0)'), 'an array written otherwise, in a branch or after a read is a variable');
  // (where the views of typed buffers begin: a uniform, where the stage has room for one beside those that may still come)
  const upTo = (n, f) => Array.from({ length: n }, (_, k) => `${f(k)}\n`).join('');
  const views = (cbs, raws, typed) => translate(assembleAll(`cs_5_0\n${upTo(cbs, (k) => `dcl_constantbuffer cb${k}[1], immediateIndexed`)}${upTo(typed, (k) => `dcl_resource_buffer (float,float,float,float) t${k}`)}${upTo(raws, (k) => `dcl_uav_raw u${k}`)}dcl_input vThreadID.x\ndcl_temps 1\ndcl_thread_group 1, 1, 1\n`
    + `${upTo(typed, (k) => `ld r0.xyzw, vThreadID.xxxx, t${k}.xyzw`)}${upTo(raws, (k) => `store_raw u${k}.x, l(${4 * k}), r0.x`)}ret\n`)[0]).info.resources;
  const placed = (...n) => { const r = views(...n), u = r.filter((b) => b.kind === 'places'); return `${r.filter((b) => b.place !== undefined).length} ${u.length ? `${u[0].group}/${u[0].binding}` : 'none'}`; };
  check(same([placed(1, 1, 1), placed(11, 0, 1), placed(3, 8, 1), placed(1, 1, 12)], ['1 1/480', '1 1/480', '1 1/480', '12 1/480']), 'where typed views begin: a uniform, up to the twelfth of the stage');
  check(same([placed(12, 0, 1), placed(4, 8, 1), placed(3, 9, 1), placed(1, 1, 13), placed(1, 1, 0)], ['0 none', '0 none', '0 none', '0 none', '0 none']), 'where typed views begin: none without room beside the buffers written, for more than 12, or without typed buffers');
  const old = (vs, ps) => P.keyOf({ vertex: { module: 'a', ...(vs && { constants: vs }) }, fragment: { module: 'b', ...(ps && { constants: ps }) }, z: 1 }), res = [{ texel: 't0_view', texelDefault: 2, place: 0 }, { texel: 't1_view', texelDefault: 2, place: 1 }, { texel: 't2_view', texelDefault: 2 }];
  check(P.withoutPlaces(old({ t0_view: 0x40000 + 0x1002, t1_view: 0x8029, t2_view: 0x1029 }, { t0_view: 0x1029 }), 'vertex', res) === old({ t1_view: 0x29, t2_view: 0x1029 }, { t0_view: 0x1029 })
    && P.withoutPlaces(old(null, { t0_view: 0x8002 }), 'fragment', res) === old() && P.withoutPlaces(old({ t0_view: 0x29 }), 'vertex', res) === old({ t0_view: 0x29 }), 'withoutPlaces: an old key of a record, as draws ask for it now');
  const rec = P.PipelineRecord.parse('pisco pipelines 1\n5 9 {"a":1}\n2 4 {"a":2}\n'); rec.rename('{"a":1}', '{"a":2}'); rec.rename('{"a":3}', '{"a":4}');
  check(rec.size === 1 && same(rec.sorted()[0], ['{"a":2}', { frames: 7, first: 4, last: -1 }]), 'a record: a key by another name counts for that one');
  // (geometry shaders joined to a vertex shader: fixtures/d3d11-geometry's)
  const { readFileSync } = await import('node:fs'), { readingVertices, primitiveIdFrom } = await import(new URL('../web/gpu/dxbc2wgsl.js', import.meta.url)), [ownVs, ...ownGs] = assembleAll(readFileSync(new URL('../fixtures/d3d11-geometry/geometry.asm', import.meta.url), 'utf8'));
  const [psOwn, psShared] = ownGs.splice(8).slice(1).map((x) => translate(x));   // (after the geometry shaders, the pixel shaders)
  const pairs = ownGs.map((geometry) => { try { return translate(ownVs, { geometry }); } catch (e) { return e.message; } });
  check(same([...pairs.slice(0, 5), pairs[6]].map((x) => [x.info.primitives, !!x.info.layer]), [[{ vertices: 3, calls: 9 }, true], [{ vertices: 3, calls: 12 }, true], [{ vertices: 3, calls: 15 }, false], [{ vertices: 2, calls: 6 }, false], [{ vertices: 3, calls: 6 }, true], [{ vertices: 3, calls: 3 }, false]]) && pairs[7] === 'a geometry shader that makes points: only triangle strips are drawn', `geometry shaders that make triangles: the vertices of a primitive and the calls for it: ${JSON.stringify(pairs.map((x) => x.info?.primitives ?? x))}`);
  const inputs = pairs[0].info.inputs, at = (name) => inputs.find((x) => x.semantic === name).location, how = (first, stride = 12) => `${first},${at('PLACE')}:2:0:16:${stride}:v,${at('VALUE')}:2:8:28:${stride}:v,${at('SHIFT')}:0:0:38:8:1,${at('MARK')}:0:6:57:8:2`;
  const list = readingVertices(pairs[0].wgsl, inputs, how('4')), strip = readingVertices(pairs[0].wgsl, inputs, how('5h')), seventeen = readingVertices(pairs[0].wgsl, inputs, `4${Array.from({ length: 17 }, (_, k) => `,0:${k}:0:16:12:v`).join('')}`);
  check(same(list.slots, [2, 0]) && list.code.includes('@group(1) @binding(460) var<storage, read> vb0: array<u32>;') && list.code.includes('@binding(461) var<storage, read> vb1') && !list.code.includes('@binding(476)') && strip.code.includes('@group(1) @binding(476) var<storage, read> ib: array<u32>;') && strip.code.includes('0xffffu') && !list.code.includes('cut'), 'its vertices read from the slots its inputs are in, its indices where there are any, a strip\'s cuts looked for');
  check(seventeen === null, 'more than 16 vertex buffers: none');
  const byte = readingVertices(pairs[0].wgsl, inputs, `4,${at('VALUE')}:2:0:61:1:v`).code, numbers = Array.from(byte.matchAll(/(\d+)u\b/g), (m) => +m[1]);
  check(byte.includes('(vertex) * 1u') && numbers.every((x) => x < 2 ** 32), 'a vertex buffer of a byte an element: no number past 32 bits');
  // (the number a geometry shader gives the primitive, and one of its own that is in the signature without a register)
  check(!pairs[6].wgsl.includes('4294967295') && pairs[6].wgsl.includes('_zero = u32(saturate(f32(g_vin[0][0].x)) * 0.5f);'), 'SV_PrimitiveID in a geometry shader\'s signature is no register of its inputs');
  check(same([pairs[5].info.primitiveId, pairs[5].info.primitives, pairs[6].info.primitiveId, pairs[0].info.primitiveId, psOwn.info.primitiveId], ['2:x', undefined, '1:w', undefined, true]) && pairs[5].wgsl.includes('@location(2) @interpolate(flat) l2: vec4<u32>'), 'where a geometry shader writes SV_PrimitiveID to, passed on or made');
  const own = primitiveIdFrom(psOwn.wgsl, '2:x'), shared = primitiveIdFrom(psShared.wgsl, '1:w'), flat = (n) => `  @location(${n}) @interpolate(flat) l${n}: vec4<u32>,\n`;
  check(psOwn.wgsl.includes('v2.x = 0u;') && !psOwn.wgsl.includes('@location(2)') && own.includes('v2.x = i.l2.x;') && own.includes(flat(2)) && shared.split('@location(1)').length === 2 && shared.includes(flat(1)) && shared.includes('  v1 = i.l1;\n  v1.w = i.l1.w;'), 'a pixel shader\'s SV_PrimitiveID: 0, or from the location it is given at, of its own or one with floats');
  const b = (kind, group, binding) => ({ kind, group, binding }), entry = (kind, type, sampled = false) => L.entryOf(b(kind, 0, 3), type, sampled);
  check(same(entry('cbv', 'array<vec4<u32>, 17>'), { binding: 3, buffer: { type: 'uniform', hasDynamicOffset: true, minBindingSize: 272 } }), 'entryOf: a constant buffer, as large as declared');
  check(same(entry('cbv', 'array<vec4<f32>, 17>'), entry('cbv', 'array<vec4<u32>, 17>')), "entryOf: a DXIL shader's constant buffer, of floats, the same");
  check(same(entry('srv', 'acceleration_structure'), { binding: 3, accelerationStructure: {} }), 'entryOf: an acceleration structure');
  check(entry('cbv', 'CB0') === null && entry('uav', 'ptr<storage>') === null && entry('srv', 'ptr<storage>') === null, 'entryOf: a struct, another type: none');
  check(same(entry('uav', 'array<atomic<u32>>').buffer, { type: 'storage' }) && same(entry('uav', 'texture_storage_2d_array<rgba16float, write>').storageTexture, { access: 'write-only', format: 'rgba16float', viewDimension: '2d-array' })
    && same(entry('uav', 'texture_storage_3d<r32uint, read_write>').storageTexture, { access: 'read-write', format: 'r32uint', viewDimension: '3d' }) && same(entry('uavsize', 'vec4<u32>').buffer, { type: 'uniform', minBindingSize: 16 }), 'entryOf: what a compute shader writes, and the size of a texture it has as words');
  check(same(L.entryOf(b('cbv', 0, 3), 'array<vec4<u32>, 9>', false, true).buffer, { type: 'read-only-storage', hasDynamicOffset: true, minBindingSize: 144 }), 'entryOf: a constant buffer read as a storage buffer');
  check(['srvfirst', 'uavfirst'].every((k) => same(entry(k, 'vec4<u32>').buffer, { type: 'uniform', minBindingSize: 16 })), 'entryOf: where a view starts, at no dynamic offset');
  check(same(entry('places', 'array<vec4<u32>, 2>'), { binding: 3, buffer: { type: 'uniform', minBindingSize: 32 } }), 'entryOf: where the views of typed buffers begin, at no dynamic offset');
  check(same(entry('sampler', 'sampler').sampler, { type: 'filtering' }) && same(entry('sampler', 'sampler_comparison').sampler, { type: 'comparison' }), 'entryOf: samplers');
  check(['vertices', 'indices'].every((k) => same(entry(k, 'array<u32>'), { binding: 3, buffer: { type: 'read-only-storage' } })), 'entryOf: vertices and indices the shader reads itself');
  check(same(entry('srv', 'array<u32>').buffer, { type: 'read-only-storage' }), 'entryOf: a buffer read');
  check(same(entry('srv', 'array<vec4<u32>, 4096>').buffer, { type: 'uniform', minBindingSize: 65536 }), 'entryOf: a buffer read as a uniform one, at no dynamic offset');
  const texture = (t, s) => { const e = entry('srv', t, s).texture; return [e.sampleType, e.viewDimension, e.multisampled]; };
  check(same(texture('texture_2d<f32>', true), ['float', '2d', false]) && same(texture('texture_2d<f32>'), ['unfilterable-float', '2d', false]), 'entryOf: a float texture, sampled and only loaded');
  check(same(texture('texture_cube_array<f32>', true), ['float', 'cube-array', false]) && same(texture('texture_2d_array<u32>'), ['uint', '2d-array', false]) && same(texture('texture_3d<i32>'), ['sint', '3d', false])
    && same(texture('texture_depth_2d', true), ['depth', '2d', false]) && same(texture('texture_multisampled_2d<f32>'), ['unfilterable-float', '2d', true]), 'entryOf: dimensions, whole numbers, depth, samples');
  // (a vertex shader with a constant buffer and a texture, a pixel shader with constant buffers, a texture and its sampler)
  const stage = (through, ...l) => ({ through: new Map(through.map((k) => (Array.isArray(k) ? k : [k, []]))), types: Object.fromEntries(l.map(([x, t]) => [`${x.group}/${x.binding}`, t])), info: { resources: l.map(([x]) => x) } });
  const vs = stage([], [b('cbv', 0, 0), 'array<vec4<u32>, 4>'], [b('srv', 1, 0), 'texture_2d<f32>']);
  const ps = stage(['1/64'], [b('cbv', 0, 65), 'array<vec4<u32>, 2>'], [b('cbv', 0, 64), 'array<vec4<u32>, 9>'], [b('srv', 1, 64), 'texture_2d<f32>'], [b('sampler', 3, 64), 'sampler']);
  const g = L.groupsOf([vs, ps], 8);
  check(same(g[0].map((e) => [e.binding, e.visibility, e.buffer.minBindingSize]), [[0, 1, 64], [64, 2, 144], [65, 2, 32]]), 'groupsOf: the constant buffers by their binding, the order of their places');
  check(g[1][0].texture.sampleType === 'unfilterable-float' && g[1][1].texture.sampleType === 'float' && g[2] === undefined && g[3][0].visibility === 2, 'groupsOf: the textures and samplers, a group nothing is in');
  check(L.groupsOf([vs, ps], 3) !== null && L.groupsOf([vs, ps], 2) === null, "groupsOf: 3 constant buffers on a device that allows 3, and 2 (WebGPU's layout)");
  check(L.groupsOf([stage([], [b('srv', 1, 0), 'texture_2d<f32>'])], 8) === null, "groupsOf: no constant buffer: WebGPU's");
  const wr = [[], [b('uav', 3, 0), 'array<u32>']], pw = L.groupsOf([vs, stage(...wr)], 8);
  check(pw && pw[3][0].buffer.type === 'storage' && pw[3][0].visibility === 2 && L.groupsOf([stage([], [b('cbv', 0, 0), 'array<vec4<u32>, 1>'], [b('uav', 3, 0), 'array<u32>']), ps], 8) === null, "groupsOf: a buffer a pixel shader writes, and one a vertex shader does: WebGPU's");
  check(L.groupsOf([stage([], [b('cbv', 0, 0), 'array<vec4<u32>, 1>'], [b('sampler', 0, 1), 'sampler'])], 8) === null, "groupsOf: constants in a group with a sampler: WebGPU's");
  const both = L.groupsOf([stage(['1/0'], [b('cbv', 0, 0), 'array<vec4<u32>, 4>'], [b('srv', 1, 0), 'texture_2d<f32>']), stage([], [b('cbv', 0, 0), 'array<vec4<u32>, 6>'], [b('srv', 1, 0), 'texture_2d<f32>'])], 1);
  check(both && same([both[0].length, both[0][0].visibility, both[0][0].buffer.minBindingSize, both[1][0].texture.sampleType, both[1][0].visibility], [1, 3, 96, 'float', 3]), 'groupsOf: read by both stages: once, the larger size, filtered if one filters');
  check(L.groupsOf([stage([], [b('cbv', 0, 0), 'array<vec4<u32>, 1>'], [b('srv', 1, 0), 'texture_2d<f32>']), stage([], [b('srv', 1, 0), 'texture_2d<u32>'])], 8) === null, "groupsOf: one binding, two types: WebGPU's");
  const cs = [stage([], [b('cbv', 0, 0), 'array<vec4<u32>, 2>'], [b('srv', 1, 0), 'texture_2d<f32>'], [b('uav', 3, 0), 'texture_storage_2d<rgba16float, write>'])], cg = L.groupsOf(cs, 8, 0, true);
  check(cg && cg[0][0].visibility === 4 && cg[0][0].buffer.hasDynamicOffset && cg[3][0].visibility === 4 && L.groupsOf(cs, 8) === null, "groupsOf: a compute shader's; a pixel shader that writes: WebGPU's");
  // a sampler used with whole numbers (a gather) or with depths is none that filters, one that compares stays
  const gathers = (type, how) => stage([['1/0', ['2/0']]], [b('cbv', 0, 0), 'array<vec4<u32>, 2>'], [b('srv', 1, 0), type], [b('sampler', 2, 0), how]), kind = (type, how) => L.groupsOf([gathers(type, how)], 8, 0, true)[2][0].sampler.type;
  check(same([kind('texture_2d<f32>', 'sampler'), kind('texture_2d<u32>', 'sampler'), kind('texture_2d_array<i32>', 'sampler'), kind('texture_depth_2d', 'sampler'), kind('texture_depth_2d', 'sampler_comparison')], ['filtering', 'non-filtering', 'non-filtering', 'non-filtering', 'comparison']), "groupsOf: a sampler's kind, by the textures it is used with");
  // more constant buffers than a device allows at dynamic offsets: some read as storage buffers (storedOf)
  const cb = (n, big = [], ...more) => stage([], ...Array.from({ length: n }, (_, k) => [b('cbv', 0, k), `array<vec4<u32>, ${big.includes(k) ? 4096 : 8 + k}>`]), ...more), six = cb(6, [3]), seven = cb(7, [3]);
  check(same(L.storedOf([six, seven], true, 10, 8, 8), ['3', '3,6']) && L.storedOf([six, seven], false, 10, 8, 8) === null, "storedOf: 13 and at most 10: the largest three; 7, as both stages have the same ones: none");
  check(same(L.storedOf([six, seven], false, 5, 8, 8), ['3', '3,6']) && L.storedOf([six, seven], true, 4, 8, 8) === null, 'storedOf: one that both stages read, for both; more than the device allows: none');
  const full = Array.from({ length: 7 }, (_, k) => [b('srv', 1, k), 'array<u32>']);
  check(same(L.storedOf([six, cb(7, [3], ...full)], true, 10, 8, 8), ['3,5', '3']) && L.storedOf([cb(6, [], ...full), cb(6, [], ...full)], true, 8, 8, 8) === null, "storedOf: a stage's own storage buffers count");
  check(same(L.storedOf([six, cb(7, [3], ...full.slice(1), [b('places', 1, 480), 'array<vec4<u32>, 2>'])], true, 11, 8, 8), ['3', '3']), 'storedOf: the uniform of places is no storage buffer');
  const two = [{ ...six, stored: new Set([3]) }, { ...seven, stored: new Set([3]) }], tg = L.groupsOf(two, 6, 1);
  check(tg && same(tg[0].map((e) => e.buffer.type === 'uniform'), [true, true, true, false, true, true, true]) && tg[0][3].visibility === 3 && L.groupsOf(two, 6, 0) === null, 'groupsOf: with a constant buffer read as a storage buffer, and on a device that allows none');
  // the device's: each layout made once
  let made = { group: 0, pipeline: 0 }; const device = { limits: { maxDynamicUniformBuffersPerPipelineLayout: 8 }, createBindGroupLayout: (d) => (made.group++, d), createPipelineLayout: (d) => (made.pipeline++, d) };
  const all = L.pipelineLayouts(device), one = all.of([vs, ps]);
  check(all.of([vs, ps]) === one && made.pipeline === 1 && made.group === 4 && one.sizes.get('0/64') === 144 && one.sizes.size === 3, 'pipelineLayouts: the same stages, the same layout');
  check(all.of([stage([], [b('srv', 1, 0), 'texture_2d<f32>'])]) === null && same([all.stats.own, all.stats.auto], [2, 1]) && all.line().startsWith('gpu constants: 2 pipelines with a layout of their own, at most 8 constant buffers each, 1 with'), 'pipelineLayouts: the counts and the line');
  check(L.pipelineLayouts(device).line() === '', 'pipelineLayouts: no line for an app without such pipelines');
}

// ---- a vertex buffer's slot (backend.js vertexSlot) ----
{
  const { vertexSlot } = await import(new URL('../web/gpu/backend.js', import.meta.url));
  const vb = vertexSlot(undefined, 0x12340000, 4096, 32); vb.f = 'its place'; vb.epoch = 7;
  check(same(vertexSlot(undefined, 1, 2, 3), { va: 1, size: 2, stride: 3, epoch: -1, f: null }), 'a vertex slot: what a list says, and no place yet');
  check(vertexSlot(vb, 0x12340000, 4096, 32) === vb && vb.f === 'its place', 'a vertex slot told what it has: the same object, its place kept');
  for (const [what, va, size, stride] of [['address', 0x12340100, 4096, 32], ['size', 0x12340000, 2048, 32], ['size, larger', 0x12340000, 8192, 32], ['stride', 0x12340000, 4096, 16]]) {
    const other = vertexSlot(vb, va, size, stride);
    check(other !== vb && same(other, { va, size, stride, epoch: -1, f: null }), `a vertex slot told another ${what}: a new object, no place kept`);
  }
  check(vertexSlot(vb, 0x12340000, 0, 32) === null && vertexSlot(vb, 0, 0, 0) === null, 'a vertex slot told it has nothing');
  check(same(vertexSlot(null, 5, 6, 7), { va: 5, size: 6, stride: 7, epoch: -1, f: null }), 'a vertex slot that had nothing');
}

// ---- tools/pipelines-record.mjs: records made into one, and what is no record refused ----
{
  const D = (n) => String(n).repeat(32), key = (v, p, more = {}) => P.keyOf({ layout: 'auto', vertex: { module: v, entryPoint: 'main', buffers: [] }, ...(p ? { fragment: { module: p, entryPoint: 'main', targets: [{ format: 'rgba8unorm', writeMask: 15 }] } } : {}), ...more });
  const a = key(D(1), `${D(2)}|s`), b = key(`${D(1)}|m=1:lc,2:-|l`, `${D(3)}|e=less:0.5:1|s`), c = key(`${D(1)}+${D(4)}`, 'none'), d = key(D(5));
  const rec = (...l) => [P.RECORD, ...l, ''].join('\n'), r = merge([['one', rec(`5 7 ${a}`, `3 2 ${b}`)], ['two', rec(`4 1 ${a}`, `1 9 ${c}`, `1 3 ${d}`)]]);
  check(r.text === rec(`9 1 ${a}`, `3 2 ${b}`, `1 3 ${d}`, `1 9 ${c}`) && r.pipelines === 4 && r.left === 0, 'two records merged: the frames added, the lowest first, most used first');
  check(P.PipelineRecord.parse(r.text).text() === r.text && fault(r.text) === null, 'the merged record is read back the same');
  check(same([...r.shaders].sort(), [[D(1), 2], [D(2), 1], [D(3), 1], [D(5), 1], [`${D(1)}+${D(4)}`, 1]].sort()), 'its shaders, each with the pipelines that need it, without the empty pixel stage');
  const there = new Set([`${D(1)}.wgsl`, `${D(2)}.wgsl`, `${D(2)}.json`]), l = lacking(r.shaders, (f) => there.has(f));
  check(same(l, { shaders: [[D(1), 2], [D(3), 1], [D(5), 1]], joined: [[`${D(1)}+${D(4)}`, 1]] }), 'lacking: one of the two files is not enough, most needed first, those joined to a geometry shader apart');
  check(lacking(r.shaders, (f) => f.includes('+')).joined.length === 0, 'lacking: a pair whose files are there is not named');
  const why = (text) => { try { merge([['ok', rec(`1 1 ${a}`)], ['x.txt', text]]); return 'taken'; } catch (e) { return e.message; } };
  check(/^x\.txt: line 1: not/.test(why(`pisco pipelines 0\n1 1 ${a}\n`)) && /^x\.txt: line 1: not/.test(why('')), 'a record of another version, and an empty file: refused');
  check(/^x\.txt: line 3: no pipeline/.test(why(rec(`1 1 ${a}`, 'a note'))) && /line 2: no pipeline/.test(why(rec('1 1 {not json}'))), 'a line that is no pipeline: refused, by its number');
  // (compute pipelines, which have a stage of their own)
  const comp = (m, more = {}) => P.keyOf({ layout: 'auto', compute: { module: m, entryPoint: 'main', ...more } }), e1 = comp(D(6), { constants: { u0_view: 62 } }), e2 = comp(`${D(6)}|b|n=u0_view,u1_view|f=0=r8unorm`);
  const rc = merge([['one', rec(`5 7 ${a}`, `3 2 ${e1}`)], ['two', rec(`4 1 ${e2}`, `1 1 ${e1}`)]]);
  check(rc.pipelines === 3 && rc.shaders.get(D(6)) === 2 && fault(rc.text) === null && P.PipelineRecord.parse(rc.text).text() === rc.text, 'compute pipelines in a record: merged, their shader counted, read back the same');
  check(same(P.parseName(`${D(6)}|b|n=u0_view,u1_view|f=0=r8unorm`), [D(6), { shift: false, alias: '', anywhere: true, small: 'u0_view,u1_view', formats: '0=r8unorm' }]), 'a compute shader\'s name taken apart');
  check(P.commonState(P.PipelineRecord.parse(rec(`9 1 ${e1}`))) === null, 'a compute pipeline has no state that foresight could guess from');
  check(/line 2: a module that is not named/.test(why(rec(`1 1 ${comp('none')}`))) && /line 2: no pipeline/.test(why(rec(`1 1 ${JSON.stringify({ ...JSON.parse(a), compute: JSON.parse(e1).compute })}`))), 'a compute pipeline without a shader, and one that is a draw\'s too: refused');
  check(/line 3: the last line has no end/.test(why(rec(`1 1 ${a}`, `1 1 ${b}`).slice(0, -20))), 'a text cut in its last line: refused');
  check(/line 2: a module that is not named/.test(why(rec(`1 1 ${key('main.hlsl')}`))) && /line 2: a module that is not named/.test(why(rec(`1 1 ${key(D(1), `${D(2)}|s=a b`)}`))), 'a module with another name: refused');
  check(/line 2: more than a pipeline's state: @fragment/.test(why(rec(`1 1 ${key(D(1), D(2), { note: '@fragment fn main() {}' })}`))), 'a text in a descriptor: refused');
  const many = rec(...Array.from({ length: 16390 }, (_, i) => `${i + 1} 0 ${key(D(1), null, { multisample: { count: 1, mask: i } })}`)), m = merge([['many', many]]);
  check(m.pipelines === 16384 && m.left === 6 && m.text.split('\n').length === 16386, 'at most 16,384 pipelines, the least used left out');
}
// ---- a record's pipelines whose shaders come from the app (LateShaders) ----
{
  const D = (n) => String(n).repeat(32), key = (v, f) => P.keyOf({ layout: 'auto', vertex: { module: v, entryPoint: 'main' }, ...(f ? { fragment: { module: f, entryPoint: 'main', targets: [] } } : {}) });
  const a = key(D(1), `${D(2)}|s`), b = key(D(1), D(3)), c = key(D(4)), d = P.keyOf({ layout: 'auto', compute: { module: D(5), entryPoint: 'main' } }), e = key(D(3), D(3));
  const l = new P.LateShaders({ map: new Map([a, b, c, d, e].map((k) => [k, {}])) });
  check(l.wants(D(2)) && l.wants(D(5)) && !l.wants(D(9)), 'late shaders: those a recorded pipeline has are wanted, whatever was done to them, and no other');
  check(same(l.came(D(9)), []) && same(l.came(D(1)), []), 'late shaders: one of two does not make a pipeline');
  check(same(l.came(D(3)), [b, e]) && same(l.came(D(2)), [a]), 'late shaders: the last one does, one that is both stages too');
  check(same(l.came(D(4)), [c]) && same(l.came(D(5)), [d]) && same(l.came(D(1)), []) && !l.wants(D(1)), 'late shaders: of one stage, of a dispatch; and each comes once');
}

// ---- who is told of a frame's waits (web/gpu/stops.js) ----
{
  const told = [], b = new P.FrameBudget(P.pipelinePolicy(), P.pipelineStats()); check(await b.wait(Promise.resolve(1)), 'a wait nobody is told of'); b.around = (kind, p) => { told.push(kind); return p; };
  await b.wait(Promise.resolve(1)); await b.wait(Promise.resolve(1), 'shaders'); check(same(told, ['pipelines', 'shaders']) && b.stats.waits === 3, 'each wait told, with what it is of');
}

console.log(`${fails ? 'FAIL' : 'PASS'} pipelines: ${checks - fails} of ${checks} checks`);
leave(fails ? 1 : 0);
