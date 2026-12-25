// SPDX-License-Identifier: GPL-2.0-or-later
// tools/guard.mjs: what must not be in the repository, refused (docs/plan.md, rule 4: nothing of an app; and nothing
// private, as the repository is public). tests/run.sh guard runs it, on every pull request; tests/guard.mjs tests it.
//   node tools/guard.mjs [--base <rev>] [--tree <rev>] [--history] [--personal] [--private <regex>]... [--repo <dir>]
// It reads the files git tracks, as they are in the checkout (--tree <rev>: as that commit has them), and with a base
// (--base, else GUARD_BASE, else where HEAD left origin/main) every blob the commits of <base>..HEAD added and those
// commits' messages: a file added and removed again in a pull request is still in the history its merge keeps.
// --history: all of HEAD's history (an audit: 8 s for main's 1,121 commits). Refused, each with where it is, its rule
// and how to fix or allow it:
//   binary   a file whose bytes are a program's or an app's: a Windows or DOS program (MZ, PE), ELF, Mach-O, a Java
//            class, wasm, a DXBC shader, Bink video, an FMOD sound bank (FSB3 to FSB5), an Unreal package, Inno
//            Setup's data, a cabinet, an MSI, an archive (zip, gzip, xz, zstd, bzip2, 7z, rar, tar, ar, a disc image),
//            a picture, a sound, a video, a font, a PDF, a database; one of the app kinds inside a binary file (a
//            program in an installer, shaders in a cache) or as a long run of base64 or hex in a text file; and any
//            other file with a zero byte in it (binary data, or text in UTF-16)
//   size     a file over guard.toml's size_limit
//   built    lifted output (the lifter's C by its lines: #define LIFTED_CODE and the other front ends'; by its names:
//            app.c, app_<n>.c, app_decls.h, app.env), a shader translated by dxbc2wgsl, and build products and caches
//            by name (*.wasm, *.o, *.obj, *.a, *.lib, *.so, *.dylib, *.dll, *.exe, *.pdb, *.pyc, *.class; out/,
//            target/, node_modules/, __pycache__/, .cache/; .DS_Store)
//   ignored  a file that the repository's .gitignore files ignore, added with git add -f
//   home     a home folder: /Users/<name>, /home/<name>, C:\Users\<name> (or C:/Users, Documents and Settings),
//            but the system's own (Shared, Public, Default, All Users) and the examples guard.toml lists
//   email    an e-mail address, but on a copyright or authorship line (Copyright, SPDX-FileCopyrightText, Author,
//            a patch's From:, Co-Authored-By, Signed-off-by, ...), a noreply address, git@ (an SSH remote), or a
//            reserved domain (example.com, .org and .net; .example, .invalid, .test, .localhost)
//   private  a pattern of your own, which the repository cannot name: --private <regex>, and with --personal the
//            values of `git config --get-all pisco.private` and the lines of <git common dir>/pisco-private (a file
//            inside .git, never committed). Case is ignored; file names are searched too; lines of copyright and
//            authorship are not (the name a commit is signed with is public anyway)
// guard.toml lists what the repository holds on purpose, each once with its reason; an entry that matches nothing
// is refused too. What is shown of a home folder's name, an address or a private match is masked (n***).
// Exit status: 0 nothing found, 1 something refused, 2 it could not run (no guard.toml, a base not in this clone).
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { parseToml } from './toml.mjs';
import { leave } from '../web/leave.mjs';

const argv = process.argv.slice(2);
const opt = (name) => { const i = argv.indexOf(name); return i >= 0 ? argv[i + 1] : undefined; };
const opts = (name) => argv.flatMap((a, i) => (a === name ? [argv[i + 1]] : []));
const stop = (m) => { console.log(`guard: ${m}`); process.exit(2); };
const repo = path.resolve(opt('--repo') ?? '.');
const git = (args, input) => {
  const r = spawnSync('git', ['-C', repo, ...args], { input, maxBuffer: 1 << 30 });
  if (r.status !== 0) throw new Error(`git ${args.join(' ')}: ${r.stderr.toString().trim()}`);
  return r.stdout;
};
const gitText = (args, input) => git(args, input).toString('utf8');
const tryGit = (args) => { try { return gitText(args).trim(); } catch { return null; } };
let top;
try { top = gitText(['rev-parse', '--show-toplevel']).trim(); } catch { stop(`${repo} is not a git repository`); }
const treeRev = opt('--tree');
const READ_CAP = 64 << 20; // a blob larger than this is checked by its size and name only

