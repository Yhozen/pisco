// SPDX-License-Identifier: GPL-2.0-or-later
// tests/page-stops.sh's second half: what a frame of the page waits for (docs/rendering.md#a-long-frame-named), with
// fixtures/d3d11-pipes (a program of our own that meets new pipelines in every frame) in headless Chrome, through a server
// of this test's own that passes each request on to tools/serve.mjs, counts it, and answers for shaders' files 600 ms late (but in `gone`).
// Nothing here depends on how fast the machine's WebGPU compiles. Each part is said as PASS or FAIL:
// alone     no files beside the program, a new profile: its picture, its 104 shaders translated, and no request for a
//           shader's file; no frame waits for a shader 600 ms
// stale     files beside it under its shaders' digests that draw another colour (an older translator's, say): the picture
//           is the one of the shaders the program gave
// apart     the same files, 1,200 pipelines that let modules go and make them again: every cell has its colour, as a
//           shader's text is had again from where its translation came
// gone      the same, the page's store emptied while it runs: the translations come from the files beside the program where
//           theirs says the same of the shader, and every cell has its colour; where it says another thing, the page says
//           that the translation is gone, and draws nothing with that text. (Files at once: 1,800 requests)
// refused   the page's translator refuses every shader: they come from the files
// recorded  the shaders' files and a record beside it: foresight passes over each pixel shader the record names
// named     &hitches=: a frame held up by a late file, by a pipeline, by a compute pipeline, by an answer of the GPU (a count,
//           and a texture read back): said so in its line, each with its time; without the option no line
// compute   12 new compute shaders in one list, each pipeline 400 ms in the making: asked for together (the ring waits for
//           one, not for 12), one pipeline a shader, the textures right, also with &pipelines=skip
// ahead     the same 12 with their shaders' files and a record of an earlier run beside them, of that only its compute
//           pipelines: the warm-up makes all 12 while the first frames are held up, and no dispatch waits for one
// given     swSavePipelines(): the file is the page's record, and tools/pipelines-record.mjs takes it
//   node tests/page-stops.mjs <app.wasm's folder> <the program's folder> [part ...]
// Environment: CHROME, GPU, WEB=<folder>: the page's sources to serve (this tree's web/), to see a part fail without a change
import http from 'node:http'; import net from 'node:net'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import { spawn } from 'node:child_process';
import { leave } from '../web/leave.mjs';
import { merge, lacking } from '../tools/pipelines-record.mjs';
const [wasm, stage, ...asked] = process.argv.slice(2).map((p, i) => (i < 2 ? path.resolve(p) : p)), root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const PARTS = ['alone', 'stale', 'apart', 'gone', 'refused', 'recorded', 'named', 'compute', 'ahead', 'given'], parts = asked.length ? asked : PARTS;
for (const p of parts) if (!PARTS.includes(p)) { console.log(`no part ${p} (${PARTS.join(', ')})`); process.exit(1); }
const expected = fs.readFileSync(path.join(root, 'fixtures/d3d11-pipes/expected.txt'), 'utf8').trimEnd().split('\n'), LATE = 600, shadersDir = path.join(stage, 'shaders');
let failed = 0; const result = (part, wrong, good) => { const bad = wrong.filter(([ok]) => !ok); if (bad.length) failed = 1; console.log(`${part.padEnd(9)} ${bad.length ? `FAIL ${bad.map(([, what]) => what).join('; ')}` : `PASS ${good}`}`); };
const port = () => new Promise((r) => { const s = net.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); }); });
const inner = await port(), outer = await port(), tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-stops-')); let requests = [], refuse = false, slow = true;
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), String(inner), process.env.WEB || path.join(root, 'web'), wasm, stage, '--parent', String(process.pid)], { stdio: 'inherit' });
const between = http.createServer((req, res) => {
  const at = req.url.split('?')[0], shader = /\/shaders\/[^/]+\.(wgsl|json)$/.test(at), late = shader ? (slow ? LATE : 0) : req.url.endsWith('/late.bin') ? 3000 : 0; requests.push({ at, shader });
  setTimeout(() => http.request({ host: '127.0.0.1', port: inner, path: req.url, method: req.method, headers: { ...req.headers, 'accept-encoding': 'identity' } }, (r) => {
    if (!refuse || !at.endsWith('/gpu/dxbc2wgsl.js')) { res.writeHead(r.statusCode, r.headers); r.pipe(res); return; }
    const got = []; r.on('data', (d) => got.push(d)); r.on('end', () => { const b = Buffer.from(Buffer.concat(got).toString().replace('export function translate(', "export function translate() { throw new Error('refused by the test'); }\nfunction translated(")); const { 'content-length': _, etag, ...h } = r.headers; res.writeHead(200, { ...h, 'cache-control': 'no-store', 'content-length': b.length }); res.end(b); });
  }).on('error', () => res.destroy()).end(), late);
}).listen(outer, '127.0.0.1');
// a run: args of the program, more of the page's options, a script run before the page's own
const run = (args, { page = '', script = '', record = null } = {}) => new Promise((r) => {
  requests = [];
  const url = `http://127.0.0.1:${outer}/browser/index.html?wasm=/files/0/app.wasm&exe=/files/1/pipes64.exe&SW_STRICT=1&SW_CLOCK=16667&args=${encodeURIComponent(args.join(' '))}${page}`;
  const env = { ...process.env, URL: url, TIMEOUT: '240' }; delete env.PAGE; delete env.CHROME_PROFILE; if (script) env.INIT_SCRIPT = script; if (record) env.PIPELINES = record;
  const c = spawn(process.execPath, [path.join(root, 'tools/run-chrome.mjs')], { env }); let out = '';
  c.stdout.on('data', (d) => { out += d; }); c.stderr.on('data', (d) => { out += d; });
  c.on('close', (code) => {
    const lines = out.replaceAll('\r', '').split('\n'), said = (re) => lines.map((l) => re.exec(l)).find(Boolean), pipes = lines.filter((l) => l.startsWith('pipes: '));
    if (process.env.LOG) fs.appendFileSync(process.env.LOG, `---- ${args.join(' ')} ${page}\n${lines.filter((l) => !l.startsWith('kept ')).join('\n')}\n`);
    r({ code, lines, pipes, said, files: requests.filter((q) => q.shader).length, frames: lines.filter((l) => l.startsWith('gpu: a frame of ')),
      count: (what) => +(said(new RegExp(`^gpu pipelines:.*[ (](\\d+) ${what}`))?.[1] ?? NaN), errors: lines.filter((l) => /^gpu: WebGPU error|^page exception|^gpu: pipeline /.test(l)) });
  });
});
const ms = (line, what) => +(new RegExp(`[:,] ${what} (\\d+) ms`).exec(line)?.[1] ?? 0);
const ran = (r) => [r.code === 0 && !r.errors.length, `status ${r.code}: ${r.errors[0] ?? r.lines.slice(-3).join(' / ')}`.slice(0, 300)];
const picture = (r) => [r.pipes.join('\n') === expected.join('\n'), `another picture: ${r.pipes.find((l, i) => l !== expected[i])}`];
const plain = ['--pipelines', '400', '--new', '20'], hold = (proto, name, how) => `{ const f = ${proto}.prototype.${name}; ${proto}.prototype.${name} = function (...a) { return (${how})(f.apply(this, a)); }; }`;
const later = (t) => `(p) => p.then((x) => new Promise((r) => setTimeout(() => r(x), ${t})))`;
// what the page's store is given, said: the translations, as an image's files would be
const keep = "{ const f = Cache.prototype.put; Cache.prototype.put = function (k, r) { r.clone().text().then((t) => console.log(`kept ${String(k).split('/').pop()} ${t}`)); return f.call(this, k, r); }; }";
const keptOf = (r) => new Map(r.lines.map((l) => /^kept (\S+) (\{.*\})$/.exec(l)).filter(Boolean).map((m) => [m[1], JSON.parse(m[2])]));
const texts = new Map(); let record = '';
const beside = (change = (x) => x, withRecord = false, says = (x) => x, from = texts) => { fs.rmSync(shadersDir, { recursive: true, force: true }); fs.mkdirSync(shadersDir); for (const [d, t] of from) { fs.writeFileSync(path.join(shadersDir, `${d}.wgsl`), change(t.code)); fs.writeFileSync(path.join(shadersDir, `${d}.json`), JSON.stringify(says(t.info))); } if (withRecord) fs.writeFileSync(path.join(shadersDir, 'pipelines.txt'), record); };
const otherColour = (code) => code.replace('o.t0 = bitcast<vec4<f32>>(o0);', 'o.t0 = vec4<f32>(1.0f, 0.0f, 1.0f, 1.0f);');
const bin = path.join(stage, 'late.bin');
try {
  for (let i = 0; i < 100; i++) { try { await fetch(`http://127.0.0.1:${inner}/browser/index.html`, { method: 'HEAD' }); break; } catch { await new Promise((r) => setTimeout(r, 100)); } }
  fs.rmSync(shadersDir, { recursive: true, force: true });
  { // (first in any case: the other parts take its translations and its record)
    const file = path.join(tmp, 'record.txt'), r = await run(plain, { page: '&hitches=1', script: keep, record: file });
    for (const [d, t] of keptOf(r)) texts.set(d, t); record = fs.readFileSync(file, 'utf8');
    const most = Math.max(...r.frames.map((l) => ms(l, 'shaders')));
    if (parts.includes('alone')) result('alone', [ran(r), picture(r), [r.count('shaders translated here') === 104, `${r.count('shaders translated here')} shaders translated`], [r.files === 0, `${r.files} requests for shaders' files`], [r.frames.length > 0 && most < LATE, `a frame waited ${most} ms for shaders (${r.frames.length} frames said)`]],
      `the picture; 104 shaders translated, no request for a shader's file, a frame waited ${most} ms for shaders at most`);
    if (texts.size !== 104 || (record.match(/^\d+ \d+ \{/gm) ?? []).length !== 400) result('files', [[false, `${texts.size} translations and ${record.split('\n').length - 2} pipelines to go on with`]]);
  }
  if (parts.includes('stale')) { beside(otherColour); const r = await run(plain); result('stale', [ran(r), picture(r), [r.files === 0, `${r.files} requests for shaders' files`]], 'files of another translation beside the program are not asked for: the picture'); }
  if (parts.includes('apart')) {   // (these 300 pixel shaders are others than the 100 above, but for the first 100)
    beside(otherColour); const r = await run(['--pipelines', '1200', '--new', '60', '--apart']), again = r.count('once more');
    result('apart', [ran(r), [!!r.said(/^pipes: gpu 300 of 300 cells/), r.said(/cells have.*/)?.input ?? 'no picture'], [again >= 400, `${again} modules once more`], [r.files === 0, `${r.files} requests for shaders' files`]], `300 of 300 cells right, ${again} modules made once more from the page's own translations`);
  }
  if (parts.includes('gone')) {
    // (a store whose reads find nothing after the first 200 shaders were put into it, as one the browser has emptied)
    const script = '{ let n = 0; const p = Cache.prototype.put, m = Cache.prototype.match; Cache.prototype.put = function (...a) { n++; return p.apply(this, a); }; Cache.prototype.match = function (...a) { return n > 200 ? Promise.resolve(undefined) : m.apply(this, a); }; }', args = ['--pipelines', '1200', '--new', '60', '--apart']; slow = false;
    const line = (r) => r.said(/^gpu: shader (\w+): its translation is gone: (.*)/)?.[2];
    const cells = (r) => r.said(/cells have.*/)?.input ?? 'no picture', all = keptOf(await run(args, { script: keep }));   // (the 304 translations)
    beside(undefined, false, undefined, all); const same = await run(args, { script });
    beside(undefined, false, (info) => ({ ...info, translator: 'another' }), all); const other = await run(args, { script }); slow = true;
    result('gone', [[all.size === 304, `${all.size} translations to go on with`], ran(same), [/gpu 300 of 300 cells/.test(cells(same)), `the same: ${cells(same)}`], [same.files > 0 && !line(same), `the same: ${same.files} requests, ${line(same)}`], [other.code === 0, `status ${other.code}`], [/another translation/.test(line(other) ?? ''), `another: ${line(other)}`]],
      `files that say the same are used (${same.files} requests): 300 of 300 cells right; of files that say another thing: "${line(other)}", left out: ${other.said(/^gpu skipped: (.*)/)?.[1]}`);
  }
  if (parts.includes('refused')) { beside(); refuse = true; const r = await run(plain); refuse = false; result('refused', [ran(r), picture(r), [r.count('shaders translated here') === 0 && r.files === 208, `${r.count('shaders translated here')} translated, ${r.files} requests`]], 'shaders this page cannot translate come from the files beside the program (208 requests): the picture'); }
  if (parts.includes('recorded')) {
    // (the program may end while the last few are still looked at, so they are not counted as passed over: 99 of 100 on a busy
    // runner. That none was compiled ahead is what is asked)
    beside(undefined, true); const r = await run(plain), f = r.said(/foresight: (\d+) of (\d+) pixel shaders compiled ahead \((\d+) then drawn with\), (\d+) passed over/)?.slice(1, 5).join(' ');
    result('recorded', [ran(r), picture(r), [/^0 100 0 (9\d|100)$/.test(f), `foresight: ${f}`]], `the picture; the 100 pixel shaders the record names passed over by foresight; ${r.count('shaders translated here')} translated, ${r.files} requests`);
  }
  fs.rmSync(shadersDir, { recursive: true, force: true });
  if (parts.includes('named')) {
    fs.writeFileSync(bin, Buffer.alloc(3 * 1048576, 7));
    const small = ['--pipelines', '80', '--new', '4'], one = (r, what, least) => r.frames.map((l) => [ms(l, what), l]).filter(([t]) => t >= least).sort((x, y) => y[0] - x[0])[0]?.[1];
    // (3 s: the app is some frames ahead of the page, which makes their pipelines while the app waits for the file)
    // (and in frame 5 a texture read back, its bytes 700 ms late: the GPU's answer, not the page's work)
    let r = await run([...small, '--read', 'late.bin', '--back'], { page: '&hitches=300', script: hold('GPUBuffer', 'mapAsync', later(700)) }); const file = one(r, 'the app', 600), got = /files: thread 0 (\d+) ms \(.*read late\.bin at 2\.0 MiB, 4 KiB\)/.exec(file);
    const wrong = [ran(r), [!!r.said(/^pipes: 4096 bytes read of late\.bin/), 'the file was not read'], [+got?.[1] >= 600, `the read: ${file ?? r.frames[0]}`]];
    const back = one(r, 'answers', 650); wrong.push([!!r.said(/^pipes: gpu the last cell, read back in frame 5: 16,32,48,255$/), 'another pixel read back'], [!!back && ms(back, 'the page') < 350, `the texture read back: ${back ?? r.frames.find((l) => ms(l, 'the page') >= 650) ?? r.frames[0]}`]);
    r = await run(small, { page: '&hitches=300', script: hold('GPUDevice', 'createRenderPipelineAsync', later(500)) }); const draw = one(r, 'pipelines', 450); wrong.push(ran(r), [!!draw, `the pipelines: ${r.frames[0]}`]);
    r = await run([...small, '--compute', '1'], { page: '&hitches=300', script: hold('GPUDevice', 'createComputePipelineAsync', later(1500)) }); const comp = one(r, 'compute', 1450); wrong.push(ran(r), [!!comp && /1 compute pipelines asked for/.test(comp), `the compute pipeline: ${r.frames[0]}`]);
    // (each answer held until 16 are owed, the most there may be, and 500 ms more: the ring waits then)
    r = await run([...small, '--queries'], { page: '&hitches=300', script: `{ const f = GPUBuffer.prototype.mapAsync, all = []; let n = 0; GPUBuffer.prototype.mapAsync = function (...a) { return f.apply(this, a).then(() => new Promise((r) => { if (n++ >= 16) return r(); all.push(r); if (n === 16) setTimeout(() => all.forEach((x) => x()), 500); })); }; }` });
    const answer = one(r, 'answers', 400); wrong.push(ran(r), [!!answer, `the answers: ${r.frames[0]}`]);
    r = await run(small, { script: hold('GPUDevice', 'createRenderPipelineAsync', later(500)) }); wrong.push(ran(r), [!r.frames.length, `without the option: ${r.frames[0]}`]);
    result('named', wrong, 'a late file, a pipeline, a compute pipeline, a count and a texture read back, each in its line; no line without the option');
    for (const l of [file, draw, comp, answer, back]) console.log(`          ${l}`);
  }
  if (parts.includes('compute')) {
    const args = ['--pipelines', '80', '--new', '4', '--compute', '12'], wrong = [], script = hold('GPUDevice', 'createComputePipelineAsync', later(400)); let line = '';
    for (const page of ['&hitches=300', '&hitches=300&pipelines=skip']) {
      const r = await run(args, { page, script }), c = r.said(/^gpu compute: (.*)/)?.[1], most = Math.max(0, ...r.frames.map((l) => ms(l, 'compute'))); line ||= c;
      wrong.push(ran(r), [!!r.said(/^pipes: gpu 12 of 12 compute/), `${page}: ${r.said(/compute shaders' textures.*/)?.input ?? 'no textures'}`], [r.count('compute') === 12, `${page}: ${r.count('compute')} compute pipelines`], [most >= 350 && most < 2400, `${page}: a frame waited ${most} ms for them`], [/ 12 pipelines \(11 ahead of their dispatches\)/.test(c), `${page}: ${c}`]);
    }
    result('compute', wrong, `12 of 12 textures right, waiting and skipping: ${line}`);
  }
  if (parts.includes('ahead')) {
    const args = ['--pipelines', '80', '--new', '4', '--compute', '12'], file = path.join(tmp, 'compute.txt'), first = await run(args, { script: keep, record: file });
    const lines = fs.readFileSync(file, 'utf8').split('\n'), comp = lines.filter((l) => /^\d+ \d+ \{"layout":"auto","compute":\{"module":"[0-9a-f]{32}(\|[^"]*)?"/.test(l)), was = record;
    const wrong = [ran(first), [comp.length === 12 && lines.length === 94, `${comp.length} compute pipelines in a record of ${lines.length - 2}`]];
    record = [lines[0], ...comp, ''].join('\n'); beside(undefined, true, undefined, keptOf(first)); record = was; slow = false;
    // (a draw's pipeline takes 1.5 s, a compute one 400 ms, six at a time: made while the first two frames wait for their draws')
    const r = await run(args, { page: '&hitches=300', script: hold('GPUDevice', 'createRenderPipelineAsync', later(1500)) + hold('GPUDevice', 'createComputePipelineAsync', later(400)) }), c = r.said(/^gpu compute: (.*)/)?.[1], w = r.said(/warm-up: \d+ of \d+ recorded made[^;]*/)?.[0], most = +(/the longest (\d+) ms/.exec(c)?.[1] ?? NaN); slow = true;
    fs.rmSync(shadersDir, { recursive: true, force: true });
    wrong.push(ran(r), [!!r.said(/^pipes: gpu 12 of 12 compute/), r.said(/compute shaders' textures.*/)?.input ?? 'no textures'], [r.count('compute') === 12, `${r.count('compute')} compute pipelines`], [/^warm-up: 12 of 12 recorded made \(12 then used by a draw\), 0 drawn with before/.test(w), w], [most < 200, `a dispatch waited ${most} ms`]);
    result('ahead', wrong, `12 of 12 textures right, every pipeline from the record: a dispatch waited ${most} ms at most`);
  }
  if (parts.includes('given')) {
    const file = path.join(tmp, 'given.txt'), r = await run(plain, { record: file, script: "{ URL.createObjectURL = (b) => { b.text().then((t) => console.log(`saved ${JSON.stringify(t)}`)); return 'blob:none'; }; const click = HTMLAnchorElement.prototype.click; HTMLAnchorElement.prototype.click = function () { if (this.download) console.log(`download ${this.download}`); else click.call(this); }; addEventListener('pisco', (e) => { if (e.detail.type === 'exit') console.log(`given ${swSavePipelines()}`); }); }" });
    const saved = JSON.parse(r.said(/^saved (.*)$/)?.[1] ?? '""'), wrong = [ran(r), [!!r.said(/^given 400$/) && !!r.said(/^download pipelines\.txt$/), 'no file of 400 pipelines'], [saved && saved === fs.readFileSync(file, 'utf8'), 'the file is not the page\'s record']]; let m = null;
    try { m = merge([['the page\'s file', saved]]); wrong.push([m.pipelines === 400 && m.shaders.size === 104 && lacking(m.shaders, (f) => texts.has(f.split('.')[0])).shaders.length === 0, `${m.pipelines} pipelines of ${m.shaders.size} shaders`]); } catch (e) { wrong.push([false, e.message]); }
    result('given', wrong, `pipelines.txt, ${saved.length} bytes: the page's record, ${m?.pipelines} pipelines of ${m?.shaders.size} shaders, all of whose translations the first run made`);
  }
} finally { server.kill(); between.close(); between.closeAllConnections(); fs.rmSync(shadersDir, { recursive: true, force: true }); fs.rmSync(bin, { force: true }); fs.rmSync(tmp, { recursive: true, force: true }); }
console.log(failed ? 'FAIL' : 'PASS'); leave(failed);
