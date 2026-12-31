#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// tools/recover.mjs: main is red: which merge broke it, and the pull request that takes it back (docs/merging.md#when-main-is-red).
// .github/workflows/main.yml runs it after a red run of the four parts, in two jobs:
//   node tools/recover.mjs find <out>   (reads only) RED: the red commit; SAID: the folder with what its parts said (or STEPS:
//        the steps that failed); GREENS: a file with the commits of green runs, newest first (or GOOD: one). The failed steps
//        run once more on RED: one that passes now is flaky. They run on the last green commit: one that fails there too was
//        not broken by a merge. For the others it halves the merges between, running only the failed step, and last runs it on
//        RED with the merge it found reverted. Writes <out>/found.json, and for each merge the text of the pull request and of
//        the comment, and says all of it
//   node tools/recover.mjs open <out>   (writes) for each merge found: a branch from main with its revert, pushed; a pull
//        request; a comment on the pull request it came from. Merges nothing. DRY=1 says what it would do
// Needs what tests/run.sh needs. `find` checks other commits out in this clone and removes what is not tracked there: not for
// a folder someone works in (it stops when CI is not set).
import { execFileSync, spawnSync } from 'node:child_process';
import { appendFileSync, existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const MOST_STEPS = 4;      // looked for in one run; the others are named
const MOST_MERGES = 20;    // looked at when no green run is known
const LOG_LINES = 30;

// steps: those that failed; merges: main's commits after `good`, oldest first, the last the red one; test(commit, step): whether
// the step passes there. What became of each step: flaky, older (it fails at `good` too) or the merge that broke it
export async function look({ steps, good, merges, test }) {
  const kept = new Map();
  const passes = async (commit, step) => { const k = `${commit} ${step}`; if (!kept.has(k)) kept.set(k, await test(commit, step)); return kept.get(k); };
  const found = [];
  for (const step of steps) {
    if (await passes(merges.at(-1), step)) { found.push({ step, is: 'flaky' }); continue; }
    if (!await passes(good, step)) { found.push({ step, is: 'older' }); continue; }
    let lo = -1; let hi = merges.length - 1;   // it passes at lo (-1: good) and fails at hi
    while (hi - lo > 1) { const mid = (lo + hi) >> 1; if (await passes(merges[mid], step)) lo = mid; else hi = mid; }
    found.push({ step, is: 'broken', by: merges[hi] });
  }
  return found;
}
// the steps the parts' lines name as failed
export const failedSteps = (text) => [...new Set([...text.matchAll(/^FAIL {2}([a-z0-9]+)\b/gm)].map((m) => m[1]))].filter((s) => s !== 'made');
export const pullOf = (subject) => subject.match(/^Merge pull request #(\d+) /)?.[1] ?? subject.match(/\(#(\d+)\)$/)?.[1] ?? null;

const say = (s) => { console.log(s); if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${s}\n\n`); };
const git = (...args) => execFileSync('git', args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'inherit'] }).trim();
const tried = (cmd, args, env = {}) => { const r = spawnSync(cmd, args, { encoding: 'utf8', maxBuffer: 1 << 28, env: { ...process.env, ...env }, stdio: ['ignore', 'pipe', 'pipe'] }); return { ok: r.status === 0, text: `${r.stdout ?? ''}${r.stderr ?? ''}`.trim() }; };
const revert = (merge) => tried('git', ['-c', 'user.name=github-actions[bot]', '-c', 'user.email=41898282+github-actions[bot]@users.noreply.github.com',
  'revert', '--no-edit', ...(git('rev-list', '--parents', '-n', '1', merge).split(' ').length > 2 ? ['-m', '1'] : []), merge]);
const fence = (log) => `~~~~~~text\n${log.replace(/^~{3,}/gm, '')}\n~~~~~~`;

async function find(out) {
  if (!process.env.CI) throw new Error('find checks out other commits and cleans this clone: only where CI is set');
  mkdirSync(out, { recursive: true });
  const red = git('rev-parse', '--verify', `${process.env.RED}^{commit}`);
  let steps = (process.env.STEPS ?? '').split(' ').filter((s) => /^[a-z0-9]+$/.test(s));
  if (!steps.length && process.env.SAID && existsSync(process.env.SAID)) steps = failedSteps(readdirSync(process.env.SAID).map((f) => readFileSync(join(process.env.SAID, f), 'utf8')).join('\n'));
  const done = (found) => writeFileSync(join(out, 'found.json'), JSON.stringify(found, null, 1));
  done([]);
  if (!steps.length) { say(`main is red at ${red}, and no step says FAIL: a part ended outside its steps (its set-up, the licences, its time). Look at its log; no merge is looked for.`); return; }
  if (steps.length > MOST_STEPS) { say(`${steps.length} steps failed: ${steps.join(' ')}. The first ${MOST_STEPS} are looked for.`); steps = steps.slice(0, MOST_STEPS); }
  const line = git('rev-list', '--first-parent', red).split('\n');
  const greens = process.env.GOOD ? [git('rev-parse', '--verify', `${process.env.GOOD}^{commit}`)] : existsSync(process.env.GREENS ?? '') ? readFileSync(process.env.GREENS, 'utf8').split('\n').filter(Boolean) : [];
  const at = line.findIndex((c, i) => i > 0 && greens.includes(c));
  const good = at > 0 ? line[at] : line[Math.min(MOST_MERGES, line.length - 1)];
  const merges = line.slice(0, line.indexOf(good)).reverse();
  if (!merges.length) { say(`${red} has no commit before it to compare with.`); return; }
  say(`main is red at ${red}: ${steps.join(' ')}. ${at > 0 ? 'The last green run was at' : 'No green run is known; taken as good:'} ${good}, ${merges.length} merge${merges.length > 1 ? 's' : ''} before.`);

  const logs = new Map();
  const run = (what, step) => {   // the step on what is checked out, from a clean tree (cargo's folders are kept)
    const t0 = Date.now();
    git('clean', '-xdfq', '-e', 'target', '-e', 'node_modules');
    mkdirSync('out', { recursive: true });
    const setup = tried('tools/setup-toolchain.sh', 'wasi mingw rust naga reuse musl spirv dotnet'.split(' '));
    if (!setup.ok) throw new Error(`the toolchains of ${what} could not be made: ${setup.text.slice(-500)}`);
    const r = step === 'build' ? tried('tests/run.sh', ['build']) : tried('tests/run.sh', ['build', step], { BUILD_ONLY: '1' });   // (without its unit tests)
    // (a step the commit does not have yet cannot fail there: the merge that brought it did)
    const passed = r.ok || r.text.includes(`unknown step: ${step}`);
    const log = join('out', `test-${step}.log`);
    logs.set(`${what} ${step}`, passed ? '' : `${r.text.split('\n').filter((l) => /^(FAIL|skip) /.test(l)).join('\n')}\n${existsSync(log) ? readFileSync(log, 'utf8').trimEnd().split('\n').slice(-LOG_LINES).join('\n') : ''}`.trim());
    console.log(`  ${step} at ${what}: ${passed ? 'passes' : 'fails'} (${Math.round((Date.now() - t0) / 1000)} s)`);
    return passed;
  };
  const test = (commit, step) => { git('checkout', '-qf', '--detach', commit); return run(commit, step); };
  const looked = await look({ steps, good, merges, test });
  for (const f of looked) {
    if (f.is === 'flaky') say(`\`${f.step}\` passes when it runs again on ${red}: flaky. Run the failed jobs of this run again; nothing is reverted.`);
    if (f.is === 'older') say(`\`${f.step}\` fails at ${good} too, which was green: it was not a merge that broke it (the runner, a download, a date). Nothing is reverted.`);
  }
  const found = [];
  for (const by of new Set(looked.filter((f) => f.by).map((f) => f.by))) {
    const mine = looked.filter((f) => f.by === by).map((f) => f.step); const subject = git('log', '-1', '--format=%s', by); const pull = pullOf(subject);
    git('checkout', '-qf', '--detach', red);
    const back = revert(by); let mended = null;
    if (back.ok) mended = mine.every((s) => run(`${red} without ${by}`, s)); else tried('git', ['revert', '--abort']);
    const name = pull ? `#${pull}` : by.slice(0, 10); const list = mine.map((s) => `\`${s}\``).join(', ');
    const proof = mended ? `With it reverted on ${red.slice(0, 10)}, ${list} passes.` : mended === null ? 'It does not revert cleanly: the revert is to be made by hand.' : `With it reverted on ${red.slice(0, 10)}, ${list} still fails: look before merging the revert.`;
    const log = mine.map((s) => fence(logs.get(`${by} ${s}`))).join('\n\n');
    const body = `main is red since ${name} (${by}): ${list} passes on the commit before it and fails on it.\n\n${proof}\n\nThe end of the log:\n\n${log}\n\nOpened by \`.github/workflows/main.yml\` (docs/merging.md, "When main is red"). Nothing merges it by itself.\n`;
    const comment = `main is red since this was merged (${by}): ${list} passes on the commit before it and fails on it. ${proof}\n\nTo land it again: a new pull request with the change and its repair; it runs the failed step.\n\nThe end of the log:\n\n${log}\n`;
    const f = { by, pull, steps: mine, clean: back.ok, mended, branch: `revert/${pull ?? 'commit'}-${by.slice(0, 10)}`, title: `Revert ${name}: ${mine.join(', ')} fails on main` };
    writeFileSync(join(out, `${by}.body.md`), body); writeFileSync(join(out, `${by}.comment.md`), comment); found.push(f);
    say(`${name} (${by}, "${subject}") broke ${list}. ${proof}`);
  }
  git('checkout', '-qf', '--detach', red);
  done(found);
}