// ---- what git holds: the blobs by their ids, read in groups
const blobId = (b) => createHash('sha1').update(`blob ${b.length}\0`).update(b).digest('hex');
function readBlobs(ids, each) { // ids: [{ id, size }]; each(id, bytes) as they come, at most about 256 MB at a time
  for (let i = 0; i < ids.length;) {
    const group = [];
    for (let size = 0; i < ids.length && (group.length === 0 || size < 256 << 20); i++) { group.push(ids[i].id); size += ids[i].size; }
    const raw = git(['cat-file', '--batch'], group.join('\n') + '\n');
    for (let at = 0; at < raw.length;) {
      const nl = raw.indexOf(10, at); const head = raw.toString('latin1', at, nl).split(' ');
      if (head[1] === 'missing') { at = nl + 1; continue; }
      const size = Number(head[2]); each(head[0], raw.subarray(nl + 1, nl + 1 + size)); at = nl + 1 + size + 1;
    }
  }
}
function sizesOf(ids) { // [{id, type, size, rest}] from git cat-file --batch-check
  if (!ids.length) return [];
  return gitText(['cat-file', '--batch-check=%(objectname) %(objecttype) %(objectsize) %(rest)'], ids.join('\n') + '\n')
    .split('\n').filter(Boolean).map((l) => { const [id, type, size, ...rest] = l.split(' '); return { id, type, size: Number(size), rest: rest.join(' ') }; });
}

// ---- the list (guard.toml), from the checkout or from --tree's commit
const RULES = ['binary', 'size', 'built', 'ignored', 'home', 'email'];
const KINDS = {
  pe: 'a Windows program or DLL (PE)', mz: 'a DOS program (MZ)', elf: 'an ELF program or library', macho: 'a Mach-O program or library',
  class: 'a Java class', wasm: 'a WebAssembly module', dxbc: 'a Direct3D shader (DXBC)', bink: 'a Bink video', fsb: 'an FMOD sound bank',
  unreal: 'an Unreal package', inno: "Inno Setup's data (a slice, or setup data)", cab: 'a cabinet (.cab)',
  ole: 'an OLE compound file (an MSI installer, an old Office file)', zip: 'a zip archive (also .jar, .apk, .nupkg)', gzip: 'gzip data',
  xz: 'xz data', zstd: 'zstd data', bzip2: 'bzip2 data', '7z': 'a 7-Zip archive', rar: 'a RAR archive', tar: 'a tar archive',
  ar: 'an ar archive (a static library, a .deb)', iso: 'a disc image', lz4: 'lz4 data', xar: 'a xar archive (a macOS .pkg)',
  sqlite: 'an SQLite database', pdf: 'a PDF', png: 'a PNG picture', jpeg: 'a JPEG picture', gif: 'a GIF picture', webp: 'a WebP picture',
  bmp: 'a BMP picture', tiff: 'a TIFF picture', psd: 'a Photoshop file', dds: 'a DDS texture', ktx: 'a KTX texture', ico: 'an icon',
  wav: 'a WAV sound', avi: 'an AVI video', riff: 'a RIFF file', ogg: 'an Ogg stream', flac: 'a FLAC sound', mp3: 'an MP3 sound',
  midi: 'a MIDI file', aiff: 'an AIFF sound', mp4: 'an MP4 or QuickTime video', mkv: 'a Matroska or WebM video',
  ttf: 'a TrueType font', otf: 'an OpenType font', woff: 'a WOFF font', woff2: 'a WOFF2 font',
  binary: 'a file with zero bytes in it (binary data, or text in UTF-16)',
};
const problems = []; // { rule, where, what, path?, commit? }
let list;
{
  let text = null; const file = 'guard.toml';
  if (treeRev) { try { text = gitText(['show', `${treeRev}:${file}`]); } catch { /* none */ } }
  else if (fs.existsSync(path.join(top, file))) text = fs.readFileSync(path.join(top, file), 'utf8');
  if (text === null) stop(`no ${file} in ${treeRev ?? top} (the list of what the repository holds on purpose)`);
  try { list = parseToml(text, file); } catch (e) { stop(e.message); }
  const bad = (m) => problems.push({ rule: 'list', where: file, what: m });
  if (list.schema !== 1) bad('schema must be 1');
  if (!(list.size_limit > 0)) bad('size_limit (bytes) is missing');
  const seen = new Set();
  list.allow = (list.allow ?? []).map((e, n) => {
    const name = `[[allow]] #${n + 1}`;
    for (const k of Object.keys(e)) if (!['rule', 'path', 'name', 'kinds', 'max', 'reason'].includes(k)) bad(`${name}: unknown key ${k}`);
    if (!RULES.includes(e.rule)) bad(`${name}: rule must be one of ${RULES.join(', ')}`);
    if (typeof e.reason !== 'string' || e.reason.trim().length < 8) bad(`${name}: a reason is missing`);
    if (e.rule === 'home' ? typeof e.name !== 'string' || e.path !== undefined : typeof e.path !== 'string' || e.name !== undefined) bad(`${name}: rule "home" takes a name, the others a path`);
    if (e.rule === 'binary' && (!Array.isArray(e.kinds) || !e.kinds.length || e.kinds.some((k) => !KINDS[k]))) bad(`${name}: kinds must name what its bytes are (${Object.keys(KINDS).join(', ')})`);
    if (e.rule !== 'binary' && e.kinds !== undefined) bad(`${name}: kinds is for rule "binary"`);
    if ((e.rule === 'size') !== (e.max !== undefined) || (e.max !== undefined && !(e.max > 0))) bad(`${name}: rule "size" takes max (bytes), the others do not`);
    const key = `${e.rule} ${e.path ?? (e.name ?? '').toLowerCase()}`;
    if (seen.has(key)) bad(`${name}: ${e.rule} ${e.path ?? e.name} is listed twice`);
    seen.add(key);
    return { ...e, n: n + 1, used: false, match: typeof e.path === 'string' ? globRe(e.path) : null };
  });
}
function globRe(g) { // * within a folder, ** across folders, ? one character
  let re = '';
  for (let i = 0; i < g.length; i++) {
    const c = g[i];
    if (c === '*' && g[i + 1] === '*') { i++; if (g[i + 1] === '/') { i++; re += '(?:.*/)?'; } else re += '.*'; }
    else if (c === '*') re += '[^/]*';
    else if (c === '?') re += '[^/]';
    else re += c.replace(/[.+^${}()|[\]\\]/g, '\\$&');
  }
  return new RegExp(`^${re}$`);
}
// an entry of guard.toml that allows this, marked used
function allowed(rule, p, { kinds, size, name } = {}) {
  const e = list.allow.find((e) => e.rule === rule && (rule === 'home' ? String(e.name).toLowerCase() === name.toLowerCase() : !!e.match?.test(p))
    && (!kinds || kinds.every((k) => e.kinds?.includes(k))) && (size === undefined || size <= e.max));
  if (e) e.used = true;
  return !!e;
}

