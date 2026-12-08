// SPDX-License-Identifier: GPL-2.0-or-later
// tools/parts.mjs: parts.toml read (the parts of the official images: each part's licence and where its exact source
// is; docs/spec/catalogue.md#parts). A library for tools/catalogue.mjs and tests/catalogue.mjs, and a command for
// tools/publish.sh:
//   node tools/parts.mjs check <app>             the app is in parts.toml, and each of its parts has a licence and
//                                                a source (exit 1, saying what is missing, if not)
//   node tools/parts.mjs annotate <image> <app>  the image's manifest given the OCI annotations of its sources and
//                                                licences (docs/spec/image.md#annotations); index.json then names the
//                                                new manifest, and the old one is removed. Environment: PISCO_REVISION
//                                                (the commit; default: GITHUB_SHA, or git's HEAD), PISCO_VERSION
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto'; import { execFileSync } from 'node:child_process';
import { parseToml } from './toml.mjs';
export const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');

// the parts and the apps, read once
export function readParts(file = path.join(root, 'parts.toml')) {
  const t = parseToml(fs.readFileSync(file, 'utf8'), path.relative(root, file));
  if (t.schema !== 1) throw new Error(`${file}: schema 1 expected`);
  return { parts: t.parts ?? {}, apps: t.apps ?? {} };
}
// packaging/registry.toml: the official source (the repository), and the catalogue's address
export function registry() { return parseToml(fs.readFileSync(path.join(root, 'packaging/registry.toml'), 'utf8'), 'packaging/registry.toml'); }
const repoUrl = () => registry().source.replace(/\.git$/, '');

// An SPDX licence expression (SPDX 2.3, annex D): ids, LicenseRef-, WITH an exception, AND, OR, parentheses
export function spdxOk(expr) {
  const toks = String(expr).match(/\(|\)|[^\s()]+/g) ?? []; let i = 0;
  const id = (t) => t && !/^(AND|OR|WITH)$/.test(t) && /^[A-Za-z0-9.+-]+$/.test(t);
  const prim = () => { if (toks[i] === '(') { i++; if (!or()) return false; return toks[i++] === ')'; } if (!id(toks[i])) return false; i++; if (toks[i] === 'WITH') { i++; if (!id(toks[i])) return false; i++; } return true; };
  const and = () => { if (!prim()) return false; while (toks[i] === 'AND') { i++; if (!prim()) return false; } return true; };
  const or = () => { if (!and()) return false; while (toks[i] === 'OR') { i++; if (!and()) return false; } return true; };
  return toks.length > 0 && or() && i === toks.length;
}
// The licences of several parts as one expression: the terms joined by AND at the top of each, each term once; a
// term with OR in parentheses
const topAnd = (e) => { const out = []; let depth = 0, cur = ''; for (const t of e.match(/\(|\)|[^\s()]+/g) ?? []) {
  if (t === 'AND' && depth === 0) { out.push(cur.trim()); cur = ''; continue; } if (t === '(') depth++; if (t === ')') depth--; cur += (t === ')' || cur.endsWith('(') ? '' : ' ') + t; } out.push(cur.trim()); return out; };
const bare = (t) => { if (!/^\(.*\)$/.test(t)) return t; let depth = 0; for (let i = 0; i < t.length - 1; i++) { if (t[i] === '(') depth++; if (t[i] === ')') depth--; if (depth === 0) return t; } return t.slice(1, -1); };
export function licenceOf(list) {
  const terms = [...new Set(list.flatMap((e) => topAnd(e).map(bare)))];
  return terms.map((t) => (terms.length > 1 && /\sOR\s/.test(t) ? `(${t})` : t)).join(' AND ');
}

