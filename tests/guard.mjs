// SPDX-License-Identifier: GPL-2.0-or-later
// tests/guard.mjs (tests/run.sh guard runs it): tools/guard.mjs on repositories made here, in a temporary folder.
//   1. a clean tree with what its guard.toml allows (a picture at its path, an example home folder): nothing refused
//   2. a tree with one file of each kind it refuses: each signature (a PE, a DXBC shader inside binary data, Bink 1 and
//      2, FMOD's FSB3, FSB4 inside a pack, FSB5, an Unreal package, an Inno Setup slice, a cabinet, ELF, Mach-O,
//      wasm, zip, gzip, a picture outside its allowed path, a PE under an allowed picture's name, UTF-16 text, a
//      program inside an installer, a program as base64 in a text file), a file over the size limit, the home folders
//      of macOS, Linux and Windows, an address, lifted C by its first line and by its name, a cache folder, a
//      force-added ignored file, two private patterns (git config and the file in .git), an entry with no reason and
//      one that matches nothing: each refused under its rule, and nothing else (no placeholder home folder, URL,
//      address on a copyright line, noreply address, package version or file name)
//   3. a branch that adds a DLL and removes it again, one commit's message naming a home folder: with the base
//      (--base, and GUARD_BASE) both are refused although the tree is clean; without a base only the tree is checked;
//      --tree <commit> reads that commit's files; a base that is not in the clone stops it (exit status 2)
//   4. tools/pre-push-guard.sh as git runs it: a new branch whose history has the DLL is refused (with a pattern of
//      .git/pisco-private matching its message), a push of nothing new is not
// The private strings are put together at run time, so that this file holds none.
import { spawnSync, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const guard = path.join(path.dirname(new URL(import.meta.url).pathname), '..', 'tools', 'guard.mjs');
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-guard-test-'));
const errors = [];
let cases = 0;
const U = '/Us' + 'ers/', H = '/ho' + 'me/', W = 'C:\\\\Us' + 'ers\\\\', name = 'some' + 'one';
const mail = name + '@' + 'mail-provider.org';

function repo(dir) {
  fs.mkdirSync(dir, { recursive: true });
  const git = (...args) => execFileSync('git', ['-C', dir, '-c', 'user.name=guard test', '-c', 'user.email=guard-test@example.org', ...args], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
  git('init', '-q', '-b', 'main');
  const put = (p, data) => { fs.mkdirSync(path.dirname(path.join(dir, p)), { recursive: true }); fs.writeFileSync(path.join(dir, p), data); };
  return { git, put, dir };
}
function run(dir, args = [], env = {}) {
  const r = spawnSync('node', [guard, ...args], { cwd: dir, encoding: 'utf8', env: { ...process.env, GUARD_BASE: '', ...env } });
  const found = new Map(); let rule = null;
  for (const line of r.stdout.split('\n')) {
    const h = /^(\w+): /.exec(line); if (h && !line.startsWith('guard: ')) { rule = h[1]; continue; }
    if (!line.startsWith('  ') || !rule) continue;
    const at = line.indexOf(': '); const where = line.slice(2, at).replace(/ \(commit [^)]*\)$/, '').replace(/:\d+$/, '');
    const key = `${rule} ${where}`; found.set(key, [...(found.get(key) ?? []), line.slice(at + 2)]);
  }
  return { status: r.status, out: r.stdout + r.stderr, found };
}
function expect(what, r, status, keys, says = {}) {
  cases++;
  const bad = [];
  if (r.status !== status) bad.push(`exit status ${r.status}, not ${status}`);
  for (const k of keys) if (!r.found.has(k)) bad.push(`not refused: ${k}`);
  for (const k of r.found.keys()) if (!keys.includes(k)) bad.push(`refused, but should not be: ${k} (${r.found.get(k)[0]})`);
  for (const [k, s] of Object.entries(says)) if (r.found.has(k) && !r.found.get(k).some((w) => w.includes(s))) bad.push(`${k} does not say "${s}": ${r.found.get(k)[0]}`);
  if (bad.length) errors.push(`${what}:\n    ${bad.join('\n    ')}\n${r.out.split('\n').map((l) => `      | ${l}`).join('\n')}`);
}

// ---- bytes of each kind
const bytes = (n, at = {}) => { const b = Buffer.alloc(n); for (const [o, v] of Object.entries(at)) (typeof v === 'string' ? Buffer.from(v, 'latin1') : v).copy(b, Number(o)); return b; };
const le32 = (v) => { const b = Buffer.alloc(4); b.writeUInt32LE(v); return b; };
const pe = () => bytes(512, { 0: 'MZ', 0x3c: le32(0x80), 0x80: 'PE\0\0' });
const noise = (n) => { const b = Buffer.alloc(n); for (let i = 0; i < n; i++) b[i] = (i * 37 + 11) & 0xff; return b; };
const LIST = `schema = 1
size_limit = 4096

[[allow]]
rule = "binary"
path = "assets/*.png"
kinds = ["png"]
reason = "the project's pictures"

[[allow]]
rule = "home"
name = "player"
reason = "the user a runtime gives an app"
`;
const png = bytes(64, { 0: '\x89PNG\r\n\x1a\n' });

// ---- 1. a clean tree
const clean = repo(path.join(tmp, 'clean'));
clean.put('guard.toml', LIST);
clean.put('.gitignore', 'out/\n*.log\n');
clean.put('assets/logo.png', png);
clean.put('README.md', `The runtime's user has ${H}player and C:\\Users\\player.\nCopyright 2026 Some One <${mail}>\n`);
clean.git('add', '-A'); clean.git('commit', '-q', '-m', 'first');
expect('a clean tree', run(clean.dir), 0, []);

// ---- 2. one of each
const bad = repo(path.join(tmp, 'bad'));
bad.put('guard.toml', `${LIST}
[[allow]]
rule = "built"
path = "fixtures/gone/*.wasm"
reason = "a fixture that is not there any more"

[[allow]]
rule = "email"
path = "docs/contacts.md"
`);
bad.put('.gitignore', 'out/\n*.log\n');
bad.put('assets/logo.png', png);
const fsb4 = noise(256); bytes(24, { 0: 'FSB4', 16: le32(0x40000) }).copy(fsb4, 64);
const dxbc = noise(400); dxbc[5] = 0; bytes(32, { 0: 'DXBC', 20: le32(1), 24: le32(64), 28: le32(1) }).copy(dxbc, 100);
const installer = noise(1024); installer[3] = 0; pe().subarray(0, 0x84).copy(installer, 512); installer.writeUInt32LE(0x80, 512 + 0x3c);
const files = {
  'sig/pe.bin': [pe(), 'Windows program'],
  'sig/dxbc.bin': [dxbc, 'DXBC'],
  'sig/movie.bik': [bytes(64, { 0: 'BIKi', 4: le32(56), 8: le32(10), 20: le32(640), 24: le32(480) }), 'Bink'],
  'sig/movie.bk2': [bytes(64, { 0: 'KB2j', 4: le32(56), 8: le32(10), 20: le32(640), 24: le32(480) }), 'Bink'],
  'sig/sound3.fsb': [bytes(64, { 0: 'FSB3', 16: le32(0x30001) }), 'FMOD'],
  'sig/sounds.pak': [fsb4, 'FMOD'],
  'sig/sound5.fsb': [bytes(64, { 0: 'FSB5', 4: le32(1), 8: le32(3) }), 'FMOD'],
  'sig/level.u': [bytes(64, { 0: '\xc1\x83\x2a\x9e' }), 'Unreal'],
  'sig/setup-1.bin': [bytes(64, { 0: 'idska32\x1a' }), 'Inno Setup'],
  'sig/redist.cab': [bytes(64, { 0: 'MSCF', 24: '\x03\x01' }), 'cabinet'],
  'sig/elf.bin': [bytes(64, { 0: '\x7fELF\x02\x01\x01' }), 'ELF'],
  'sig/macho.bin': [bytes(64, { 0: '\xcf\xfa\xed\xfe' }), 'Mach-O'],
  'sig/module.wasm': [bytes(16, { 0: '\0asm\x01\0\0\0' }), 'WebAssembly'],
  'sig/data.zip': [bytes(64, { 0: 'PK\x03\x04' }), 'zip'],
  'sig/data.gz': [bytes(64, { 0: '\x1f\x8b\x08' }), 'gzip'],
  'sig/elsewhere.png': [png, 'PNG'],
  'assets/fake.png': [pe(), 'Windows program'],
  'sig/utf16.txt': [Buffer.from('\ufeffhello, UTF-16\n', 'utf16le'), 'zero bytes'],
  'sig/installer.dat': [installer, 'Windows program or DLL (PE) at byte 512'],
  'text/base64.txt': [`const data = "${pe().toString('base64')}";\n`, 'as base64 at line 1'],
};
for (const [p, [data]] of Object.entries(files)) bad.put(p, data);
bad.put('big/data.txt', 'hello, world\n'.repeat(400));
bad.put('text/home-mac.md', `It lives in ${U}${name}/games, not in ${U}<you>/games.\n`);
bad.put('text/home-linux.sh', `cd ${H}${name}/src; curl https://example.org${H}page\n`);
bad.put('text/home-win.c', `const char *p = "${W}${name}\\\\AppData";\n`);
bad.put('text/mail.md', `Write to ${mail}.\nCopyright 2026 Some One <${mail}>\nCo-Authored-By: a bot <noreply@example.com>\n"lodash@4.17.21", icon@2x.png\n`);
bad.put('lifted/prog.c', '#define LIFTED_CODE 1\n#include "cpu.h"\nvoid f_401000(void) {}\n');
bad.put('build/app_3.c', 'int x;\n');
bad.put('node_modules/x/index.js', 'module.exports = 1;\n');
bad.put('logs/run.log', 'a log\n');
bad.put('text/notes.md', 'the Secret-Word is here\n');
bad.put('text/notes2.md', 'and the other thing too\nCopyright 2026 other thing\n');
bad.git('add', '-A'); bad.git('add', '-f', 'logs/run.log'); bad.git('commit', '-q', '-m', 'all of it');
bad.git('config', 'pisco.private', 'secret-word');
fs.writeFileSync(path.join(bad.dir, '.git', 'pisco-private'), '# mine\nother thing\n');
const kinds = Object.fromEntries(Object.entries(files).map(([p, [, s]]) => [`binary ${p}`, s]));
expect('one of each', run(bad.dir, ['--personal']), 1, [
  ...Object.keys(kinds), 'built sig/module.wasm', 'size big/data.txt', 'home text/home-mac.md', 'home text/home-linux.sh', 'home text/home-win.c',
  'email text/mail.md', 'built lifted/prog.c', 'built build/app_3.c', 'built node_modules/x/index.js', 'ignored logs/run.log',
  'private text/notes.md', 'private text/notes2.md', 'list guard.toml',
], { ...kinds, 'list guard.toml': 'matches nothing', 'private text/notes.md': 'pisco.private #1', 'private text/notes2.md': 'pisco-private line 2' });
const r2 = run(bad.dir, ['--personal']);
cases++;
if (!r2.found.get('list guard.toml')?.some((w) => w.includes('a reason is missing'))) errors.push('an entry with no reason: not refused');
if (/someone|mail-provider|Secret-Word/i.test(r2.out)) errors.push('what is shown of home folders, addresses and private matches is not masked');

// ---- 3. a branch's commits
const br = repo(path.join(tmp, 'branch'));
br.put('guard.toml', LIST); br.put('.gitignore', 'out/\n'); br.put('assets/logo.png', png); br.put('README.md', `${H}player\n`);
br.git('add', '-A'); br.git('commit', '-q', '-m', 'base');
const base = br.git('rev-parse', 'HEAD').trim();
br.put('bin/game.dll', pe()); br.git('add', '-A'); br.git('commit', '-q', '-m', `Add the game's DLL\n\nFrom ${U}${name}/Downloads.\n\nCo-Authored-By: a bot <noreply@example.com>`);
const leak = br.git('rev-parse', 'HEAD').trim();
br.git('rm', '-q', 'bin/game.dll'); br.git('commit', '-q', '-m', 'Remove it again');
const message = `home commit ${leak.slice(0, 10)}'s message, line 3`;
expect('a file added and removed, a message (--base)', run(br.dir, ['--base', base]), 1, ['binary bin/game.dll', 'built bin/game.dll', message], { 'binary bin/game.dll': 'Windows program' });
expect('the same with GUARD_BASE', run(br.dir, [], { GUARD_BASE: base }), 1, ['binary bin/game.dll', 'built bin/game.dll', message]);
expect('no base: the tree only', run(br.dir), 0, []);
expect('--tree <commit>', run(br.dir, ['--tree', leak]), 1, ['binary bin/game.dll', 'built bin/game.dll']);
const gone = run(br.dir, [], { GUARD_BASE: '0123456789abcdef0123456789abcdef01234567' });
cases++;
if (gone.status !== 2 || !gone.out.includes('not in this clone')) errors.push(`a base not in the clone: exit status ${gone.status}\n${gone.out}`);


// ---- 4. tools/pre-push-guard.sh, run as git runs a pre-push hook (the guard copied beside it, untracked)
fs.mkdirSync(path.join(br.dir, 'tools'));
for (const f of ['guard.mjs', 'toml.mjs']) fs.copyFileSync(path.join(path.dirname(guard), f), path.join(br.dir, 'tools', f));
br.git('update-ref', 'refs/remotes/origin/main', base);
fs.writeFileSync(path.join(br.dir, '.git', 'pisco-private'), 'game.s dll\n');
const head = br.git('rev-parse', 'HEAD').trim(), zeros = '0'.repeat(40);
const hook = (line) => spawnSync('bash', [path.join(path.dirname(guard), 'pre-push-guard.sh'), 'origin', 'url'], { cwd: br.dir, input: line + '\n', encoding: 'utf8' });
const pushed = hook(`refs/heads/main ${head} refs/heads/main ${zeros}`);
cases++;
if (pushed.status !== 1 || !pushed.stdout.includes('bin/game.dll') || !pushed.stdout.includes("message, line 3") || !pushed.stdout.includes('pisco-private line 1')) {
  errors.push(`the pre-push hook, a new branch with the DLL in its history: exit status ${pushed.status}\n${pushed.stdout}${pushed.stderr}`);
}
const again = hook(`refs/heads/main ${head} refs/heads/main ${head}`);
cases++;
if (again.status !== 0) errors.push(`the pre-push hook, nothing new: exit status ${again.status}\n${again.stdout}${again.stderr}`);

fs.rmSync(tmp, { recursive: true, force: true });
if (errors.length) { console.log(errors.join('\n')); process.exit(1); }
console.log(`tests/guard.mjs: ${cases} cases as expected (${Object.keys(files).length} kinds of bytes, size, home folders, addresses, lifted and built files, a force-added one, private patterns, the list, a branch's history, the pre-push hook)`);