function open(out) {
  const dry = process.env.DRY === '1'; const branches = [];
  // (what `find` wrote is read as data: a commit of main's own line, a number, names of steps)
  const line = new Set(git('rev-list', '--first-parent', 'HEAD').split('\n')); const main = git('rev-parse', 'HEAD');
  for (const f of JSON.parse(readFileSync(join(out, 'found.json'), 'utf8'))) {
    if (!/^[0-9a-f]{40}$/.test(f.by) || !line.has(f.by) || !/^(\d+)?$/.test(f.pull ?? '') || f.steps.some((s) => !/^[a-z0-9]+$/.test(s))) throw new Error(`not a merge of main's: ${JSON.stringify(f).slice(0, 200)}`);
    const branch = `revert/${f.pull ?? 'commit'}-${f.by.slice(0, 10)}`; const body = join(out, `${f.by}.body.md`); const comment = `${readFileSync(join(out, `${f.by}.comment.md`), 'utf8')}\n`;
    if (git('ls-remote', '--heads', 'origin', branch)) { say(`${branch} is there already: an earlier red run found the same merge. Nothing more is said.`); continue; }
    git('checkout', '-qf', '-B', branch, main);
    const back = revert(f.by); let said;
    if (!back.ok) { tried('git', ['revert', '--abort']); said = `It does not revert cleanly on main (${main.slice(0, 10)}): the revert is to be made by hand (\`git revert -m 1 ${f.by}\`).`; }
    else if (dry) { said = `(dry run) The revert applies to ${main.slice(0, 10)}: ${git('diff', '--shortstat', main, 'HEAD')}.`; say(`would push ${branch} and open "${f.title}":\n\n${readFileSync(body, 'utf8')}`); }
    else {
      git('push', '-q', 'origin', `HEAD:refs/heads/${branch}`); branches.push(branch);
      const pr = tried('gh', ['pr', 'create', '--base', 'main', '--head', branch, '--title', f.title, '--body-file', body]);
      said = pr.ok ? `The revert is ${pr.text.split('\n').at(-1)}.` : `The revert is the branch \`${branch}\`; its pull request could not be opened here (${pr.text.split('\n').at(-1)}): \`gh pr create --base main --head ${branch} --fill\`.`;
    }
    say(said);
    if (!f.pull) continue;
    if (dry) say(`would comment on #${f.pull}:\n\n${comment}${said}`);
    else { const text = join(out, 'comment.md'); writeFileSync(text, `${comment}${said}\n`); const c = tried('gh', ['pr', 'comment', f.pull, '--body-file', text]); say(c.ok ? `said on #${f.pull}` : `no comment on #${f.pull}: ${c.text}`); }
  }
  git('checkout', '-qf', '--detach', main);
  if (process.env.GITHUB_OUTPUT) appendFileSync(process.env.GITHUB_OUTPUT, `branches=${JSON.stringify(branches)}\n`);
}

if (process.argv[1] && fileURLToPath(import.meta.url) === resolve(process.argv[1])) {
  const [what, out] = process.argv.slice(2);
  if (what === 'find' && out) await find(resolve(out));
  else if (what === 'open' && out) open(resolve(out));
  else { console.error('usage: node tools/recover.mjs find|open <out>'); process.exitCode = 2; }
}
