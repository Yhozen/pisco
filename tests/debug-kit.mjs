// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-kit.mjs: a test for another computer (docs/debug-runs.md#a-kit): a program run many times against the lines it must
// print (tools/debug/check.mjs), the steps file read and what is wrong in it said (tools/debug/steps.mjs), its steps run as debug
// runs, and the kit made of it (tools/debug/kit.mjs): unpacked in another folder it runs with what it carries, sends its runs to a
// collector, and the collector hands the archive out. The programs are made up here: no GPU, no app, nothing fetched.
import assert from 'node:assert/strict'; import { spawn, spawnSync } from 'node:child_process'; import crypto from 'node:crypto'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { check, linesOf } from '../tools/debug/check.mjs'; import { placeAt } from '../tools/debug/send.mjs'; import { beside, collector } from '../tools/debug/collect.mjs'; import { fetched, makeKit, nodeOf, TARGETS } from '../tools/debug/kit.mjs';
import { launch, marked } from '../tools/debug/launch.mjs'; import { launchesOf, levelEnv, LEVELS, planOf, runSteps } from '../tools/debug/steps.mjs'; import { readRun, runsOf, said as saidOf, within } from '../tools/debug-run.mjs';
import zlib from 'node:zlib'; import net from 'node:net';

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-debug-kit-')), servers = [], root = path.resolve(import.meta.dirname, '..'); let made = 0;
const dir = () => { const d = path.join(top, String(made++)); fs.mkdirSync(d); return d; };
const listen = (server) => new Promise((go) => server.listen(0, '127.0.0.1', () => { servers.push(server); go(`http://127.0.0.1:${server.address().port}`); }));
const write = (d, name, text) => { const f = path.join(d, name); fs.mkdirSync(path.dirname(f), { recursive: true }); fs.writeFileSync(f, text); return f; };
const node = (args, o = {}) => spawnSync(process.execPath, args, { encoding: 'utf8', ...o });
// a program that sends to a collector of this test's must not hold this test still: { status, stdout, stderr }
const started = (file, args, o = {}) => new Promise((go, no) => { const c = spawn(file, args, { stdio: ['ignore', 'pipe', 'pipe'], ...o }), got = { stdout: '', stderr: '' }; for (const k of ['stdout', 'stderr']) c[k].setEncoding('utf8').on('data', (t) => { got[k] += t; }); c.on('error', no); c.on('close', (status) => go({ status, ...got })); });
const read = (d, f) => fs.readFileSync(path.join(d, f), 'utf8'), until = async (is, most = 15_000) => { const t = Date.now(); while (!is()) { if (Date.now() - t > most) throw new Error('waited too long'); await new Promise((go) => setTimeout(go, 20)); } };
const stepsFile = (d, plan) => write(d, 'a.steps.json', JSON.stringify(plan));
// a program that prints what a test of rays would, the lines of others between; `wrong`: the times (counted in a file) it does not
const prog = (d) => write(d, 'prog.mjs', `import fs from 'node:fs';
const [count, wrong = ''] = process.argv.slice(2), n = (fs.existsSync(count) ? +fs.readFileSync(count, 'utf8') : 0) + 1; fs.writeFileSync(count, String(n));
console.log('host: begins'); console.log('rays: 3 hit'); console.error('host: a warning'); console.log(wrong.split(',').includes(String(n)) ? 'rays: 1 missed' : 'rays: 0 missed');
if (process.env.HANG) setInterval(() => {}, 1000);
`);

