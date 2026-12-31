// SPDX-License-Identifier: GPL-2.0-or-later
// tests/gates.mjs: which gate a pull request must pass (tests/gates.json, tools/gate.mjs, docs/merging.md), and how the merge
// that broke main is found (tools/recover.mjs).
//   1. lists of files, each with the gate and the steps it must have
//   2. the rules: each names a file that is there, and a step of `default`; the runtime's fast files one by one; a script that
//      uses a program of fixtures/ has its steps among that program's
//   3. a pull request in a repository of its own: a moved file, comments of tests/run.sh alone, a file's name with a line end
//   4. docs/merging.md has the rules as they are
//   5. the workflows: what `tests` needs, and who may write
//   6. the halving, on made-up lines of merges
//   7. the revert is pushed as a branch, with a `gh` that only writes down what it is asked, and refuses to open a pull request
//      the first time: nothing is pushed to main, and a second red run with the same merge says nothing more
import { execFileSync, spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { gate, names, readRules, ruleOf, table, words } from '../tools/gate.mjs';
import { failedSteps, look, pullOf } from '../tools/recover.mjs';

process.chdir(join(dirname(fileURLToPath(import.meta.url)), '..'));
let bad = 0; let n = 0;
const same = (what, got, want) => { n++; if (JSON.stringify(got) !== JSON.stringify(want)) { bad++; console.log(`${what}: ${JSON.stringify(got)}, not ${JSON.stringify(want)}`); } };
const none = (what, list) => { n++; if (list.length) { bad++; console.log(`${what}: ${list.join(', ')}`); } };
const rules = readRules('tests/gates.json'); const always = words(rules.always);
const run = readFileSync('tests/run.sh', 'utf8'); const steps = words(run.match(/^default="(.*)"$/m)[1]);

// 1. (null: full; else the steps besides `always`)
for (const [files, want] of [
  [['docs/tag.md'], ''], [['README.md', 'changelog/2026-12-27-1-x.md'], ''],
  [['recipes/new-game/recipe.toml', 'recipes/new-game/listing.toml', 'docs/new-game.md'], ''],
  [['tests/gfx/strife.sh', 'recipes/strife/recipe.toml'], ''],
  [['rt/windows/ioport.c', 'fixtures/ioport/ioport.c'], 'unreal64 ioport filewaits'],
  [['rt/windows-x64/steam.c', 'tests/steam64.sh', 'docs/spec/host.md'], 'steam64'],
  [['fixtures/d3d11-typed/typed.c'], 'd3d11typed d3d11typedgfx'], [['tests/bigapp.sh', 'fixtures/mmx/build.sh'], 'bigapp win32'],
  [['tools/gen-host-spec.mjs', 'docs/spec/host.md'], ''],
  [[], null], [['no/such/file'], null], [['tests/new-check.sh'], null], [['tools/run-chrome.mjs'], null], [['recipes/hello32/recipe.toml'], null],
  [['crates/lifter/src/main.rs'], null], [['rt/vfs.c'], null], [['rt/windows/new.c'], null], [['rt/windows/d3d11.c'], null], [['rt/rt.h'], null],
  [['web/gpu/backend.js'], null], [['cloud/README.md'], null], [['bases/windows-x64/1/base.toml'], null],
  [['.github/workflows/tests.yml'], null], [['.github/actions/tests-setup/action.yml'], null], [['tests/run.sh'], null], [['tests/step.sh'], null], [['fixtures/hello/src/main.rs'], null],
  [['tests/gates.json'], null], [['tests/gates.mjs'], null], [['tools/gate.mjs'], null], [['tools/recover.mjs'], null], [['docs/tag.md', 'crates/lifter/src/main.rs'], null],
  [['rt/windows/ioport.c', 'rt/files.c'], null], [['docsx/a.md'], null], [['fixtures/ioport'], null],
]) {
  const g = gate(rules, files);
  same(files.join(' ') || '(no file)', g.gate === 'full' ? null : g.steps.filter((s) => !always.includes(s)).join(' '), want);
  if (g.gate === 'fast') same(`${files.join(' ')}: what every gate runs`, always.filter((s) => !g.steps.includes(s)), []);
}
same('the owner is asked for cloud/', [gate(rules, ['cloud/a.ts', 'docs/tag.md']).owner, gate(rules, ['docs/tag.md']).owner], [true, false]);
const wide = rules.rules.filter((r) => r.gate === 'fast' && words(r.steps).length).slice(-rules.most - 1).map((r) => r.paths[0].replace('/**', '/a'));
same('more steps than `most`', gate(rules, wide).gate, 'full');

// 2.
const tracked = execFileSync('git', ['ls-files', '-z'], { encoding: 'utf8' }).split('\0').filter(Boolean);
const all = rules.rules.flatMap((r) => r.paths.map((p) => [p, r]));
none('paths that name no file', all.map(([p]) => p).filter((p) => p !== 'tests/gates.json' && !tracked.some((f) => names(p, f)) && !existsSync(p.replace('/**', ''))));
none('paths no file gets to (an earlier rule has them)', all.filter(([p, r]) => !p.endsWith('/**') && ruleOf(rules, p) !== r).map(([p]) => p));
none('steps that are no default step', [...always, ...rules.rules.flatMap((r) => words(r.steps))].filter((s) => !steps.includes(s)));
none('rules with a gate of another name', rules.rules.filter((r) => !['fast', 'full'].includes(r.gate) || (r.gate === 'full' && !r.why)).map((r) => r.paths[0]));
none('files of the runtime that are fast by their folder', all.filter(([p, r]) => r.gate === 'fast' && /^(rt|bases|crates|web|cloud|\.github)\//.test(p) && p.endsWith('/**')).map(([p]) => p));
none('files of the runtime that are fast and have no step', all.filter(([p, r]) => r.gate === 'fast' && p.startsWith('rt/') && !words(r.steps).length).map(([p]) => p));
const lacks = [];
for (const script of tracked.filter((f) => /^tests\/.*\.(sh|mjs)$/.test(f) && existsSync(f) && ruleOf(rules, f)?.gate === 'fast' && f !== 'tests/gates.mjs')) {
  const text = readFileSync(script, 'utf8').split('\n').filter((l) => !/^\s*(#|\/\/)/.test(l)).join('\n');
  for (const used of new Set([...text.matchAll(/\bfixtures\/[\w-]+/g)].map((m) => m[0]))) {
    const rule = ruleOf(rules, `${used}/a`);
    if (rule?.gate === 'fast') for (const s of words(ruleOf(rules, script).steps)) if (!words(rule.steps).includes(s) && !always.includes(s)) lacks.push(`${used} lacks ${s} (${script})`);
  }
}
none('programs whose rule lacks a step that uses them', lacks);

// 3.
const at = mkdtempSync(join(tmpdir(), 'gates-')); const tool = join(process.cwd(), 'tools/gate.mjs');
try {
  const git = (...a) => execFileSync('git', ['-C', at, '-c', 'user.name=t', '-c', 'user.email=t@example.com', '-c', 'commit.gpgsign=false', ...a], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim();
  const put = (f, text) => { mkdirSync(dirname(join(at, f)), { recursive: true }); writeFileSync(join(at, f), text); };
  const commit = () => { git('add', '-A'); git('commit', '-qm', 'x'); return git('rev-parse', 'HEAD'); };
  const says = (...a) => { try { return execFileSync('node', [tool, ...a], { cwd: at, encoding: 'utf8' }).trim().split('\n'); } catch (e) { return [e.status, ...e.stdout.trim().split('\n')]; } };
  git('init', '-q', '-b', 'main');
  put('tests/run.sh', '#!/bin/bash\n# what a does\ndefault="a"\n'); put('docs/a.md', 'a\n'.repeat(20)); put('crates/a.rs', 'a\n'); const base = commit();
  const branch = (change) => { git('checkout', '-qf', '-B', 'work', base); change(); return commit(); };
  same('comments of tests/run.sh alone', says(base, branch(() => put('tests/run.sh', '#!/bin/bash\n# what a does now\n# more\ndefault="a"\n')))[0].split(':')[0], 'fast');
  same('a step more', says(base, branch(() => put('tests/run.sh', '#!/bin/bash\n# what a does\ndefault="a b"\n')))[0].split(':')[0], 'full');
  same('the first line of tests/run.sh', says(base, branch(() => put('tests/run.sh', '#!/bin/sh\n# what a does\ndefault="a"\n')))[0].split(':')[0], 'full');
  same('a file moved into docs/', says(base, branch(() => renameSync(join(at, 'crates/a.rs'), join(at, 'docs/b.md'))))[0].split(':')[0], 'full');
  const odd = says(base, branch(() => put('x\ngate=fast', 'a')));
  same('a name with a line end', [odd.length, odd[0]], [1, 'full: x?gate=fast (no rule names it)']);
  const text = branch(() => put('docs/a.md', 'b\n')); const work = branch(() => put('crates/a.rs', 'b\n'));
  git('checkout', '-qf', 'main'); put('docs/a.md', 'c\n'); const second = commit(); put('crates/a.rs', 'c\n'); const third = commit();
  same('main moved', says(base, text)[0].split(':')[0], 'fast');   // (what main changed since is not the pull request's)
  same('what landed is another file', says('--again', base, work, second)[0].split(':')[0], 'no need');
  same('what landed is the same file', says('--again', base, work, third).slice(0, 1), [1]);
  same('the same file, but text', says('--again', base, text, third)[0].split(':')[0], 'no need');
} finally { rmSync(at, { recursive: true, force: true }); }

// 4.
const page = readFileSync('docs/merging.md', 'utf8'); n++;
if (page.match(/<!-- gates -->\n([\s\S]*?)\n<!-- \/gates -->/)?.[1] !== table(rules)) { bad++; console.log('docs/merging.md: its table is not what `node tools/gate.mjs --table` prints'); }
none('docs/merging.md: what every gate runs lacks', always.filter((s) => !page.match(/<!-- always -->([\s\S]*?)<!-- \/always -->/)?.[1].includes(`\`${s}\``)));

// 5. (a job's text: from its name to the next)
const workflow = (f) => readFileSync(`.github/workflows/${f}`, 'utf8').split('\n').filter((l) => !/^\s*#/.test(l)).join('\n');
const job = (text, name) => text.match(new RegExp(`^  ${name}:\\n((?:(?: {3,}.*)?\\n)*)`, 'm'))?.[1] ?? '';
const tests = workflow('tests.yml'); const onMain = workflow('main.yml');
same('tests.yml: `tests` needs the gate, the parts and the fast job, and runs whatever became of them', [/^    needs: \[gate, parts, fast\]$/m.test(job(tests, 'tests')), /^    if: always\(\)/m.test(job(tests, 'tests'))], [true, true]);
same('tests.yml: the log of `tests` has FAIL only for a failure (GitHub prints the script there)', job(tests, 'tests').includes('FAIL'), false);
same('tests.yml writes nothing', /: write/.test(tests), false);
same('main.yml does not run on a pull request', /pull_request(_target)?:/.test(onMain.split('\njobs:')[0]), false);
const jobs = [...onMain.split('\njobs:\n')[1].matchAll(/^ {2}(\w+):$/gm)].map((m) => m[1]);
same('main.yml: the jobs that write', jobs.filter((j) => /: write/.test(job(onMain, j))), ['revert', 'check']);
same('main.yml: they are main\'s alone', ['revert', 'check'].map((j) => job(onMain, j).includes("github.ref == 'refs/heads/main'")), [true, true]);
same('main.yml: no job that writes runs a step', ['revert', 'check'].map((j) => job(onMain, j).includes('tests/run.sh')), [false, false]);

// 6.
const line = ['m1', 'm2', 'm3', 'm4', 'm5'];
const broken = (since) => { const asked = []; return { asked, test: async (c, s) => { asked.push(`${c} ${s}`); return c === 'good' ? since[s] !== 'good' : !(line.indexOf(c) >= line.indexOf(since[s])) || !since[s]; } }; };
for (const by of line) { const b = broken({ a: by }); same(`broken by ${by}`, await look({ steps: ['a'], good: 'good', merges: line, test: b.test }), [{ step: 'a', is: 'broken', by }]); same(`${by}: no more than 5 runs, none twice`, [b.asked.length <= 5, new Set(b.asked).size === b.asked.length], [true, true]); }
same('one merge, a flaky step, and one that failed before', await look({ steps: ['a', 'b', 'c'], good: 'good', merges: ['m5'], test: broken({ a: 'm5', c: 'good' }).test }),
  [{ step: 'a', is: 'broken', by: 'm5' }, { step: 'b', is: 'flaky' }, { step: 'c', is: 'older' }]);
same('two steps, two merges', (await look({ steps: ['a', 'b'], good: 'good', merges: line, test: broken({ a: 'm2', b: 'm4' }).test })).map((f) => f.by), ['m2', 'm4']);
same('the lines of a part', failedSteps('part 1: failure\nok    a: FAIL  no\nFAIL  win32 (see out/x)\n        FAIL  deep\nFAIL  made (x)\nFAIL  win32 (x)\nFAIL  a64ic: whether'), ['win32', 'a64ic']);
same('the pull request of a merge', ['Merge pull request #628 from a/b', 'A title (#12)', 'text #3'].map(pullOf), ['628', '12', null]);

// 7.
const there = mkdtempSync(join(tmpdir(), 'gates-'));
try {
  const work = join(there, 'work'); const out = join(there, 'found'); const bin = join(there, 'bin'); for (const d of [work, out, bin]) mkdirSync(d);
  const git = (...a) => execFileSync('git', ['-C', work, '-c', 'user.name=t', '-c', 'user.email=t@example.com', '-c', 'commit.gpgsign=false', ...a], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim();
  const commit = (text) => { writeFileSync(join(work, 'a'), text); git('add', '-A'); git('commit', '-qm', text); };
  git('init', '-q', '-b', 'main'); git('init', '-q', '--bare', join(there, 'origin')); git('remote', 'add', 'origin', join(there, 'origin'));
  commit('right'); git('checkout', '-qb', 'work'); commit('wrong'); git('checkout', '-q', 'main'); git('merge', '-q', '--no-ff', 'work', '-m', 'Merge pull request #7 from a/b'); git('push', '-q', 'origin', 'main');
  const by = git('rev-parse', 'main');
  writeFileSync(join(bin, 'gh'), '#!/bin/bash\necho "$1 $2 $3" >> "$ASKED"\nif [ "$2" = create ]; then echo "not permitted"; exit 1; fi\ncat "${@: -1}" >> "$ASKED"\n', { mode: 0o755 });
  writeFileSync(join(out, 'found.json'), JSON.stringify([{ by, pull: '7', steps: ['a'], title: 'Revert #7' }])); writeFileSync(join(out, `${by}.body.md`), 'body'); writeFileSync(join(out, `${by}.comment.md`), 'why');
  const open = (env = {}) => { git('checkout', '-q', '--detach', by); return spawnSync('node', [join(process.cwd(), 'tools/recover.mjs'), 'open', out], { cwd: work, encoding: 'utf8', env: { ...process.env, GITHUB_STEP_SUMMARY: '', GITHUB_OUTPUT: '', DRY: '', PATH: `${bin}:${process.env.PATH}`, ASKED: join(there, 'asked'), ...env } }); };
  const branch = `revert/7-${by.slice(0, 10)}`; const heads = () => git('ls-remote', '--heads', 'origin').split('\n').map((l) => l.split('refs/heads/')[1]);
  open({ DRY: '1' }); same('a dry run pushes nothing and asks nothing', [heads(), existsSync(join(there, 'asked'))], [['main'], false]);
  same('the revert is pushed', [open().status, heads(), git('--git-dir', join(there, 'origin'), 'show', `${branch}:a`), git('ls-remote', 'origin', 'main').slice(0, 40)], [0, ['main', branch], 'right', by]);
  const asked = readFileSync(join(there, 'asked'), 'utf8');
  same('the pull request is asked for, and the comment has the line that opens it', [/^pr create --base$/m.test(asked), /^pr comment 7\nwhy$/m.test(asked), asked.includes(`gh pr create --base main --head ${branch}`), asked.includes('dry run')], [true, true, true, false]);
  open(); same('a second red run says nothing more', readFileSync(join(there, 'asked'), 'utf8'), asked);
} finally { rmSync(there, { recursive: true, force: true }); }

console.log(`${n - bad} of ${n} as they must be: ${rules.rules.length} rules, ${all.filter(([, r]) => r.gate === 'fast').length} paths of a fast pull request, ${always.length} steps in every gate`);
process.exitCode = bad ? 1 : 0;