// What is missing for a part to be published: a licence, and a source
export function partProblems(id, p) {
  const bad = [];
  for (const k of ['title', 'licence', 'home', 'what']) if (!p[k]) bad.push(`no ${k}`);
  if (p.licence && !spdxOk(p.licence)) bad.push(`licence "${p.licence}" is not an SPDX expression`);
  const kinds = [p.url && 'url', p.git && 'git', p.ours && 'ours'].filter(Boolean);
  if (kinds.length !== 1) bad.push('one of url (with sha256), git (with commit or tag), or ours = true');
  if (p.url && !/^[0-9a-f]{64}$/.test(p.sha256 ?? '')) bad.push('url without its sha256');
  if (p.git && !p.commit && !p.tag && !p.unpinned) bad.push('git without its commit or tag (or why it is unpinned)');
  if (p.ours && !p.path) bad.push('ours without its path');
  if ((p.url || p.commit || p.toolchain) && !p.pinned_in) bad.push('no pinned_in: the file whose build pins it');
  if (p.ours && p.path && !fs.existsSync(path.join(root, p.path))) bad.push(`${p.path} is not in the repository`);
  return bad.map((b) => `parts.toml: [parts.${id}]: ${b}`);
}
export function appProblems(app, { parts, apps } = readParts()) {
  const a = apps[app];
  if (!a) return [`parts.toml: no [apps.${app}]: its parts, their licences and sources are not said, and it is not published`];
  if (!Array.isArray(a.parts) || !a.parts.length) return [`parts.toml: [apps.${app}]: no parts`];
  return a.parts.flatMap((id) => (parts[id] ? partProblems(id, parts[id]) : [`parts.toml: [apps.${app}]: ${id} is not a part`]));
}

// Where a part's exact source is, as the catalogue and the image say it
export function sourceOf(p, version) {
  if (p.ours) return { url: `${repoUrl()}/tree/v${version}/${p.path}`, ours: true };
  if (p.url) return { url: p.url, sha256: p.sha256 };
  return { git: p.git, ...(p.commit ? { commit: p.commit } : {}), ...(p.tag ? { tag: p.tag } : {}), ...(p.unpinned ? { unpinned: p.unpinned } : {}) };
}
// An app's parts and licences for the catalogue (null when parts.toml does not have it)
export function appParts(app, version, all = readParts()) {
  const a = all.apps[app]; if (!a) return null;
  const parts = a.parts.map((id) => { const p = all.parts[id]; return { id, title: p.title, version: p.version ?? null, licence: p.licence, home: p.home, what: p.what, source: sourceOf(p, version) }; });
  return { parts, licences: licenceOf(parts.map((p) => p.licence)) };
}

// The OCI annotations of an app's sources and licences
export function annotations(app, version, revision, all = readParts()) {
  const { parts, licences } = appParts(app, version, all);
  const cat = registry().catalogue.replace(/index\.json$/, '');
  return {
    'org.opencontainers.image.source': repoUrl(),
    'org.opencontainers.image.revision': revision,
    'org.opencontainers.image.version': version,
    'org.opencontainers.image.licenses': licences,
    'org.opencontainers.image.url': `${cat}#${app}`,
    'org.pisco.parts': JSON.stringify(parts.map((p) => ({ title: p.title, version: p.version, licence: p.licence, ...p.source }))),
  };
}
// The manifest given those annotations (beside the ones pisco build wrote); index.json names the new manifest
export function annotate(dir, app, version, revision) {
  const index = JSON.parse(fs.readFileSync(path.join(dir, 'index.json'), 'utf8'));
  const d = index.manifests[0].digest.replace(/^sha256:/, ''), blob = (h) => path.join(dir, 'blobs/sha256', h);
  const manifest = JSON.parse(fs.readFileSync(blob(d), 'utf8'));
  manifest.annotations = { ...manifest.annotations, ...annotations(app, version, revision) };
  const bytes = Buffer.from(JSON.stringify(manifest)), h = crypto.createHash('sha256').update(bytes).digest('hex');
  if (h === d) return `sha256:${h}`;
  fs.writeFileSync(blob(h), bytes);
  index.manifests[0] = { ...index.manifests[0], digest: `sha256:${h}`, size: bytes.length };
  fs.writeFileSync(path.join(dir, 'index.json'), JSON.stringify(index));
  fs.rmSync(blob(d));
  return `sha256:${h}`;
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const [cmd, ...a] = process.argv.slice(2);
  if (cmd === 'check' && a.length === 1) {
    const bad = appProblems(a[0]); for (const b of bad) console.error(b); process.exit(bad.length ? 1 : 0);
  } else if (cmd === 'annotate' && a.length === 2) {
    const bad = appProblems(a[1]); if (bad.length) { for (const b of bad) console.error(b); process.exit(1); }
    const version = process.env.PISCO_VERSION;
    if (!version) { console.error('tools/parts.mjs: PISCO_VERSION is not said'); process.exit(2); }
    const revision = process.env.PISCO_REVISION || process.env.GITHUB_SHA || execFileSync('git', ['-C', root, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
    console.log(annotate(a[0], a[1], version, revision));
  } else { console.error('node tools/parts.mjs check <app> | annotate <image> <app>'); process.exit(2); }
}