try {
  { // the lines that are compared, and a check with programs made up: right, wrong lines, a wrong end, too long, never started
    assert.equal(linesOf('a\r\nrays: 1\n\nb\nrays: 2\n', /^rays: /), 'rays: 1\nrays: 2'); assert.equal(linesOf(' a \n\nb\n'), ' a \nb');
    const answers = [{ code: 0, text: 'x\nrays: 1\n' }, { code: 0, text: 'rays: 2\n' }, { code: 3, text: 'rays: 1\n' }, { code: null, signal: 'SIGKILL', text: 'rays: 1\n', late: true }, { code: 0, text: 'rays: 1' }], said = [];
    const r = await check({ times: 5, expected: 'rays: 1\n', pattern: /^rays: /, most: 7, command: ['p'], say: (s) => said.push(s), run: async () => answers.shift() });
    assert.deepEqual(r, { right: 2, times: 5, code: 1 });
    assert.deepEqual(said, ['check: 1 of 5: right', 'check: 2 of 5: wrong (not the expected lines)', 'check: 3 of 5: wrong (it ended with 3)', 'check: 4 of 5: wrong (ended after 7 s)', 'check: 5 of 5: right', 'check: 2 of 5 right']);
    assert.deepEqual(await check({ times: 2, expected: 'a', command: ['p'], say: () => {}, run: async () => ({ code: 0, text: 'a\n' }) }), { right: 2, times: 2, code: 0 });
    assert.deepEqual(await check({ times: 2, expected: 'a', command: ['p'], say: (s) => said.push(s), run: async () => ({ failed: 'ENOENT' }) }), { right: 0, times: 2, code: 127 }); assert.equal(said.at(-1), 'check: p did not start: ENOENT');
  }
  { // the same as a program: what the checked one prints goes on, the last line says how many, the end says whether all
    const d = dir(), p = prog(d), expect = write(d, 'expected.txt', 'rays: 3 hit\r\nrays: 0 missed\r\n'), run = (args, o) => node([path.join(root, 'tools/debug/check.mjs'), ...args], o);
    const ok = run(['--expect', expect, '--times', '3', '--lines', '^rays: ', process.execPath, p, path.join(d, 'n1')]);
    assert.equal(ok.status, 0, ok.stderr); assert.equal(ok.stdout.trim().split('\n').at(-1), 'check: 3 of 3 right'); assert.equal(ok.stdout.match(/host: begins/g).length, 3); assert.match(ok.stderr, /host: a warning/);
    const no = run(['--expect', expect, '--times', '3', '--lines', '^rays: ', process.execPath, p, path.join(d, 'n2'), '2']);
    assert.equal(no.status, 1); assert.match(no.stdout, /check: 2 of 3: wrong \(not the expected lines\)\n/); assert.equal(no.stdout.trim().split('\n').at(-1), 'check: 2 of 3 right');
    assert.equal(run(['--expect', expect, process.execPath, p, path.join(d, 'n3')]).status, 1);   // (without a pattern every line counts: the host's too)
    const hung = run(['--expect', expect, '--lines', '^rays: ', '--most', '0.4', process.execPath, p, path.join(d, 'n4')], { env: { ...process.env, HANG: '1' } });
    assert.equal(hung.status, 1); assert.match(hung.stdout, /check: 1 of 1: wrong \(ended after 0.4 s\)/);
    // its output and its errors come through two pipes: a line of one is not cut by a line of the other, and the errors' lines are
    // compared after the output's, each in their order. A file of expected lines may begin with a byte order mark
    const torn = write(d, 'torn.mjs', 'import fs from "node:fs"; const wait = () => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 60); fs.writeSync(1, "rays: 3"); wait(); fs.writeSync(2, "host: a warning\\nrays: of the errors\\n"); wait(); fs.writeSync(1, " hit\\nrays: 0 mi"); wait(); fs.writeSync(2, "host: more\\n"); wait(); fs.writeSync(1, "ssed");');   // (its last line of output has no end)
    const both = write(d, 'both.txt', '\uFEFFrays: 3 hit\nrays: 0 missed\nrays: of the errors\n'), t1 = run(['--expect', both, '--times', '2', '--lines', '^rays: ', process.execPath, torn]); assert.equal(t1.status, 0, t1.stdout); assert.match(t1.stdout, /check: 2 of 2 right/);
    assert.equal(run(['--expect', expect, '--lines', '^rays: ', process.execPath, torn]).status, 1);   // (a line of the errors counts)
    assert.equal(linesOf('\uFEFFa\nb\n'), 'a\nb');
    assert.equal(run(['--expect', expect, path.join(d, 'no-such-program')]).status, 127); assert.equal(run(['--times', '2', 'x']).status, 2); assert.equal(run(['--expect', path.join(d, 'absent.txt'), 'x']).status, 2);
  }
  { // a steps file: what is wrong in it is said with its step, before anything runs
    const d = dir(); write(d, 'image/index.json', '{}'); write(d, 'expected.txt', 'a\n');
    const wrong = (plan, re) => assert.throws(() => planOf(stepsFile(d, plan)), re, JSON.stringify(plan)), one = (step, holds = { image: 'image' }) => ({ name: 'a-test', holds, steps: [{ name: 'one', ...step }] });
    wrong({ name: 'A test', steps: [{ name: 'one', run: ['x'] }] }, /"name": small letters/); wrong({ name: 'a', steps: [] }, /"steps": at least one/); wrong({ name: 'a', stepz: [] }, /"stepz": it has/);
    wrong(one({ run: ['{image}'] }, { image: 'no-such' }), /"holds": image: .*no-such is not there/); wrong(one({ run: ['x'] }, { temp: 'image' }), /"temp" is no word/);
    wrong(one({}), /step 1 \("one"\): one of "run", "check", "outside"/); wrong(one({ run: ['x'], outside: ['y'] }), /one of "run"/); wrong(one({ run: [] }), /one of "run"/); wrong(one({ run: 'x y' }), /one of "run"/);
    wrong(one({ run: ['x'], tiems: 2 }), /"tiems" is nothing a step has/); wrong(one({ run: ['x'], times: 2 }), /"times" is a check's/); wrong(one({ check: ['x'] }), /a check has "expect"/);
    wrong(one({ check: ['x'], expect: 'e', times: 0 }), /"times": 1 to 1000/); wrong(one({ check: ['x'], expect: 'e', lines: '(' }), /"lines": /); wrong(one({ run: ['x'], cwd: '.' }), /"cwd" is an outside program's/);
    wrong(one({ outside: ['x'], environ: { A: '1' } }), /"environ" is an app's/); wrong(one({ run: ['x'], environ: { A: '1' }, env: { SW_ENVIRON: 'B=2' } }), /not both/); wrong(one({ run: ['x'], env: { A: 1 } }), /"env": \{/);
    wrong(one({ run: ['x'], most: '60' }), /"most": seconds/); wrong(one({ run: ['x'], on: 'windows' }), /"on": darwin, win32, linux/); wrong(one({ run: ['x'], each: { rays: [] } }), /"each": \{/);
    wrong(one({ run: ['x'], each: { image: ['1'] } }), /"image" is no word for it/); wrong(one({ run: ['x'], each: { step: ['1'] } }), /"step" is no word for it/); wrong(one({ run: ['x'], each: { rays: ['1'] }, tags: { rays: '0' } }), /"rays" is no word for it/);
    wrong(one({ run: ['x'], tags: { session: 'mine' } }), /session is the launcher's own/); wrong(one({ run: ['x'], tags: { Bad: '1' } }), /is not <name>=<value>/); wrong(one({ run: ['x'], each: { rays: ['1,0'] } }), /is not <name>=<value>/);
    wrong(one({ run: ['{imge}'] }), /\{imge\} is nothing it holds/); wrong(one({ run: ['x'], env: { SW_SAVES: '{saves}' } }), /\{saves\} is nothing/); wrong(one({ run: ['x'], marks: { begin: '(' } }), /step 1 \("one"\)/); wrong(one({ run: ['x'], add: { 'end.json': 'x' } }), /none of the run's own/);
    wrong(one({ run: ['x'], marks: { report: 'r' }, part: { 'to-mark': 'reprot' } }), /"part": \{/); wrong(one({ outside: ['x'], marks: { report: 'r' }, part: { 'to-mark': 'report' } }), /of a "run"/); wrong(one({ run: ['x'], part: { last: '12' } }), /"part": \{/); wrong(one({ run: ['x'], part: {} }), /"part": \{/);
    wrong(one({ run: ['x'], copies: { '../out': '{image}' } }), /"\.\.\/out" is no place in \{temp\}/); wrong(one({ run: ['x'], copies: { '/etc/x': '{image}' } }), /is no place in \{temp\}/); wrong(one({ run: ['x'], copies: { 'a/../../b': '{image}' } }), /is no place/); wrong(one({ run: ['x'], copies: { home: '{imge}' } }), /\{imge\} is nothing/);
    wrong(one({ run: ['x'], copies: { '..\\out': '{image}' } }), /is no place in \{temp\}/); wrong(one({ run: ['x'], copies: { 'C:x': '{image}' } }), /is no place in \{temp\}/); wrong(one({ run: ['x'], marks: { report: 'r' }, part: { 'to-mark': 'report', last: 0 } }), /"part": \{/);
    // (a word is one the file gives: nothing every object has by itself)
    wrong(one({ run: ['x'], level: 'trace' }), /"level": "run" or "gpu", of a "run"/); wrong(one({ outside: ['x'], level: 'gpu' }), /"level": "run" or "gpu", of a "run"/); wrong(one({ check: ['x'], expect: 'e', level: 'gpu' }), /"level": /);
    wrong(one({ run: ['{constructor}'] }), /\{constructor\} is nothing it holds/); wrong(one({ run: ['x'], part: { 'to-mark': 'constructor' } }), /"part": \{/); wrong(one({ run: ['x'], each: { toString: ['1'] } }), /"toString" is no word/);
    wrong({ name: 'a', steps: [{ name: 'one', run: ['x'] }, { name: 'one', run: ['y'] }] }, /step 2 \("one"\): another step has this name/); wrong({ name: 'a', steps: [{ name: 'a, b', run: ['x'] }] }, /no comma/);
    fs.writeFileSync(path.join(d, 'a.steps.json'), '{ "name": '); assert.throws(() => planOf(path.join(d, 'a.steps.json')), /a\.steps\.json: /);

    // what it starts, in order: a step once for each value, the first word slowest; only on its systems; what it holds by its place
    const plan = planOf(stepsFile(d, { name: 'a-test', holds: { image: 'image', expected: 'expected.txt' }, steps: [
      { name: 'rays test', check: ['{image}', '--quick'], expect: '{expected}', times: 20, lines: '^rays: ', each: { backend: ['vulkan', 'dx12'] }, on: 'win32', env: { SW_GPU_BACKEND: '{backend}' }, most: 60 },
      { name: 'flight', run: ['{image}', '--benchmark', 'forest'], each: { backend: ['metal'], rays: ['1', '0', '0', '1'] }, on: ['darwin', 'linux'], tags: { benchmark: 'forest' }, env: { SW_SAVES: '{temp}/saves' }, environ: { RAYS: '{rays}', TELEMETRY: 'off' }, marks: { report: 'benchmark report' }, add: { 'report.json': '{temp}/saves/benchmarks' }, part: { 'to-mark': 'report', last: 12 } },
      { name: 'the game itself', outside: ['{image}/game', '--rays', '{rays}'], each: { rays: ['1', '0'] }, cwd: '{temp}' },
    ] }));
    assert.deepEqual(plan.holds, { image: path.join(d, 'image'), expected: path.join(d, 'expected.txt') });
    // (a step's level is carried to where the app's environment is whole: this computer's, with the step's own over it)
    { const levels = (step) => planOf(stepsFile(dir(), { name: 'levels', steps: [{ name: 'one', run: ['x'], ...step }] })), lv = (step) => { const l = launchesOf(levels(step), 'linux')[0]; return [l.level, l.env]; };
      assert.deepEqual(lv({ level: 'gpu' }), ['gpu', {}]); assert.deepEqual(lv({ level: 'gpu', env: { SW_GPU_LOAD: '2', A: 'b' } }), ['gpu', { SW_GPU_LOAD: '2', A: 'b' }]); assert.deepEqual(lv({ level: 'run' }), ['run', {}]); assert.deepEqual(lv({}), ['run', {}]); assert.deepEqual(LEVELS, ['run', 'gpu']);
      // what the level needs is added and nothing is taken away: 2 stays; 0, less, nothing or a word is the level's 1; "run" adds nothing
      for (const [level, env, is] of [['gpu', { B: '1' }, { B: '1', SW_GPU_LOAD: '1' }], ['gpu', { SW_GPU_LOAD: '2' }, { SW_GPU_LOAD: '2' }], ['gpu', { SW_GPU_LOAD: '0' }, { SW_GPU_LOAD: '1' }], ['gpu', { SW_GPU_LOAD: '' }, { SW_GPU_LOAD: '1' }], ['gpu', { SW_GPU_LOAD: 'yes' }, { SW_GPU_LOAD: '1' }],
        ['gpu', { SW_GPU_LOAD: '-1' }, { SW_GPU_LOAD: '1' }], ['run', { SW_GPU_LOAD: '2' }, { SW_GPU_LOAD: '2' }], ['run', {}, {}], [undefined, { A: '1' }, { A: '1' }]]) assert.deepEqual(levelEnv(level, env), is, `${level} ${JSON.stringify(env)}`);
      // the environment a step's app gets: this computer's SW_GPU_LOAD=2 stays for a step of level gpu, and the step's own wins over it
      const got = async (step, env) => { let its; await runSteps({ plan: levels(step), runs: dir(), system: 'linux', say() {}, env, start: async (o) => { its = o.env; fs.mkdirSync(path.join(o.folder, 'files'), { recursive: true }); return { code: 0, signal: null, late: false }; } }); return its.SW_GPU_LOAD; };
      assert.equal(await got({ level: 'gpu' }, { SW_GPU_LOAD: '2' }), '2'); assert.equal(await got({ level: 'gpu' }, {}), '1'); assert.equal(await got({ level: 'gpu', env: { SW_GPU_LOAD: '0' } }, { SW_GPU_LOAD: '2' }), '1');
      assert.equal(await got({ level: 'gpu', env: { SW_GPU_LOAD: '2' } }, { SW_GPU_LOAD: '1' }), '2'); assert.equal(await got({}, { SW_GPU_LOAD: '2' }), '2'); assert.equal(await got({ env: { SW_GPU_LOAD: '1' } }, { SW_GPU_LOAD: '2' }), '1'); assert.equal(await got({}, {}), undefined); }
    // (two words: the first turns slowest. A value is put in as it is, and not read again for words: it may hold a "{" of its own)
    const two = planOf(stepsFile(dir(), { name: 'two', steps: [{ name: 'both', outside: ['p', '{a}{b}', '{temp}/x'], each: { a: ['1', '2'], b: ['x', '{fast}'] } }] }));
    assert.deepEqual(launchesOf(two, 'linux').map((l) => l.command[1]), ['1x', '1{fast}', '2x', '2{fast}']); assert.deepEqual(launchesOf(two, 'linux', '/a {b} place')[1].command, ['p', '1{fast}', '/a {b} place/x']); assert.equal(launchesOf(two, 'linux')[0].command[2], '{temp}/x');
    const mac = launchesOf(plan, 'darwin'), win = launchesOf(plan, 'win32');
    assert.deepEqual(mac.map((l) => `${l.kind} ${l.step} ${JSON.stringify(l.each)}`), ['run flight {"backend":"metal","rays":"1"}', 'run flight {"backend":"metal","rays":"0"}', 'run flight {"backend":"metal","rays":"0"}', 'run flight {"backend":"metal","rays":"1"}', 'outside the game itself {"rays":"1"}', 'outside the game itself {"rays":"0"}']);
    assert.deepEqual(win.map((l) => `${l.kind} ${l.step} ${l.each.backend ?? l.each.rays}`), ['check rays test vulkan', 'check rays test dx12', 'outside the game itself 1', 'outside the game itself 0']);
    assert.deepEqual(mac[1], { step: 'flight', kind: 'run', each: { backend: 'metal', rays: '0' }, command: [path.join(d, 'image'), '--benchmark', 'forest'], tags: { step: 'flight', benchmark: 'forest', backend: 'metal', rays: '0' }, env: { SW_SAVES: '{temp}/saves' }, level: 'run', environ: { RAYS: '0', TELEMETRY: 'off' }, marks: ['report=benchmark report'], add: ['report.json={temp}/saves/benchmarks'], most: 0, part: { fromMark: null, toMark: 'report', last: 12 } });
    assert.deepEqual({ ...win[1], command: null }, { step: 'rays test', kind: 'check', each: { backend: 'dx12' }, command: null, tags: { step: 'rays test', backend: 'dx12' }, env: { SW_GPU_BACKEND: 'dx12' }, level: 'run', environ: {}, marks: [], add: [], most: 60, times: 20, expect: path.join(d, 'expected.txt'), lines: '^rays: ' });

    // each is started as the launcher takes it: its tags, its environment, a folder of its own that is gone after it
    const begun = [], temps = [], said = [], runs = dir();
    const start = async (o) => { begun.push(o); const temp = o.env.SW_SAVES ? path.dirname(o.env.SW_SAVES) : o.cwd; if (temp) { temps.push(temp); assert(fs.statSync(temp).isDirectory()); } for (const a of o.add) write(a.from, 'flight.json', '{}'); return launch({ ...o, command: [process.execPath, '-e', 'console.log("it ran")'], outside: true, part: null }); };
    const win2 = await runSteps({ plan, runs, system: 'win32', session: '20261231-010203', start, say: (s) => said.push(s), env: { PATH: process.env.PATH, MINE: '1' } });
    assert.equal(win2.session, '20261231-010203'); assert.deepEqual(win2.results.map((x) => `${x.ok} ${x.title}`), ['true rays test (backend=vulkan)', 'true rays test (backend=dx12)', 'true the game itself (rays=1)', 'true the game itself (rays=0)']);
    const [c, , g] = begun;
    assert.deepEqual(c.command.slice(1), [path.join(root, 'tools/debug/check.mjs'), '--expect', path.join(d, 'expected.txt'), '--times', '20', '--lines', '^rays: ', '--most', '60', process.execPath, path.join(root, 'web/run-node.mjs'), path.join(d, 'image'), '--quick']);
    assert.equal(c.outside, true); assert.equal(c.most, 0); assert.equal(c.tags, 'kit=a-test,session=20261231-010203,step=rays test,backend=vulkan'); assert.deepEqual({ gpu: c.env.SW_GPU, backend: c.env.SW_GPU_BACKEND, mine: c.env.MINE }, { gpu: 'native', backend: 'vulkan', mine: '1' });
    assert.deepEqual(g.command, [path.join(d, 'image', 'game'), '--rays', '1']); assert.equal(g.outside, true); assert.equal(g.cwd, temps[0]); assert.equal(g.env.SW_GPU, undefined);
    const mac2 = await runSteps({ plan, runs, system: 'darwin', only: ['flight'], session: '20261231-010204', start, say: (s) => said.push(s), env: { PATH: process.env.PATH } }), f = begun.at(-1);
    assert.equal(mac2.results.length, 4); assert.equal(f.outside, false); assert.equal(f.env.SW_ENVIRON, 'RAYS=1\x1eTELEMETRY=off'); assert(f.env.SW_SAVES.startsWith(path.join(runs, '.temp', 'step-')) && f.env.SW_SAVES.endsWith(`${path.sep}saves`), f.env.SW_SAVES); assert(!fs.existsSync(path.join(runs, '.temp'))); assert.deepEqual(f.add, [{ name: 'report.json', from: path.join(path.dirname(f.env.SW_SAVES), 'saves/benchmarks') }]); assert.equal(f.marks[0].name, 'report'); assert.deepEqual(f.part, { fromMark: null, toMark: 'report', last: 12 }); assert.equal(c.part, null);
    assert(temps.length >= 6); for (const t of temps) assert(!fs.existsSync(t), t);
    assert.match(said.join('\n'), /debug: a-test, session 20261231-010203: 4 steps, kept here and sent nowhere/); assert.match(said.join('\n'), /== 2 of 4: rays test \(backend=dx12\)/); assert.match(said.join('\n'), /== a-test, session 20261231-010204: 4 of 4 as they should be/);
    // a signal to the one that runs the steps ends them: the step that ran is the last. A place that gave no answer is not asked by the steps after
    { const lines = [], calls = [], halt = await runSteps({ plan, runs: dir(), system: 'darwin', say: (x) => lines.push(x), start: async (o) => { calls.push(o); fs.mkdirSync(path.join(o.folder, 'files'), { recursive: true }); return { code: null, signal: 'SIGINT', late: false, interrupted: 'SIGINT' }; } });
      assert.equal(halt.stopped, 'SIGINT'); assert.equal(halt.results.length, 1); assert.equal(calls.length, 1); assert.match(lines.join('\n'), /debug: stopped by SIGINT: 5 of its steps did not run/);
      // (a step whose run has no end is not as it should be, whatever its program ended with)
      const cut = await runSteps({ plan, runs: dir(), system: 'darwin', only: ['the game itself'], say: (x) => lines.push(x), start: async () => ({ code: 0, signal: null, late: false }) }); assert.deepEqual(cut.results.map((x) => [x.ok, x.code]), [[false, 1], [false, 1]]); assert.match(lines.join('\n'), /FAILED the game itself \(rays=1\): it did not run: .*no debug run/);
      const asked = [], place = { url: 'https://a.place', name: 'a.place', key: null }, quietly = { write() {} };
      const dead = await runSteps({ plan, runs: dir(), system: 'darwin', only: ['the game itself'], places: [place], say: (x) => lines.push(x), start: async (o) => { asked.push(o.skip); const r = await launch({ ...o, command: [process.execPath, '-e', '0'], outside: true, places: [], cwd: undefined, out: quietly, err: quietly }); return { ...r, sent: asked.length === 1 ? [{ place: 'a.place', kept: 0, refused: 0, left: 3, why: 'ECONNREFUSED' }] : [] }; } });
      assert.deepEqual(asked, [[], ['a.place']]); assert.equal(dead.stopped, null); assert.equal(lines.filter((x) => /a\.place gives no answer: the steps after this one are kept here/.test(x)).length, 1); assert.match(lines.at(-1), /not all of it is sent yet: "send" beside "run" sends the rest/); }
    await assert.rejects(runSteps({ plan, runs, only: ['flihgt'], start, say: () => {} }), /no step "flihgt" \(the steps: rays test, flight, the game itself\)/); await assert.rejects(runSteps({ plan, runs, system: 'linux', only: ['rays test'], start, say: () => {} }), /no step for linux/);
    // the runs of a session, by their tag, in the order they began
    const mine = runsOf([runs], { session: '20261231-010204' }); assert.equal(mine.length, 4); assert.deepEqual(mine.map((r) => readRun(r).start.tags.rays), ['1', '0', '0', '1']); assert.equal(runsOf([runs]).length, 8); assert.deepEqual(runsOf([mine[2], mine[0]]), [mine[2], mine[0]]); assert.deepEqual(runsOf([runs], { session: 'none' }), []);
    const reader = node([path.join(root, 'tools/debug-run.mjs'), '--tag', 'session=20261231-010203', '--tag', 'backend=dx12', runs]); assert.equal(reader.status, 0, reader.stderr); assert.equal(reader.stdout.match(/kit=a-test/g).length, 1); assert.match(reader.stdout, /step=rays test backend=dx12/);
    assert.equal(node([path.join(root, 'tools/debug-run.mjs'), '--tag', 'session=none', runs]).status, 1);
    { const empty = dir(), no = node([path.join(root, 'tools/debug-run.mjs'), mine[0], empty]), gone = node([path.join(root, 'tools/debug-run.mjs'), path.join(empty, 'absent')]);
      assert.equal(no.status, 1); assert.match(no.stderr, /no debug run \(files\/start\.json\), and none in it/); assert.equal(no.stdout, ''); assert.equal(gone.status, 1); assert.match(gone.stderr, /absent: it is not there/); assert(!gone.stderr.includes('scandir')); }
  }
  { // the part of a run its figures are read of: kept with its end by the launcher, and read by whoever reads the run, unless told another
    const frames = Array.from({ length: 100 }, (_, i) => ({ at: (i + 1) * 100, ms: 100 }));   // (ten seconds, ten frames a second)
    assert.equal(within(frames, { last: 2 }).length, 20); assert.equal(within(frames, { to: 6, last: 2 }).length, 20); assert.equal(within(frames, { to: 6, last: 2 }).at(-1).at, 6000); assert.equal(within(frames, { from: 5, to: 6, last: 2 }).length, 10); assert.equal(within(frames, { to: 6 }).length, 60);
    const d = dir(), folder = path.join(d, '20261231-010203-parted'), p = write(d, 'flies.mjs', 'console.log("loading"); setTimeout(() => { console.log("flight begins"); setTimeout(() => console.log("benchmark report x"), 150); }, 150);');
    await assert.rejects(launch({ command: [process.execPath, p], folder: path.join(d, 'never'), outside: true, marks: [marked('report=^benchmark report')], part: { toMark: 'reprot', last: 1 } }), /the part is to "reprot", and no --mark has that name/); assert(!fs.existsSync(path.join(d, 'never')));
    await launch({ command: [process.execPath, p], folder, outside: true, marks: [marked('begin=^flight begins'), marked('report=^benchmark report')], part: { fromMark: null, toMark: 'report', last: 0.1 }, say: () => {}, out: { write() {} }, err: { write() {} } });
    const end = readRun(folder).end; assert.deepEqual(end.part, { toMark: 'report', last: 0.1 }); const [, report] = end.marks.map((m) => m.at);
    // (its frames, as a recorder would have written them: one each 10 ms from its start to a little after its report)
    const each = Array.from({ length: Math.ceil(report / 10) + 5 }, () => 1000), totals = { errors: { count: 0 }, pipelines: { made: 0, waits: 0, longest: 0 } };
    write(folder, 'samples/000001.json.gz', zlib.gzipSync(JSON.stringify({ n: 1, from: 0, to: each.length * 10, frames: { from: 0, each }, total: totals, memory: { process: 2 ** 30 }, last: true })));
    { const f2 = path.join(d, '20261231-010203-between'); await launch({ command: [process.execPath, p], folder: f2, outside: true, marks: [marked('begin=^flight begins'), marked('report=^benchmark report')], part: { fromMark: 'begin', toMark: 'report', last: null }, say: () => {}, out: { write() {} }, err: { write() {} } });
      const e2 = readRun(f2).end, [b2, r2] = e2.marks.map((m) => m.at); assert.deepEqual(e2.part, { fromMark: 'begin', toMark: 'report' });
      write(f2, 'samples/000001.json.gz', zlib.gzipSync(JSON.stringify({ n: 1, from: 0, to: 5000, frames: { from: 0, each: Array.from({ length: 500 }, () => 1000) }, total: { errors: { count: 0 }, pipelines: { made: 0, waits: 0, longest: 0 } }, memory: { process: 2 ** 30 }, last: true })));
      const line = saidOf(f2).find((l) => l.includes('frames')), n = Number(/\) (\d+) in /.exec(line)[1]); assert.match(line, /^ {2}frames \(from begin to report\) \d+ in /); assert(Math.abs(n - (r2 - b2) / 10) <= 2, `${line} ${b2} ${r2}`); }
    const own = saidOf(folder).find((l) => l.includes('frames')), all = saidOf(folder, { from: 0 }).find((l) => l.includes('frames'));
    assert.match(own, /^ {2}frames \(the 0\.1 s before report\) (9|10|11) in 0\.1 s: 100\.0 a second/);
    { const cut = JSON.parse(fs.readFileSync(path.join(folder, 'files/end.json'), 'utf8')); cut.marks = cut.marks.filter((m) => m.name !== 'report'); fs.writeFileSync(path.join(folder, 'files/end.json'), JSON.stringify(cut)); assert.match(saidOf(folder).find((l) => l.includes('frames')), new RegExp(`^  frames \\(the whole run: the marks of its part did not come\\) ${each.length} in `)); assert.throws(() => saidOf(folder, { toMark: 'report' }), /no mark "report"/); } assert.match(all, new RegExp(`^  frames ${each.length} in `)); assert(report > 250, String(report));
  }
  { // a step that fails, one that takes too long, one that cannot start: said, and the rest still runs
    const d = dir(), runs = dir(), said = [], p = prog(d), expect = write(d, 'expected.txt', 'rays: 3 hit\nrays: 0 missed\n');
    write(d, 'slow.mjs', 'console.log("it waits"); setInterval(() => {}, 1000);'); write(d, 'ends.mjs', 'console.log("flight begins"); console.error("it broke"); process.exit(3);');
    const plan = planOf(stepsFile(d, { name: 'fails', holds: { here: '.' }, steps: [
      { name: 'broken', outside: [process.execPath, '{here}/ends.mjs'], marks: { begin: '^flight begins' } }, { name: 'hangs', outside: [process.execPath, '{here}/slow.mjs'], most: 0.4 },
      { name: 'absent', outside: ['{here}/no-such-program'] }, { name: 'fine', outside: [process.execPath, '{here}/prog.mjs', '{temp}/n'], add: { 'count.txt': '{temp}/n' } },
      { name: 'brings nothing', outside: [process.execPath, '-e', 'console.log("no report")'], add: { 'report.json': '{temp}/benchmarks' } },
      { name: 'at home', outside: [process.execPath, '-e', 'console.log(require("fs").readFileSync("options.txt", "utf8") + require("fs").readFileSync("../all/slow.mjs", "utf8").length)'], cwd: '{temp}/home', copies: { 'home/options.txt': '{here}/expected.txt', all: '{here}' }, marks: { set: '^rays: 3 hit' } },
      { name: 'nothing to copy', outside: [process.execPath, '-e', '0'], copies: { x: '{here}/no-such-folder' } },
      { name: 'an old report', outside: [process.execPath, '-e', '0'], copies: { saves: '{here}/old' }, add: { 'report.json': '{temp}/saves' } },
      { name: 'its own', outside: [process.execPath, '-e', 'console.log(`A=${process.env.A} in ${require("path").basename(process.cwd())}, saves ${process.env.SAVES}`)'], env: { A: 'given', SAVES: '{temp}/s' }, cwd: '{temp}/new' },
      ...(process.platform === 'win32' ? [] : [{ name: 'locked', outside: [process.execPath, '-e', '0'], copies: { locked: '{here}/locked' } }, { name: 'after it', outside: [process.execPath, '-e', '0'] }]),
    ] }));
    write(d, 'old/last-month.json', '{}'); fs.utimesSync(path.join(d, 'old/last-month.json'), 1, 1); if (process.platform !== 'win32') { write(d, 'locked/in/a.txt', 'x'); fs.chmodSync(path.join(d, 'locked/in'), 0o555); }
    const r = await runSteps({ plan, runs, say: (s) => said.push(s) }); if (process.platform !== 'win32') fs.chmodSync(path.join(d, 'locked/in'), 0o755);
    assert.deepEqual(r.results.slice(6).map((x) => [x.step, x.ok]), [['nothing to copy', false], ['an old report', false], ['its own', true], ...(process.platform === 'win32' ? [] : [['locked', true], ['after it', true]])]);
    assert.match(said.join('\n'), /FAILED nothing to copy: it did not run: ENOENT/); assert.equal(r.results[6].code, 1); assert.match(said.join('\n'), /FAILED an old report: without report\.json/);   // (what was copied keeps its age: last month's report is not this run's)
    { const log = zlib.gunzipSync(fs.readFileSync(path.join(r.results[8].folder, 'files/log.txt.gz'))).toString(); assert.match(log, /A=given in new, saves .*[\\/]\.temp[\\/]step-[^\\/]+[\\/]s\n/); assert(!log.includes('{temp}')); }
    assert.deepEqual(fs.readdirSync(runs).filter((n) => n.startsWith('.')), []); assert(!said.some((x) => x.includes('is not removed')), said.join('\n'));   // (every step's own folder is gone, also the one with a folder nothing may be written in)
    assert.deepEqual(r.results.slice(0, 6).map((x) => [x.step, x.ok, x.code, x.late]), [['broken', false, 3, false], ['hangs', false, null, true], ['absent', false, 127, false], ['fine', true, 0, false], ['brings nothing', false, 0, false], ['at home', true, 0, false]]); assert.deepEqual(readRun(r.results[5].folder).end.marks.map((m) => m.name), ['set']);
    assert.match(said.join('\n'), /FAILED brings nothing: without report\.json; ended with 0 after/);
    const text = said.join('\n'); assert.match(text, /FAILED broken: ended with 3 after [\d.]+ s; marks: begin 0\.\d s/); assert.match(text, / {3}\| it broke/); assert.match(text, /debug: it is ended after 0\.4 s/);
    assert.match(text, /FAILED hangs: ended by the launcher, which waits 0\.4 s, after/); assert.match(text, /FAILED absent: ended with 127/); assert.match(text, new RegExp(`== fails, session \\d{8}-\\d{6}: ${process.platform === 'win32' ? 3 : 5} of ${r.results.length} as they should be`));
    const hung = readRun(r.results[1].folder); assert.equal(hung.end.late, 0.4); assert.equal(hung.end.signal, 'SIGKILL'); assert(hung.end.seconds < 3, String(hung.end.seconds));
    // one that takes too long is ended with what it started; one that ended in its time is not "late" because a program it left has its output
    if (process.platform !== 'win32') {
      const pidFile = path.join(d, 'pid'), kid = write(d, 'kid.mjs', `import fs from 'node:fs'; fs.writeFileSync(${JSON.stringify(pidFile)}, String(process.pid)); setInterval(() => {}, 1000);`), quietly = { say() {}, out: { write() {} }, err: { write() {} } };
      const w = await launch({ command: ['/bin/sh', '-c', `'${process.execPath}' '${kid}' & wait`], folder: path.join(d, '20261231-010203-wraps'), outside: true, most: 0.8, ...quietly }); assert.equal(w.late, true);
      const pid = Number(fs.readFileSync(pidFile, 'utf8')); let alive = true; for (let k = 0; k < 100 && alive; k++) { try { process.kill(pid, 0); await new Promise((go) => setTimeout(go, 20)); } catch { alive = false; } } assert.equal(alive, false);
      const h = await launch({ command: ['/bin/sh', '-c', '(sleep 3) & echo ended'], folder: path.join(d, '20261231-010203-intime'), outside: true, most: 1, ...quietly }); assert.deepEqual([h.code, h.late], [0, false]); assert.equal(readRun(path.join(d, '20261231-010203-intime')).end.late, undefined); await h.lingering;
    } assert.equal(fs.readFileSync(path.join(r.results[3].folder, 'files/count.txt'), 'utf8'), '1');
    // (a check is a run of its own: its log has each time, its end says whether all were right)
    const checks = planOf(stepsFile(d, { name: 'checks', holds: { here: '.' }, steps: [{ name: 'rays', check: ['unused'], expect: '{here}/expected.txt', times: 3, lines: '^rays: ' }] }));
    const start = (o) => launch({ ...o, command: [...o.command.slice(0, o.command.indexOf(path.join(root, 'web/run-node.mjs')) - 1), process.execPath, p, path.join(d, 'n5'), '3'] });
    const c = await runSteps({ plan: checks, runs, start, say: (s) => said.push(s) }); assert.deepEqual(c.results.map((x) => [x.ok, x.code, x.line]), [[false, 1, 'check: 2 of 3 right']]); assert.match(said.join('\n'), / {3}\| check: 3 of 3: wrong \(not the expected lines\)/);
  }
  { // Node for a kit: the lock file's, for each computer a kit is made for; a file fetched is kept only when it is the lock's
    const lock = fs.readFileSync(path.join(root, 'packaging/toolchain.lock'), 'utf8');
    for (const t of Object.keys(TARGETS)) { const n = nodeOf(lock, t); assert.match(n.version, /^\d+\.\d+\.\d+$/); assert(n.url.startsWith(`https://nodejs.org/dist/v${n.version}/`), n.url); assert.match(n.sha256, /^[0-9a-f]{64}$/); assert.match(n.license.sha256, /^[0-9a-f]{64}$/); assert.equal(t.startsWith('win32') ? n.url.endsWith('/node.exe') : n.bin === 'bin/node' && n.url.includes(n.dir), true, t); assert(n.url.includes({ 'darwin-arm64': 'darwin-arm64', 'darwin-x64': 'darwin-x64', 'linux-x64': 'linux-x64', 'linux-arm64': 'linux-arm64', 'win32-x64': 'win-x64' }[t]), `${t}: ${n.url}`); }
    assert.throws(() => nodeOf(lock, 'sunos-x64'), /names no Node for sunos-x64/); assert.throws(() => nodeOf('[bun]\nversion = "1"\n', 'linux-x64'), /names no Node/);
    const cache = dir(), bytes = Buffer.from('a program'), sha256 = crypto.createHash('sha256').update(bytes).digest('hex'); let asked = 0;
    const get = async () => { asked++; return { ok: true, arrayBuffer: async () => bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length) }; };
    const file = await fetched({ url: 'https://example.org/dist/node.exe', sha256 }, cache, { get }); assert.deepEqual(fs.readFileSync(file), bytes); assert.equal(await fetched({ url: 'https://example.org/dist/node.exe', sha256 }, cache, { get }), file); assert.equal(asked, 1);
    fs.writeFileSync(file, 'spoiled'); assert.equal(await fetched({ url: 'https://example.org/dist/node.exe', sha256 }, cache, { get }), file); assert.equal(asked, 2); assert.deepEqual(fs.readFileSync(file), bytes);   // (what is kept is checked each time)
    await assert.rejects(fetched({ url: 'https://example.org/other', sha256: 'f'.repeat(64) }, cache, { get }), /sha256 [0-9a-f]{64}, packaging\/toolchain.lock says f{64}: refused/); assert.deepEqual(fs.readdirSync(cache), [path.basename(file)]);
    await assert.rejects(fetched({ url: 'https://example.org/absent', sha256 }, dir(), { get: async () => ({ ok: false, status: 404 }) }), /absent: 404/);
  }
  { // the kit: made, unpacked elsewhere, run there with what it carries; its runs come to the collector, which hands the archive out
    const d = dir(), out = dir(), collected = dir(), said = [], url = await listen(collector({ runs: collected, others: beside({ kits: out, say: (s) => said.push(s) }) }));
    prog(d); write(d, 'expected.txt', 'rays: 3 hit\nrays: 0 missed\n'); write(d, 'game/data/a.txt', 'a thing held'); write(d, 'game/report.mjs', 'import fs from "node:fs"; console.log(`flight begins with rays ${process.argv[2]}`); fs.writeFileSync(process.argv[3], JSON.stringify({ rays: process.argv[2], held: fs.readFileSync(new URL("./data/a.txt", import.meta.url), "utf8") }));');
    const plan = planOf(stepsFile(d, { name: 'a-kit', holds: { game: 'game', expected: 'expected.txt' }, steps: [
      { name: 'the game', outside: ['node', '{game}/report.mjs', '{rays}', '{temp}/report.json'], each: { rays: ['1', '0'] }, tags: { benchmark: 'forest' }, marks: { begin: '^flight begins' }, add: { 'report.json': '{temp}/report.json' } },
    ] }));
    await assert.rejects(makeKit({ plan, out, node: 'none', to: ['http://example.org'] }), /a place is https/); await assert.rejects(makeKit({ plan, out, node: 'none', to: ['https://someone:secret@example.org'] }), (e) => /a place is an address alone/.test(e.message) && !e.message.includes('secret')); await assert.rejects(makeKit({ plan, out, node: 'none', target: 'sunos-x64' }), /no kit for sunos-x64/);
    const target = `${process.platform}-${process.arch}`, k = await makeKit({ plan, out, node: 'none', to: [`${url}/`] }), name = `a-kit-${target}`;
    assert.equal(k.dir, path.join(out, name)); assert.equal(k.archive, path.join(out, `${name}.tgz`)); assert.deepEqual(k.lines, [process.platform === 'win32' ? `curl.exe -fo ${name}.tgz ${url}/kits/${name}.tgz; tar -xf ${name}.tgz; .\\${name}\\run.cmd` : `curl -f ${url}/kits/${name}.tgz | tar xz && ./${name}/run`]);
    const has = (f) => fs.existsSync(path.join(k.dir, f)); for (const f of ['app/web/run-node.mjs', 'app/web/debug/names.js', 'app/tools/debug.mjs', 'app/tools/debug-run.mjs', 'app/tools/debug/steps.mjs', 'app/LICENSE', 'held/game/data/a.txt', 'steps.json', 'debug.json', 'kit.json']) assert(has(f), f);
    assert(!has('node') && !has('app/native') && !has('held/expected'));   // (a kit of outside programs alone needs no add-on; this one was made without a Node of its own; what no step names stays behind)
    assert.deepEqual(JSON.parse(fs.readFileSync(path.join(k.dir, 'debug.json'), 'utf8')), { to: [{ url }] }); assert.deepEqual(JSON.parse(fs.readFileSync(path.join(k.dir, 'steps.json'), 'utf8')).holds, { game: 'held/game' });
    const about = JSON.parse(fs.readFileSync(path.join(k.dir, 'kit.json'), 'utf8')); assert.deepEqual({ ...about, commit: null, made: null }, { format: 'pisco-debug-kit', version: 1, name: 'a-kit', target, node: null, commit: null, made: null });
    const listed = spawnSync('tar', ['-tzf', k.archive], { encoding: 'utf8' }).stdout.split('\n').filter(Boolean); assert(listed.includes(`${name}/steps.json`) && listed.every((f) => f.startsWith(`${name}/`) && !path.basename(f).startsWith('._')), listed.slice(0, 5).join(' '));
    assert(!fs.existsSync(`${k.archive}.part`));
    // made again it replaces itself; a folder that is no kit is left alone
    fs.writeFileSync(path.join(k.dir, 'old.txt'), 'x'); await makeKit({ plan, out, node: 'none', to: [url] }); assert(!has('old.txt'));
    { const other = dir(); fs.cpSync(k.dir, path.join(other, name), { recursive: true }); fs.rmSync(path.join(other, name, 'kit.json')); await assert.rejects(makeKit({ plan, out: other, node: 'none' }), /is there and is no kit/); assert(fs.existsSync(path.join(other, name, 'steps.json'))); }
    { const other = dir(); write(path.join(other, name), 'kit.json', '{"format":"something else"}'); write(path.join(other, name), 'mine.txt', 'x'); await assert.rejects(makeKit({ plan, out: other, node: 'none' }), /is there and is no kit/); assert(fs.existsSync(path.join(other, name, 'mine.txt'))); }

    // (a place the launcher is told to pass over is not asked: the run stays for it, and goes to the others)
    { const f = path.join(dir(), '20261231-010203-passed'), quietly = { write() {} }, shut = placeAt('http://127.0.0.1:9'), r = await launch({ command: [process.execPath, '-e', '0'], folder: f, outside: true, places: [shut, placeAt(url)], skip: [shut.name], reach: 30_000, say: () => {}, out: quietly, err: quietly });
      assert.deepEqual(r.sent.map((x) => [x.place, x.left]), [[placeAt(url).name, 0]]); assert(fs.existsSync(path.join(collected, path.basename(f), 'files/end.json'))); }
    // the collector hands it out by its name, and nothing else of the disk
    const got = await fetch(`${url}/kits/${name}.tgz`); assert.equal(got.status, 200); assert.equal(got.headers.get('content-type'), 'application/gzip'); assert.deepEqual(Buffer.from(await got.arrayBuffer()), fs.readFileSync(k.archive)); assert.deepEqual(said, [`debug: ${name}.tgz is fetched`]);
    const head = await fetch(`${url}/kits/${name}.tgz`, { method: 'HEAD' }); assert.equal(head.headers.get('content-length'), String(fs.statSync(k.archive).size)); assert.equal((await fetch(`${url}/`)).status, 200);
    fs.writeFileSync(path.join(out, 'secret.txt'), 'x'); fs.writeFileSync(path.join(top, 'above.tgz'), 'x');
    for (const bad of ['/kits/secret.txt', '/kits/absent.tgz', '/kits/', '/kits', `/kits/${name}/steps.json`, '/kits/..%2Fabove.tgz', '/kits/%2e%2e/above.tgz', `/kits/${name}.tgz/`, '/kits/.tgz']) assert.equal((await fetch(url + bad)).status, 404, bad);
    for (const method of ['PUT', 'POST', 'DELETE']) assert.equal((await fetch(`${url}/kits/${name}.tgz`, { method, ...(method === 'DELETE' ? {} : { body: 'x' }) })).status, 404, method); assert.deepEqual(fs.readFileSync(k.archive), Buffer.from(await (await fetch(`${url}/kits/${name}.tgz`)).arrayBuffer()));

    // unpacked in another folder, with a space in its name, it runs by its own files
    if (process.platform !== 'win32') {
      const there = path.join(dir(), 'another computer'); fs.mkdirSync(there); assert.equal(spawnSync('tar', ['-xzf', k.archive, '-C', there]).status, 0);
      const env = { PATH: `${path.dirname(process.execPath)}${path.delimiter}${process.env.PATH}`, HOME: dir(), PISCO_HOME: path.join(top, 'no-home') }, r = await started(path.join(there, name, 'run'), [], { env, cwd: top });
      assert.equal(r.status, 0, r.stderr); assert.match(r.stderr, /debug: a-kit, session \d{8}-\d{6}: 2 steps, sent to 127\.0\.0\.1:\d+/); assert.match(r.stderr, /== a-kit, session \d{8}-\d{6}: 2 of 2 as they should be/);
      const session = /session (\d{8}-\d{6})/.exec(r.stderr)[1], runs = runsOf([collected], { session }); assert.equal(runs.length, 2);
      assert.deepEqual(runs.map((f) => readRun(f).start.tags), ['1', '0'].map((rays) => ({ kit: 'a-kit', session, step: 'the game', benchmark: 'forest', rays })));
      assert.deepEqual(runs.map((f) => JSON.parse(fs.readFileSync(path.join(f, 'files/report.json'), 'utf8'))), [{ rays: '1', held: 'a thing held' }, { rays: '0', held: 'a thing held' }]);
      assert.deepEqual(readRun(runs[0]).end.marks.map((m) => m.name), ['begin']); assert.match(saidOf(runs[1]).join('\n'), /ended with 0 after/);
      assert.deepEqual(fs.readdirSync(path.join(there, name, 'runs')).sort(), runs.map((f) => path.basename(f)).sort());   // (kept in the kit's folder too, and nowhere else)
      assert(!fs.existsSync(env.PISCO_HOME) && !fs.readdirSync(env.HOME).length);
      // one step by its name; a name it has not; what was not sent goes with "send"
      const one = await started(path.join(there, name, 'run'), ['no such step'], { env }); assert.equal(one.status, 2); assert.match(one.stderr, /no step "no such step" \(the steps: the game\)/);
      const sent = await started(path.join(there, name, 'send'), [], { env }); assert.equal(sent.status, 0, sent.stderr);
    }
    // a kit with apps carries the add-on for its computer, and says how to build it when it is not there; Windows' has its own scripts
    const apps = planOf(stepsFile(d, { name: 'with-apps', holds: { game: 'game', expected: 'expected.txt' }, steps: [{ name: 'flight', run: ['{game}', '--benchmark'], on: 'win32' }, { name: 'mac only', outside: ['x', '{expected}'], on: 'darwin' }] }));
    await assert.rejects(makeKit({ plan: apps, out, node: 'none', target: 'win32-x64', addon: path.join(d, 'absent.node'), env: {} }), /absent\.node is not there: tools\/build-native-gpu\.sh windows builds/); assert(!fs.existsSync(path.join(out, 'with-apps-win32-x64')));
    await assert.rejects(makeKit({ plan: apps, out, node: path.join(d, 'no-node.exe'), target: 'win32-x64', addon: write(d, 'x.node', 'x') }), /--node .*no-node\.exe: not there/); assert(!fs.existsSync(path.join(out, 'with-apps-win32-x64')));
    await assert.rejects(makeKit({ plan: apps, out, node: 'none', target: 'linux-x64' }), /no step for linux/);
    write(d, 'built/dxcompiler.dll', 'a compiler'); write(d, 'built/pisco-dxil.dylib', 'a Mac\'s'); write(d, 'built/pisco-native-gpu-darwin-arm64.node', 'a Mac\'s');
    const addon = write(d, 'built/pisco-native-gpu-win32-x64.node', 'an add-on'), nodeExe = write(d, 'node.exe', 'a node'), w = await makeKit({ plan: apps, out, target: 'win32-x64', node: nodeExe, env: { PISCO_NATIVE_GPU: addon }, to: ['https://mac.example.ts.net:8460'] });
    assert.equal(fs.readFileSync(path.join(w.dir, 'app/native/pisco-native-gpu-win32-x64.node'), 'utf8'), 'an add-on'); assert.deepEqual(fs.readdirSync(path.join(w.dir, 'app/native')).sort(), ['dxcompiler.dll', 'pisco-native-gpu-win32-x64.node']); assert.equal(fs.readFileSync(path.join(w.dir, 'node/node.exe'), 'utf8'), 'a node'); assert(!fs.existsSync(path.join(w.dir, 'run')));
    assert.equal(fs.readFileSync(path.join(w.dir, 'run.cmd'), 'utf8'), '@echo off\r\nrem A debug kit of pisco (docs/debug-runs.md). Everything stays in this folder.\r\n"%~dp0node\\node.exe" "%~dp0app\\tools\\debug.mjs" steps --runs "%~dp0runs" --places "%~dp0debug.json" "%~dp0steps.json" %*\r\n');
    assert.match(fs.readFileSync(path.join(w.dir, 'send.cmd'), 'utf8'), /debug\.mjs" send --runs "%~dp0runs" --places "%~dp0debug\.json" %\*\r\n$/);
    // (of the steps and of what is held, a kit has its own system's)
    assert.deepEqual(JSON.parse(fs.readFileSync(path.join(w.dir, 'steps.json'), 'utf8')), { name: 'with-apps', holds: { game: 'held/game' }, steps: [{ name: 'flight', run: ['{game}', '--benchmark'], on: 'win32' }] }); assert.deepEqual(fs.readdirSync(path.join(w.dir, 'held')), ['game']);
    assert.deepEqual(w.lines, ['curl.exe -fo with-apps-win32-x64.tgz https://mac.example.ts.net:8460/kits/with-apps-win32-x64.tgz; tar -xf with-apps-win32-x64.tgz; .\\with-apps-win32-x64\\run.cmd']);
    const m = await makeKit({ plan: apps, out, node: 'none', target: 'darwin-arm64' }); assert(!fs.existsSync(path.join(m.dir, 'app/native'))); assert.deepEqual(fs.readdirSync(path.join(m.dir, 'held')), ['expected']); assert.equal(planOf(path.join(m.dir, 'steps.json')).steps.length, 1); assert.deepEqual(m.lines, []); assert.match(fs.readFileSync(path.join(m.dir, 'run'), 'utf8'), /^#!\/bin\/sh\n.*\nhere=.*\nexec node "\$here\/app\/tools\/debug\.mjs" steps --runs "\$here\/runs" --places "\$here\/debug\.json" "\$here\/steps\.json" "\$@"\n$/s);
    assert.equal(fs.statSync(path.join(m.dir, 'run')).mode & 0o111, 0o111);

    // what a step names must be in the kit: a path of this computer is nothing on the other one
    for (const [step, says] of [[{ name: 'c', check: ['{game}'], expect: 'expected.txt' }, /step "c": "expect" expected\.txt is not carried by a kit: name it in "holds"/], [{ name: 'c', run: ['out/images/x'] }, /step "c": the app out\/images\/x is not carried/], [{ name: 'c', outside: ['p'], copies: { 'home/o.txt': 'settings/o.txt' } }, /step "c": "copies" settings\/o\.txt is not carried/]]) {
      const o = dir(); await assert.rejects(makeKit({ plan: planOf(stepsFile(d, { name: 'plain', holds: { game: 'game' }, steps: [step] })), out: o, node: 'none', addon }), says); assert.deepEqual(fs.readdirSync(o), []);
    }
    // the add-on under any name is carried under the one the host looks for, with the libraries it loads from beside it and no other file
    write(d, 'built2/dxil.dll', 'd'); write(d, 'built2/stray.dll', 's'); const any = await makeKit({ plan: apps, out: dir(), target: 'win32-x64', node: 'none', addon: write(d, 'built2/my-addon.node', 'mine'), env: {} });
    assert.equal(read(any.dir, 'app/native/pisco-native-gpu-win32-x64.node'), 'mine'); assert.deepEqual(fs.readdirSync(path.join(any.dir, 'app/native')).sort(), ['dxil.dll', 'pisco-native-gpu-win32-x64.node']);
    assert.match(read(any.dir, 'run.cmd'), /\r\nnode "%~dp0app\\tools\\debug\.mjs" steps /);   // (without a Node of its own, that computer's)
    // PISCO_NATIVE_GPU is taken only when it is the add-on of that computer (a checkout that has built the other one has it)
    if (!fs.existsSync(path.join(root, 'target/native-gpu/pisco-native-gpu-win32-x64.node'))) await assert.rejects(makeKit({ plan: apps, out: dir(), target: 'win32-x64', node: 'none', env: { PISCO_NATIVE_GPU: path.join(d, 'built/pisco-native-gpu-darwin-arm64.node') } }), /pisco-native-gpu-win32-x64\.node is not there/);
    if (process.platform !== 'win32') {
      // links: one that stays inside what is held is carried as it is, one that points out of it is refused, a name that is itself a link is what it points at
      write(d, 'linked/real/a.txt', 'a'); fs.symlinkSync('real', path.join(d, 'linked/current')); fs.symlinkSync(path.join(d, 'linked'), path.join(d, 'by-link'));
      const lp = (holds) => planOf(stepsFile(d, { name: 'links', holds, steps: [{ name: 'one', outside: ['p', '{game}'] }] }));
      const l1 = await makeKit({ plan: lp({ game: 'by-link' }), out: dir(), node: 'none' }); assert.equal(read(l1.dir, 'held/game/current/a.txt'), 'a'); assert(fs.lstatSync(path.join(l1.dir, 'held/game/current')).isSymbolicLink()); assert(!fs.lstatSync(path.join(l1.dir, 'held/game')).isSymbolicLink());
      fs.symlinkSync('/etc/hosts', path.join(d, 'linked/out')); await assert.rejects(makeKit({ plan: lp({ game: 'linked' }), out: dir(), node: 'none' }), /"holds": game: out -> \/etc\/hosts is a link out of it/); fs.rmSync(path.join(d, 'linked/out'));
      fs.symlinkSync('nowhere', path.join(d, 'linked/dangling')); await assert.rejects(makeKit({ plan: lp({ game: 'linked' }), out: dir(), node: 'none' }), /dangling -> nowhere is a link out of it/); fs.rmSync(path.join(d, 'linked/dangling'));
      // a Node that is a link: the program is carried, and the developer's own file is left as it was
      const real = write(d, 'bin/real-node', 'a node'); fs.chmodSync(real, 0o644); fs.symlinkSync(real, path.join(d, 'bin/node')); const n1 = await makeKit({ plan: lp({ game: 'linked' }), out: dir(), node: path.join(d, 'bin/node') });
      assert(!fs.lstatSync(path.join(n1.dir, 'node/bin/node')).isSymbolicLink()); assert.equal(fs.statSync(path.join(n1.dir, 'node/bin/node')).mode & 0o777, 0o755); assert.equal(fs.statSync(real).mode & 0o777, 0o644); assert(!fs.existsSync(path.join(n1.dir, 'node/LICENSE')));
      // a folder nothing may be written in: the kit is made, made again, and removed as any folder
      write(d, 'ro/in/a.txt', 'a'); fs.chmodSync(path.join(d, 'ro/in'), 0o555); const o2 = dir(); await makeKit({ plan: lp({ game: 'ro' }), out: o2, node: 'none' }); const again = await makeKit({ plan: lp({ game: 'ro' }), out: o2, node: 'none' }); fs.chmodSync(path.join(d, 'ro/in'), 0o755); fs.rmSync(again.dir, { recursive: true });
      // a file that cannot be read: nothing of the kit is left
      const shut = write(d, 'shut/a.txt', 'a'), o3 = dir(); fs.chmodSync(shut, 0); if (process.getuid() !== 0) { await assert.rejects(makeKit({ plan: lp({ game: 'shut' }), out: o3, node: 'none' })); assert.deepEqual(fs.readdirSync(o3), []); } fs.chmodSync(shut, 0o644);
      // the archive says nothing of who made it
      const who = spawnSync('tar', ['-tvzf', l1.archive], { encoding: 'utf8' }).stdout; assert(who.length > 0 && !who.includes(os.userInfo().username), who.split('\n')[0]);
    }
  }
  { // the command line of the steps and of the kit: each takes its own options, and ends as its work did
    const d = dir(), cli = path.join(root, 'tools/debug.mjs'), env = { ...process.env, PISCO_HOME: path.join(d, 'home') }, runs = path.join(d, 'runs'), run = (...args) => node([cli, ...args], { env }); write(d, 'game/a.txt', 'a');
    const file = stepsFile(d, { name: 'cli', holds: { game: 'game' }, steps: [{ name: 'fine', outside: [process.execPath, '-e', 'console.log(1)'] }, { name: 'not fine', outside: [process.execPath, '-e', 'process.exit(4)'] }, { name: 'held', outside: [process.execPath, '-e', '0', '{game}'] }] });
    const all = run('steps', '--runs', runs, file); assert.equal(all.status, 1, all.stderr); assert.match(all.stderr, /2 of 3 as they should be/); assert.equal(run('steps', '--runs', runs, file, 'fine').status, 0);   // (a step that was not as it should be is the end's code)
    for (const [args, says] of [[['steps', '--most', '5', file], /steps has no option --most/], [['steps', file, '--runs', runs], /--runs comes before the steps file/], [['kit', '--tag', 'a=b', file], /kit has no option --tag/], [['kit', '--key', 'k', file], /a kit carries no key/], [['kit', file, '--node', 'none'], /--node comes before the steps file/], [['kit', file, file], /a kit is made of one steps file/],
      [['kit', '--for', 'windows', file], /--for windows: darwin-arm64/], [['kit', '--to', 'http://example.org', file], /a place is https/], [['kit', path.join(d, 'absent.json')], /absent\.json: /], [['send', '--mark', 'a=b'], /send has no option --mark/], [['run', '--level', 'trace', 'x'], /--level trace is not there yet/], [['run', '--level', 'capture', 'x'], /--level capture is not there yet/], [['run', '--level', 'all', 'x'], /--level all: run, gpu/], [['run', '--level', 'gpu', '--outside', 'x'], /--level gpu is of an app on the native host/], [['steps', '--level', 'gpu', file], /steps has no option --level/], [['collect', '--tag', 'a=b'], /collect has no option --tag/]]) { const r = run(...args); assert.equal(r.status, 2, `${args.join(' ')}: ${r.stderr}`); assert.match(r.stderr, says); }
    const out = path.join(d, 'kits'), k = run('kit', '--node', 'none', '--out', out, '--for', 'linux-x64', '--to', 'https://a-computer.example.ts.net:8460', file); assert.equal(k.status, 0, k.stderr);
    assert.equal(k.stdout, 'curl -f https://a-computer.example.ts.net:8460/kits/cli-linux-x64.tgz | tar xz && ./cli-linux-x64/run\n'); assert(fs.existsSync(path.join(out, 'cli-linux-x64.tgz'))); assert.match(k.stderr, /the kit is .*cli-linux-x64\.tgz/);
    // the level is the app's environment: an app that never started says it in the launcher's own start
    { const quiet = Object.fromEntries(Object.entries(env).filter(([k]) => k !== 'SW_GPU_LOAD')), at = (r) => readRun(path.join(r, fs.readdirSync(r)[0])).start, r1 = path.join(d, 'level-1'), r2 = path.join(d, 'level-2');
      assert.notEqual(node([cli, 'run', '--level', 'gpu', '--runs', r1, path.join(d, 'no-app.wasm'), 'no.exe'], { env: quiet }).status, 0); assert.deepEqual([at(r1).launcher, at(r1).settings.SW_GPU_LOAD], [true, '1']);
      node([cli, 'run', '--runs', r2, path.join(d, 'no-app.wasm'), 'no.exe'], { env: quiet }); assert.equal(at(r2).settings.SW_GPU_LOAD, undefined);
      // (what the environment has too low is the level's own; the settings are masked as the host's are; a program of the computer's own has none)
      const r3 = path.join(d, 'level-3'), r4 = path.join(d, 'level-4'), r5 = path.join(d, 'level-5');
      node([cli, 'run', '--level', 'gpu', '--runs', r3, path.join(d, 'no-app.wasm'), 'no.exe'], { env: { ...quiet, SW_GPU_LOAD: '0', SW_ENVIRON: 'HOME=/Users/somebody/x' } }); assert.deepEqual(at(r3).settings, { SW_GPU_LOAD: '1', SW_ENVIRON: 'HOME=/Users/~/x' });
      node([cli, 'run', '--outside', '--runs', r4, process.execPath, '-e', '0'], { env: { ...quiet, SW_GPU_LOAD: '2' } }); assert.deepEqual(at(r4).settings, {}); assert.equal(at(r4).outside, true);
      // a level that is none stops before anything is said of a run
      const none = node([cli, 'run', '--level', 'trace', '--runs', r5, 'x'], { env: quiet }); assert.equal(none.status, 2); assert(!/the run is kept|no place/.test(none.stderr), none.stderr); assert(!fs.existsSync(r5)); }
    // run: the time it may take, and the part its figures are of, kept with its end
    const before = new Set(fs.readdirSync(runs));   // (the run is the one that was not there: a name has the second and six characters by chance, and the last by name is another run's when the one before began in the same second)
    const slow = run('run', '--outside', '--runs', runs, '--most', '0.4', '--mark', 'up=^up', '--to-mark', 'up', '--last', '1', process.execPath, '-e', 'console.log("up"); setInterval(() => {}, 1000)'); assert.equal(slow.status, 1, slow.stderr); assert.match(slow.stderr, /ended by the launcher, which waits 0\.4 s/);
    const made = fs.readdirSync(runs).filter((n) => !before.has(n)); assert.equal(made.length, 1, made.join(' '));
    const end = readRun(path.join(runs, made[0])).end; assert.equal(end.late, 0.4); assert.deepEqual(end.part, { toMark: 'up', last: 1 });
    // collect hands out the kits of the folder it is given
    { const port = await new Promise((go) => { const x = net.createServer().listen(0, '127.0.0.1', () => { const n = x.address().port; x.close(() => go(n)); }); }), c = spawn(process.execPath, [cli, 'collect', '--port', String(port), '--runs', path.join(d, 'collected'), '--kits', out], { env, stdio: ['ignore', 'ignore', 'pipe'] }); let e = ''; c.stderr.setEncoding('utf8').on('data', (t) => { e += t; });
      try { await until(() => e.includes('collecting runs')); const g = await fetch(`http://127.0.0.1:${port}/kits/cli-linux-x64.tgz`); assert.equal(g.status, 200); assert.equal((await g.arrayBuffer()).byteLength, fs.statSync(path.join(out, 'cli-linux-x64.tgz')).size); } finally { c.kill(); await new Promise((go) => c.on('close', go)); } }
    // a signal to the steps ends the one that runs, and those after it do not run
    if (process.platform !== 'win32') {
      const f3 = stepsFile(dir(), { name: 'stops', steps: ['a', 'b', 'c'].map((n) => ({ name: n, outside: [process.execPath, '-e', 'setInterval(() => {}, 1000)'] })) }), r3 = dir(), c = spawn(process.execPath, [cli, 'steps', '--runs', r3, f3], { env, stdio: ['ignore', 'ignore', 'pipe'] }); let e = ''; c.stderr.setEncoding('utf8').on('data', (t) => { e += t; });
      const made1 = () => fs.readdirSync(r3).filter((n) => !n.startsWith('.')); await until(() => made1().length === 1 && fs.existsSync(path.join(r3, made1()[0], 'files/start.json'))); await new Promise((go) => setTimeout(go, 500)); c.kill('SIGINT');
      assert.equal(await new Promise((go) => c.on('close', go)), 1, e); assert.equal(made1().length, 1); assert.match(e, /stopped by SIGINT: 2 of its steps did not run/); assert.match(e, /FAILED a: ended by SIGINT/);
    }
  }
} finally { for (const s of servers) { s.closeAllConnections?.(); s.close(); } fs.rmSync(top, { recursive: true, force: true }); }
console.log('a test for another computer: a program checked many times, a steps file and what is wrong in one, its steps as debug runs, the kit made, unpacked and run, the archive handed out');
