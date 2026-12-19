// SPDX-License-Identifier: GPL-2.0-or-later
// tests/folded.mjs: folded text can be found again (docs/folded.md, rule 8 in docs/plan.md).
//   - every record has an id as its heading, once, and a `git show <commit>:<path>` line for its full text
//   - each record's full text is at that commit (checked when the commit is in this clone; CI's is shallow)
//   - every link to folded.md#<id>, anywhere in the repository, names a record
//   - every relative link from a tracked Markdown file to another Markdown file finds it
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join, normalize } from 'node:path';
import { leave } from '../web/leave.mjs';

const root = join(dirname(new URL(import.meta.url).pathname), '..');
process.chdir(root);
const git = (...args) => execFileSync('git', args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] });
const has = (...args) => { try { git(...args); return true; } catch { return false; } };
const problems = [];

const index = readFileSync('docs/folded.md', 'utf8');
const ids = new Map();
let current = null;
for (const line of index.split('\n')) {
  const heading = /^### (\S+)$/.exec(line);
  if (heading) {
    current = heading[1];
    if (ids.has(current)) problems.push(`docs/folded.md: ${current} twice`);
    ids.set(current, null);
    continue;
  }
  const full = /^- \*\*Full text:\*\* `git show ([0-9a-f]{7,40}):([^`]+)`/.exec(line);
  if (full && current) ids.set(current, { commit: full[1], path: full[2] });
}
for (const [id, source] of ids) if (!source) problems.push(`docs/folded.md: ${id} has no "Full text: git show <commit>:<path>" line`);

const commits = new Set([...ids.values()].filter(Boolean).map((s) => s.commit));
let sourcesChecked = 0;
for (const commit of commits) {
  if (!has('cat-file', '-e', `${commit}^{commit}`)) {
    console.log(`commit ${commit} is not in this clone (git fetch --depth=1 origin <its full 40-character id>, or git fetch --unshallow); its records' sources not checked`);
    continue;
  }
  for (const [id, source] of ids) {
    if (source?.commit !== commit) continue;
    sourcesChecked++;
    if (!has('cat-file', '-e', `${commit}:${source.path}`)) problems.push(`docs/folded.md: ${id}: ${source.path} is not at ${commit}`);
  }
}

const files = git('ls-files', '-z').split('\0').filter((f) => f && existsSync(f) && !f.startsWith('docs/design/store/shots/'));
let links = 0;
for (const file of files) {
  if (!/\.(md|sh|mjs|js|ts|rs|c|h|py|toml|yml|yaml|html)$/.test(file)) continue;
  const text = readFileSync(file, 'utf8');
  for (const m of text.matchAll(/folded\.md#([a-z0-9-]+)/g)) {
    links++;
    if (!ids.has(m[1])) problems.push(`${file}: folded.md#${m[1]} is no record`);
  }
  if (!file.endsWith('.md')) continue;
  for (const m of text.matchAll(/\]\(([^)\s#]+\.md)(#[^)\s]*)?\)/g)) {
    const target = m[1];
    if (/^[a-z]+:/.test(target)) continue;
    // a changelog entry's links are read from the repository's root (tools/changelog.mjs)
    const from = file.startsWith('changelog/') ? '.' : dirname(file);
    const path = target.startsWith('/') ? target.slice(1) : normalize(join(from, target));
    if (!existsSync(path)) problems.push(`${file}: a link to ${target}, which is not there`);
  }
}

for (const p of problems) console.log(p);
console.log(`${ids.size} records, ${sourcesChecked} sources found at their commit, ${links} links to them${problems.length ? `; ${problems.length} problems` : ''}`);
leave(problems.length ? 1 : 0);