// ---- what a file's bytes are
const str = (b, o, n) => b.toString('latin1', o, o + n);
const u32 = (b, o) => (o >= 0 && o + 4 <= b.length ? b.readUInt32LE(o) : -1);
const u16 = (b, o) => (o >= 0 && o + 2 <= b.length ? b.readUInt16LE(o) : -1);
const HEADS = [
  ['\x7fELF', 'elf'], ['\xfe\xed\xfa\xce', 'macho'], ['\xfe\xed\xfa\xcf', 'macho'], ['\xce\xfa\xed\xfe', 'macho'], ['\xcf\xfa\xed\xfe', 'macho'],
  ['\0asm', 'wasm'], ['DXBC', 'dxbc'], ['\xc1\x83\x2a\x9e', 'unreal'], ['idska32', 'inno'], ['idska16', 'inno'], ['Inno Setup Setup Data (', 'inno'],
  ['MSCF\0\0\0\0', 'cab'], ['ISc(', 'cab'], ['\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1', 'ole'], ['PK\x03\x04', 'zip'], ['PK\x05\x06', 'zip'],
  ['PK\x07\x08', 'zip'], ['\x1f\x8b\x08', 'gzip'], ['\xfd7zXZ\0', 'xz'], ['\x28\xb5\x2f\xfd', 'zstd'], ['7z\xbc\xaf\x27\x1c', '7z'],
  ['Rar!\x1a\x07', 'rar'], ['!<arch>\n', 'ar'], ['\x04\x22\x4d\x18', 'lz4'], ['xar!', 'xar'], ['SQLite format 3\0', 'sqlite'], ['%PDF-', 'pdf'],
  ['\x89PNG\r\n\x1a\n', 'png'], ['\xff\xd8\xff', 'jpeg'], ['GIF87a', 'gif'], ['GIF89a', 'gif'], ['II*\0', 'tiff'], ['MM\0*', 'tiff'],
  ['8BPS', 'psd'], ['DDS ', 'dds'], ['\xabKTX', 'ktx'], ['OggS', 'ogg'], ['fLaC', 'flac'], ['ID3', 'mp3'], ['MThd', 'midi'],
  ['\x1a\x45\xdf\xa3', 'mkv'], ['\0\x01\0\0', 'ttf'], ['true', 'ttf'], ['ttcf', 'ttf'], ['OTTO', 'otf'], ['wOFF', 'woff'], ['wOF2', 'woff2'],
  ['\0\0\x01\0', 'ico'],
];
const WEAK = new Set(['mz', 'mp3', 'bmp', 'ico', 'ttf', 'tiff', 'riff', 'binary']); // not trusted in decoded text
function head(b) {
  if (str(b, 0, 2) === 'MZ') return u32(b, 0x3c) > 0 && str(b, u32(b, 0x3c), 4) === 'PE\0\0' ? 'pe' : 'mz';
  for (const [m, k] of HEADS) if (str(b, 0, m.length) === m) return k;
  const t = str(b, 0, 4);
  if (t === '\xca\xfe\xba\xbe') return b.length > 8 && b.readUInt16BE(6) >= 45 ? 'class' : 'macho';
  if (t === 'RIFF') return { WEBP: 'webp', WAVE: 'wav', 'AVI ': 'avi' }[str(b, 8, 4)] ?? 'riff';
  if (t === 'FORM' && /^AIF[FC]$/.test(str(b, 8, 4))) return 'aiff';
  if (/^BIK[a-z]$|^KB2[a-z]$/.test(t)) return 'bink';
  if (/^FSB[345]$/.test(t)) return 'fsb';
  if (str(b, 4, 4) === 'ftyp') return 'mp4';
  if (str(b, 257, 5) === 'ustar') return 'tar';
  if (str(b, 0x8001, 5) === 'CD001') return 'iso';
  if (str(b, 0, 2) === 'BM' && u32(b, 6) === 0) return 'bmp';
  if (/^\xff[\xf2\xf3\xfa\xfb]$/.test(str(b, 0, 2))) return 'mp3';
  return null;
}
// the app kinds inside a file, each told by more than its magic: [kind, offset]
const INSIDE = [
  ['MZ', 'pe', (b, i) => { const e = u32(b, i + 0x3c); return e >= 0x40 && e < 0x1000 && str(b, i + e, 4) === 'PE\0\0'; }],
  ['DXBC', 'dxbc', (b, i) => u32(b, i + 20) === 1 && u32(b, i + 24) >= 32 && i + u32(b, i + 24) <= b.length && u32(b, i + 28) >= 1 && u32(b, i + 28) <= 64],
  ['FSB', 'fsb', (b, i) => (b[i + 3] === 0x34 ? u32(b, i + 16) === 0x40000 : b[i + 3] === 0x33 ? (u32(b, i + 16) & ~1) === 0x30000
    : b[i + 3] === 0x35 && u32(b, i + 4) <= 1 && u32(b, i + 8) >= 1 && u32(b, i + 8) < 1e6)],
  ['\xc1\x83\x2a\x9e', 'unreal', () => true],
  ['idska', 'inno', (b, i) => /^(32|16)\x1a$/.test(str(b, i + 5, 3))],
  ['Inno Setup ', 'inno', (b, i) => /^Inno Setup (Setup Data|Messages) \(/.test(str(b, i, 30))],
  ['MSCF\0\0\0\0', 'cab', (b, i) => b[i + 24] === 3 && b[i + 25] === 1],
  ['\x7fELF', 'elf', (b, i) => (b[i + 4] === 1 || b[i + 4] === 2) && (b[i + 5] === 1 || b[i + 5] === 2) && b[i + 6] === 1],
  ['\0asm\x01\0\0\0', 'wasm', () => true],
  ['BIK', 'bink', (b, i) => /[bdfghik]/.test(String.fromCharCode(b[i + 3])) && bink(b, i)],
  ['KB2', 'bink', (b, i) => /[a-j]/.test(String.fromCharCode(b[i + 3])) && bink(b, i)],
  ['PK\x03\x04', 'zip', (b, i) => u16(b, i + 4) <= 63 && [0, 8, 9, 12, 14, 93, 95, 98, 99].includes(u16(b, i + 8))],
];
const bink = (b, i) => u32(b, i + 4) + 8 <= b.length - i && u32(b, i + 8) >= 1 && u32(b, i + 8) < 1e7
  && u32(b, i + 20) >= 1 && u32(b, i + 20) <= 8192 && u32(b, i + 24) >= 1 && u32(b, i + 24) <= 8192;
function inside(b, from) {
  const found = [];
  for (const [m, kind, ok] of INSIDE) {
    if (found.some(([k]) => k === kind)) continue;
    const needle = Buffer.from(m, 'latin1');
    for (let i = b.indexOf(needle, from); i !== -1; i = b.indexOf(needle, i + 1)) if (ok(b, i)) { found.push([kind, i]); break; }
  }
  return found;
}
// what a file is: a binary one's kinds (by its head, then the app kinds inside it); a text's, the app kinds in its long
// runs of base64 or hex. { kinds, what }
function kindsOf(b, text) {
  const kinds = [], notes = [];
  const add = (k, note) => { if (!kinds.includes(k)) { kinds.push(k); if (note) notes.push(note); } };
  if (!text) {
    const h = head(b);
    if (h) add(h);
    for (const [k, at] of inside(b, 1)) add(k, `${KINDS[k]} at byte ${at.toLocaleString('en')}`);
    if (!kinds.length) add('binary');
    return { kinds, what: `${h ? KINDS[h] : notes.length ? 'binary data' : KINDS.binary}${notes.length ? `; inside it, ${notes.join(', ')}` : ''}` };
  }
  for (const [re, enc] of [[/[A-Za-z0-9+/]{344,}={0,2}/g, 'base64'], [/(?:[0-9a-fA-F]{2}){256,}/g, 'hex']]) {
    for (const m of text.matchAll(re)) {
      const d = Buffer.from(m[0], enc); const h = head(d);
      for (const [k] of [...(h && !WEAK.has(h) ? [[h, 0]] : []), ...inside(d, 0)]) add(k, `${KINDS[k]} as ${enc} at line ${lineOf(text, m.index)}`);
    }
  }
  return { kinds, what: notes.join(', ') };
}
const lineOf = (text, at) => { let n = 1; for (let i = text.indexOf('\n'); i !== -1 && i < at; i = text.indexOf('\n', i + 1)) n++; return n; };

// ---- lifted output and build products
const LIFTED = [
  [/^#define LIFTED_CODE 1\r?$/m, "the lifter's C (#define LIFTED_CODE)"],
  [/^\/\/ lifted from .* by crates\/lifter\//m, "the lifter's C of a cartridge"],
  [/^extern struct rv_regs R;\r?$/m, "the lifter's C of a RISC-V program"],
  [/^extern u64 a_ck\[1024\]; extern a_fn a_cf\[1024\];\r?$/m, "the lifter's C of an AArch64 program"],
  [/^const u64 import_slots\[\]=\{/m, "the lifter's table of imports"],
  [/^\/\/ generated by tools\/dxbc-wgsl\/dxbc2wgsl\.mjs\r?$/m, 'a shader translated by dxbc2wgsl'],
];
const BUILT_NAMES = [
  [/(^|\/)(out|target|node_modules|__pycache__|\.cache|\.pnpm-store)\//, 'in a folder of build output or a cache'],
  [/(^|\/)app(_\d+)?\.c$|(^|\/)app_decls\.h$|(^|\/)app\.env$/, "the lifter's output, by its name"],
  [/\.(wasm|o|obj|a|lib|so|dylib|dll|exe|pdb|ilk|exp|pyc|class|pch|gch)$/i, 'a build product, by its name'],
  [/(^|\/)(\.DS_Store|Thumbs\.db|desktop\.ini)$/, 'a file the system leaves'],
];

// ---- private text
const AUTHORSHIP = /copyright|spdx-filecopyrighttext|\(c\)|\u00a9|\bauthors?\b|authored-by|signed-off-by|reviewed-by|acked-by|reported-by|tested-by|suggested-by|helped-by|^[+ -]?from:|maintainers?\b|contributors?\b/i;
const HOME_RES = [
  /(?:^|(?<=[^A-Za-z0-9._~-])|(?<=\/mnt\/[a-z]))\/(?:Users|home)\/([A-Za-z0-9._-]*[A-Za-z0-9_-])/g,
  /(?<![A-Za-z0-9])[A-Za-z]:(?:\\+|\/)(?:Users|Documents and Settings)(?:\\+|\/)([A-Za-z0-9._-]*[A-Za-z0-9_-])/gi,
];
const SYSTEM_HOMES = new Set(['shared', 'public', 'default', 'all']);
const EMAIL_RE = /(?<![A-Za-z0-9._%+-])([A-Za-z0-9][A-Za-z0-9._%+-]*)@((?:[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?\.)+([A-Za-z]{2,24}))(?![A-Za-z0-9-])/g;
const FILE_TLD = /^(png|jpe?g|gif|svg|webp|avif|ico|m?js|cjs|tsx?|jsx|json|css|html?|md|txt|so|dll|exe|h|hpp|c|cc|cpp|rs|py|sh|toml|ya?ml|wasm|lock|map|zip|gz|tar|xml|wav|mp3|mp4|ogg|ttf|otf|woff2?)$/i;
function emailOk(local, domain, tld) {
  if (!/[A-Za-z]/.test(domain.split('.')[0]) || FILE_TLD.test(tld)) return true; // a version (pkg@1.2.so) or a file (icon@2x.png)
  if (/^(no-?reply|do-?not-?reply|git)$/i.test(local)) return true;
  return /(^|\.)(example\.(com|org|net)|noreply\.github\.com)$/i.test(domain) || /\.(example|invalid|test|localhost)$/i.test(domain);
}
const mask = (s) => s.replace(/[A-Za-z0-9]{2,}/g, (w) => w[0] + '*'.repeat(w.length - 1));
const privateRes = [];
{
  const add = (p, label) => { try { privateRes.push({ re: new RegExp(p, 'gi'), label }); } catch (e) { stop(`${label}: ${e.message}`); } };
  opts('--private').forEach((p, i) => add(p, `--private #${i + 1}`));
  if (argv.includes('--personal')) {
    (tryGit(['config', '--get-all', 'pisco.private']) ?? '').split('\n').filter(Boolean).forEach((p, i) => add(p, `pisco.private #${i + 1}`));
    const common = tryGit(['rev-parse', '--git-common-dir']);
    const file = common && path.resolve(top, common, 'pisco-private');
    if (file && fs.existsSync(file)) {
      fs.readFileSync(file, 'utf8').split('\n').forEach((l, i) => { l = l.trim(); if (l && !l.startsWith('#')) add(l, `pisco-private line ${i + 1}`); });
    }
  }
}
// home folders, addresses and private patterns in a text: [{ line, rule, what, name? }]
function privateText(text, { binary = false } = {}) {
  const found = [];
  const lineAt = (i) => { const s = text.lastIndexOf('\n', i - 1) + 1; let e = text.indexOf('\n', i); if (e < 0) e = text.length; return text.slice(s, e); };
  for (const re of HOME_RES) for (const m of text.matchAll(re)) {
    if (SYSTEM_HOMES.has(m[1].toLowerCase())) continue;
    const shown = m[0].slice(0, m[0].length - m[1].length) + mask(m[1]);
    found.push({ at: m.index, rule: 'home', name: m[1], what: `a home folder, ${shown}` });
  }
  if (!binary) for (const m of text.matchAll(EMAIL_RE)) {
    if (emailOk(m[1], m[2], m[3]) || AUTHORSHIP.test(lineAt(m.index))) continue;
    found.push({ at: m.index, rule: 'email', what: `an e-mail address, ${mask(m[1])}@${mask(m[2])}` });
  }
  for (const { re, label } of privateRes) for (const m of text.matchAll(re)) {
    if (!m[0] || AUTHORSHIP.test(lineAt(m.index))) continue;
    found.push({ at: m.index, rule: 'private', what: `a pattern of your own (${label}), ${mask(m[0])}` });
  }
  const seen = new Set();
  return found.sort((a, b) => a.at - b.at).filter((f) => { const k = `${f.at} ${f.rule}`; if (seen.has(k)) return false; seen.add(k); return true; })
    .map((f) => ({ ...f, line: binary ? null : lineOf(text, f.at) }));
}

// ---- one file: its findings. b: its bytes (null when larger than READ_CAP: its size and name only)
function checkFile(p, b, size) {
  const add = (rule, what, line, extra = {}) => problems.push({ rule, path: p, where: line ? `${p}:${line}` : p, what, ...extra });
  if (size > list.size_limit && !allowed('size', p, { size })) add('size', `${size.toLocaleString('en')} bytes, over the limit of ${list.size_limit.toLocaleString('en')}`);
  for (const [re, what] of BUILT_NAMES) if (re.test(p) && !allowed('built', p)) { add('built', what); break; }
  for (const { re, label } of privateRes) { re.lastIndex = 0; if (re.test(p)) add('private', `its name matches a pattern of your own (${label})`); }
  if (!b) return;
  const binary = b.includes(0);
  const text = b.toString('latin1');
  const { kinds, what } = kindsOf(b, binary ? null : text);
  if (kinds.length && !allowed('binary', p, { kinds })) add('binary', what, null, { kinds });
  if (!binary) for (const [re, what] of LIFTED) if (re.test(text) && !allowed('built', p)) { add('built', what); break; }
  for (const f of privateText(text, { binary })) {
    if (f.rule === 'home' && allowed('home', p, { name: f.name })) continue;
    if (f.rule === 'email' && allowed('email', p)) continue;
    add(f.rule, f.what, f.line);
  }
}

// ---- the tree: the checkout's tracked files, or --tree's commit
const t0 = Date.now();
const tree = []; // { path, mode, id }
if (treeRev) {
  for (const rec of git(['ls-tree', '-r', '-z', '--full-tree', treeRev]).toString('utf8').split('\0').filter(Boolean)) {
    const tab = rec.indexOf('\t'); const [mode, type, id] = rec.slice(0, tab).split(' ');
    if (type === 'blob') tree.push({ path: rec.slice(tab + 1), mode, id });
  }
} else {
  const seen = new Set();
  for (const rec of git(['ls-files', '-s', '-z']).toString('utf8').split('\0').filter(Boolean)) {
    const tab = rec.indexOf('\t'); const [mode, id] = rec.slice(0, tab).split(' '); const p = rec.slice(tab + 1);
    if (mode !== '160000' && !seen.has(p)) { seen.add(p); tree.push({ path: p, mode, id }); }
  }
}
const treeIds = new Set();
let treeBytes = 0;
{
  const fromGit = [];
  const contents = new Map();
  for (const f of tree) {
    const disk = path.join(top, f.path);
    if (!treeRev) {
      try {
        const st = fs.lstatSync(disk);
        if (f.mode === '120000' && st.isSymbolicLink()) { contents.set(f.path, Buffer.from(fs.readlinkSync(disk))); continue; }
        if (st.isFile()) { contents.set(f.path, fs.readFileSync(disk)); continue; }
      } catch { /* not in the checkout: read what git has */ }
    }
    fromGit.push(f);
  }
  const sizes = new Map(sizesOf([...new Set(fromGit.map((f) => f.id))]).map((s) => [s.id, s.size]));
  const blobs = new Map();
  readBlobs([...sizes].filter(([, s]) => s <= READ_CAP).map(([id, size]) => ({ id, size })), (id, b) => blobs.set(id, b));
  for (const f of tree) {
    const b = contents.get(f.path) ?? blobs.get(f.id) ?? null;
    const size = b ? b.length : sizes.get(f.id) ?? 0;
    treeBytes += size;
    treeIds.add(contents.has(f.path) ? blobId(b) : f.id);
    checkFile(f.path, b, size);
  }
}

// ---- the commits since the base: the blobs they added, their messages
const headRev = treeRev ?? 'HEAD';
let base = opt('--base') ?? (process.env.GUARD_BASE || null), baseSaid = base;
const history = argv.includes('--history');
if (base && !history) {
  base = tryGit(['rev-parse', '--verify', '--quiet', `${base}^{commit}`]);
  if (!base) stop(`the base ${baseSaid} is not in this clone (a shallow clone? actions/checkout needs fetch-depth: 0)`);
} else if (!history) {
  const main = tryGit(['rev-parse', '--verify', '--quiet', 'origin/main^{commit}']);
  base = main && tryGit(['merge-base', headRev, main]);
  baseSaid = base ? 'where HEAD left origin/main' : null;
}
const range = history ? [headRev] : base ? [`${base}..${headRev}`] : null;
let commits = [], added = [];
if (range) {
  commits = gitText(['rev-list', ...range]).split('\n').filter(Boolean);
  const objs = gitText(['rev-list', '--objects', ...range]).split('\n').filter((l) => l.includes(' '));
  const info = sizesOf(objs.map((l) => l.slice(0, l.indexOf(' ')))).filter((o) => o.type === 'blob');
  const pathOf = new Map(objs.map((l) => [l.slice(0, l.indexOf(' ')), l.slice(l.indexOf(' ') + 1)]));
  added = info.filter((o) => !treeIds.has(o.id)).map((o) => ({ id: o.id, size: o.size, path: pathOf.get(o.id) }));
  const check = (o, b) => {
    const before = problems.length;
    checkFile(o.path, b, o.size);
    if (problems.length === before) return;
    // the commit that added it, looked for only when there is something to say
    const c = tryGit(['log', '--reverse', '--format=%H', `--find-object=${o.id}`, ...range])?.split('\n')[0]?.slice(0, 10) || '?';
    for (const pr of problems.slice(before)) { pr.where = `${pr.where} (commit ${c}; not in the tree)`; pr.commit = true; }
  };
  const byId = new Map(added.map((o) => [o.id, o]));
  for (const o of added) if (o.size > READ_CAP) check(o, null);
  readBlobs(added.filter((o) => o.size <= READ_CAP), (id, b) => check(byId.get(id), b));
  const log = gitText(['log', '-z', '--format=%H%n%B', ...range]);
  for (const rec of log.split('\0').filter(Boolean)) {
    const nl = rec.indexOf('\n'); const id = rec.slice(0, nl); const msg = rec.slice(nl + 1);
    for (const f of privateText(msg)) {
      if (f.rule === 'home' && allowed('home', '', { name: f.name })) continue;
      problems.push({ rule: f.rule, where: `commit ${id.slice(0, 10)}'s message, line ${f.line}`, what: f.what, commit: true, message: true });
    }
  }
}

// ---- force-added ignored files (the repository's .gitignore files only: not .git/info/exclude, not a global one)
{
  const idx = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-guard-')), 'index');
  try {
    const info = [...tree.map((f) => `${f.mode === '120000' ? '120000' : '100644'} ${f.id}\t${f.path}`), ...added.map((o) => `100644 ${o.id}\t${o.path}`)];
    const env = { ...process.env, GIT_INDEX_FILE: idx };
    const run = (args, input) => { const r = spawnSync('git', ['-C', top, ...args], { input, env, maxBuffer: 1 << 30 }); if (r.status !== 0) throw new Error(`git ${args[0]}: ${r.stderr}`); return r.stdout.toString('utf8'); };
    run(['update-index', '--add', '--replace', '--index-info'], info.join('\n') + '\n');
    const inTree = new Set(tree.map((f) => f.path));
    for (const p of run(['ls-files', '-i', '-c', '-z', '--exclude-per-directory=.gitignore']).split('\0').filter(Boolean)) {
      if (allowed('ignored', p)) continue;
      const c = inTree.has(p) ? null : tryGit(['log', '--reverse', '--format=%H', ...range, '--', p])?.split('\n')[0]?.slice(0, 10);
      problems.push({ rule: 'ignored', path: p, where: inTree.has(p) ? p : `${p} (commit ${c || '?'}; not in the tree)`, what: 'ignored by .gitignore, added with git add -f', commit: !inTree.has(p) });
    }
  } finally { fs.rmSync(path.dirname(idx), { recursive: true, force: true }); }
}

// ---- entries of the list that nothing used
if (!history) for (const e of list.allow) if (!e.used) {
  problems.push({ rule: 'list', where: 'guard.toml', what: `[[allow]] #${e.n} (rule "${e.rule}", ${e.path ? `path "${e.path}"` : `name "${e.name}"`}) matches nothing now: remove it` });
}

// ---- what was found, by rule, then how to fix it or allow it
const FIX = {
  binary: 'nothing of an app goes in (docs/plan.md, rule 4): remove it; a recipe names an app\'s file by its sha256. If the repository must hold it (a font, a picture of our own), list it in guard.toml: [[allow]] rule = "binary", path, kinds, reason',
  size: 'leave it out (a release asset, or a file a build fetches by URL and sha256), or list it in guard.toml: [[allow]] rule = "size", path, max (bytes), reason',
  built: 'a build makes it again; it is never committed (out/ is ignored). A fixture of our own that must be there: [[allow]] rule = "built", path, reason in guard.toml',
  ignored: '.gitignore ignores it: git rm --cached it. If it must be tracked, change .gitignore, or [[allow]] rule = "ignored", path, reason in guard.toml',
  home: 'a home folder names a person: write <home>, ~ or $HOME, or a placeholder (/Users/<you>). An example that names no one: [[allow]] rule = "home", name, reason in guard.toml',
  email: 'an address outside a copyright or authorship line: remove it, or write a reserved one (you@example.org). If it must stay: [[allow]] rule = "email", path, reason in guard.toml',
  private: 'it matches a pattern of your own (pisco.private): remove it. Nothing lists these; they are yours',
  list: 'guard.toml: each entry once, with its rule, its path (or name) and its reason, and each one still needed',
};
const order = ['list', 'binary', 'size', 'built', 'ignored', 'home', 'email', 'private'];
for (const rule of order) {
  const mine = problems.filter((p) => p.rule === rule).sort((a, b) => (a.where < b.where ? -1 : a.where > b.where ? 1 : 0));
  if (!mine.length) continue;
  console.log(`${rule}: ${FIX[rule]}`);
  for (const p of mine) console.log(`  ${p.where}: ${p.what}`);
}
if (problems.some((p) => p.commit)) {
  const where = history ? `the history of ${headRev}` : `${base.slice(0, 10)}..${headRev}`;
  console.log(`in the commits of ${where}: a later commit that removes or rewrites it leaves it in the history a merge keeps. Rewrite the branch (git rebase -i ${history ? '<base>' : base.slice(0, 10)}: edit or drop the commit, reword its message) and push it again`);
}
const mb = (n) => `${(n / 1e6).toFixed(1)} MB`;
const plural = (n, w) => `${n.toLocaleString('en')} ${w}${n === 1 ? '' : 's'}`;
const since = history ? 'in all of the history' : base ? `since ${base.slice(0, 10)} (${baseSaid && baseSaid !== base ? `${baseSaid}, ` : ''}${plural(added.length, 'blob')} they added that the tree has not)` : '';
const said = range ? ` and ${plural(commits.length, 'commit')} ${since}` : ' (no commits: no base, GUARD_BASE or origin/main)';
const mine = privateRes.length ? `, with ${plural(privateRes.length, 'pattern')} of your own` : '';
console.log(`guard: ${plural(tree.length, 'file')} (${mb(treeBytes)})${said}${mine}, guard.toml's ${plural(list.allow.length, 'entry').replace('entrys', 'entries')}: ${problems.length ? `${problems.length} refused` : 'nothing refused'} (${((Date.now() - t0) / 1000).toFixed(1)} s)`);
leave(problems.length ? 1 : 0);
