#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// tools/gate.mjs: what a pull request must pass before it is merged, by the files it changes (docs/merging.md). The rules
// are tests/gates.json; CI runs main's copy of both, so that a pull request cannot choose its own gate.
//   node tools/gate.mjs <base> <head>       the gate of what <head> changes since it left <base>: `fast` or `full`, why, and
//                                           (fast) the steps of tests/run.sh to run
//   node tools/gate.mjs --files <file>...   the same for these files (-: one a line from the standard input)
//   node tools/gate.mjs --again <tested> <head> [<main>]   must a green run of a full pull request be made again? <tested>:
//                                           main as the run found it (the log of the job `tests` says it); <main>: main now
//                                           (origin/main). Exit status 1 when it must
//   node tools/gate.mjs --table             the rules as docs/merging.md has them
//   --json      the answer as JSON          --rules <file>   other rules than the tests/gates.json beside this script
import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

export const readRules = (file) => JSON.parse(readFileSync(file, 'utf8'));
export const words = (s) => (s ?? '').split(' ').filter(Boolean);
export const names = (pattern, file) => (pattern.endsWith('/**') ? file.startsWith(pattern.slice(0, -2)) : file === pattern);
export const ruleOf = (rules, file) => rules.rules.find((r) => r.paths.some((p) => names(p, file)));
// (a file's name comes from a pull request: nothing in it may end a line of the log or of a job's outputs)
const plain = (s) => s.replace(/[^\x20-\x7e]/g, '?').slice(0, 200);

// commentsOnly: those of the files of which only comments changed; it counts for the ones `comments` lists
export function gate(rules, files, commentsOnly = new Set()) {
  if (!files.length) return { gate: 'full', why: 'no changed file is known', steps: [], owner: false };
  const covering = new Set(); const full = new Map(); let owner = false;
  for (const file of files) {
    if (commentsOnly.has(file) && rules.comments.includes(file)) continue;
    const rule = ruleOf(rules, file);
    if (rule?.owner) owner = true;
    if (rule?.gate !== 'fast') { const why = rule?.why ?? 'no rule names it'; full.set(why, [...(full.get(why) ?? []), plain(file)]); }
    else for (const s of words(rule.steps)) covering.add(s);
  }
  if (full.size) return { gate: 'full', why: [...full].map(([why, list]) => `${list[0]}${list.length > 1 ? ` and ${list.length - 1} more` : ''} (${why})`).join('; '), steps: [], owner };
  if (covering.size > rules.most) return { gate: 'full', why: `${covering.size} steps cover its files, more than ${rules.most}`, steps: [], owner };
  const steps = [...words(rules.always), ...covering].filter((s, i, all) => all.indexOf(s) === i);
  return { gate: 'fast', why: `${files.length} file${files.length > 1 ? 's' : ''}, each of a small reach; ${covering.size ? `covered by ${[...covering].join(' ')}` : 'no step covers them but those every gate runs'}`, steps, owner };
}

const git = (...args) => execFileSync('git', args, { encoding: 'utf8', maxBuffer: 1 << 28, stdio: ['ignore', 'pipe', 'inherit'] });
// (both names of a file that was moved)
export const changed = (from, to) => git('diff', '--name-only', '--no-renames', '-z', from, to).split('\0').filter(Boolean);
const show = (commit, file) => { try { return git('show', `${commit}:${file}`); } catch { return null; } };
const code = (text) => text?.split('\n').filter((l) => !/^\s*#(?!!)/.test(l)).join('\n');
export const onlyComments = (rules, from, to, files) =>
  new Set(files.filter((f) => rules.comments.includes(f) && show(from, f) !== null && code(show(from, f)) === code(show(to, f))));

export const table = (rules) => ['| Files | Gate | Steps besides those every gate runs |', '|---|---|---|',
  ...rules.rules.map((r) => `| ${r.paths.map((p) => `\`${p}\``).join(', ')} | ${r.gate}${r.owner ? ', and the owner\'s approval' : ''} | ${
    r.gate === 'full' ? `all: ${r.why}` : [words(r.steps).map((s) => `\`${s}\``).join(', '), r.why].filter(Boolean).join(': ')} |`),
  '| anything else | full | all |'].join('\n');

function main(args) {
  const take = (name) => { const i = args.indexOf(name); return i < 0 ? null : args.splice(i, 2)[1]; };
  const flag = (name) => { const i = args.indexOf(name); if (i >= 0) args.splice(i, 1); return i >= 0; };
  const rules = readRules(take('--rules') ?? fileURLToPath(new URL('../tests/gates.json', import.meta.url)));
  const json = flag('--json');
  if (flag('--table')) { console.log(table(rules)); return 0; }
  if (flag('--again')) {
    const [tested, head, now = 'origin/main'] = args;
    const since = changed(tested, now); const base = git('merge-base', now, head).trim(); const mine = new Set(changed(base, head));
    const quiet = onlyComments(rules, tested, now, since);
    const both = since.filter((f) => mine.has(f) && !quiet.has(f) && ruleOf(rules, f)?.gate !== 'fast');
    console.log(both.length ? `run it again: main has since changed ${both.map(plain).join(', ')} too` : `no need: of the ${since.length} files main has since changed, this pull request changes none that is full`);
    return both.length ? 1 : 0;
  }
  let files; let quiet;
  if (flag('--files')) files = args[0] === '-' ? readFileSync(0, 'utf8').split('\n').filter(Boolean) : args;
  else {
    if (args.length !== 2) { console.error('usage: node tools/gate.mjs <base> <head> | --files <file>... | --again <tested> <head> [<main>] | --table'); return 2; }
    const from = git('merge-base', args[0], args[1]).trim();
    files = changed(from, args[1]); quiet = onlyComments(rules, from, args[1], files);
  }
  const g = gate(rules, files, quiet);
  if (json) console.log(JSON.stringify(g));
  else console.log([`${g.gate}: ${g.why}`, ...(g.steps.length ? [`steps: ${g.steps.join(' ')}`] : []), ...(g.owner ? ['needs the owner\'s approval'] : [])].join('\n'));
  return 0;
}
if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) process.exitCode = main(process.argv.slice(2));
