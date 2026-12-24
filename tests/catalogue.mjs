// SPDX-License-Identifier: GPL-2.0-or-later
// tests/catalogue.mjs (tests/run.sh spec runs it): what the official images give out, said and checked.
//   1. parts.toml: every part has a licence (an SPDX expression) and a source; every part pinned by a file is pinned
//      there with the same url and sha256 (or git URL and commit, or toolchain version); every URL a published app's
//      build scripts fetch (the scripts parts.toml names for it, and the ones they run) is one of its parts'; every
//      published app (tools/publish.sh --list) is in parts.toml
//   2. tools/parts.mjs annotate on an image of its own making: the manifest gets the annotations, index.json names it
//   3. the catalogue tools/catalogue.mjs writes (the official recipes; no listed source is fetched) is what
//      docs/spec/catalogue.schema.json says, each app's checked.tests is a step of tests/run.sh (the schema takes any
//      string there), and pisco search (with no checkout) reads it
//   4. a listing (recipes/<app>/listing.toml) is read strictly: a wrong one is refused, saying why
// Environment: PISCO (a built pisco; tools/publish.sh --list builds one otherwise), PISCO_RELEASED (another pisco
// whose search is tried too: a release's, bin/pisco of its kit).
import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import crypto from 'node:crypto'; import { execFileSync } from 'node:child_process';
import { root, readParts, appProblems, partProblems, annotate, spdxOk, licenceOf } from '../tools/parts.mjs';
import { parseToml } from '../tools/toml.mjs'; import { readListing } from '../tools/listing.mjs'; import { download } from '../tools/measure.mjs';
import { leave } from '../web/leave.mjs';
const errors = []; const fail = (m) => errors.push(m);
const all = readParts(); const { parts, apps } = all;

// ---- 1. the parts
for (const [id, p] of Object.entries(parts)) partProblems(id, p).forEach(fail);
const lock = parseToml(fs.readFileSync(path.join(root, 'packaging/toolchain.lock'), 'utf8'), 'packaging/toolchain.lock');

// A shell script's code without its comments, and its variables' plain assignments (NAME=value), for the URLs in it
function script(file) {
  const text = fs.readFileSync(path.join(root, file), 'utf8');
  const code = text.split('\n').map((l) => (/^\s*#/.test(l) ? '' : l.replace(/\s#\s.*$/, ''))).join('\n');
  const vars = {};
  for (const m of code.matchAll(/(?:^|[;\s])([A-Za-z_][A-Za-z0-9_]*)=("[^"]*"|'[^']*'|[^\s;]+)/g)) if (!(m[1] in vars)) vars[m[1]] = m[2].replace(/^["']|["']$/g, '');
  // $X, ${X}, ${X:-default}, ${X%%glob}, ${X%glob} (the globs these scripts use: a literal, then *)
  const expand = (s, depth = 0) => depth > 5 ? s : s.replace(/\$\{([A-Za-z_][A-Za-z0-9_]*)(?:(:-|%%|%)([^}]*))?\}|\$([A-Za-z_][A-Za-z0-9_]*)/g, (all, a, op, arg, b) => {
    const name = a ?? b; let v = vars[name] !== undefined ? expand(vars[name], depth + 1) : undefined;
    if (op === ':-') return v === undefined || v === '' ? expand(arg, depth + 1) : v;
    if (v === undefined) return all;
    if (op === '%%' || op === '%') { const lit = arg.replace(/\*$/, ''); const at = op === '%%' ? v.indexOf(lit) : v.lastIndexOf(lit); return at < 0 ? v : v.slice(0, at); }
    return v;
  });
  const urls = [...code.matchAll(/https?:\/\/[^\s"'<>|]+/g)].map((m) => expand(m[0]).replace(/[),;]+$/, ''));
  const runs = [...code.matchAll(/(tools\/build-[a-z0-9-]+\.sh|fixtures\/[a-z0-9-]+\/build\.sh)/g)].map((m) => m[1]);
  return { text: expand(code), raw: text, urls, runs };
}
// each part pinned by a file says there what parts.toml says
for (const [id, p] of Object.entries(parts)) {
  if (!p.pinned_in) continue;
  const where = `[parts.${id}] (pinned_in ${p.pinned_in})`;
  if (!fs.existsSync(path.join(root, p.pinned_in))) { fail(`parts.toml: ${where}: no such file`); continue; }
  if (p.toolchain) {
    const t = lock[p.toolchain];
    if (!t) { fail(`parts.toml: ${where}: packaging/toolchain.lock has no [${p.toolchain}]`); continue; }
    if (t.version !== p.version) fail(`parts.toml: ${where}: version ${p.version}, and packaging/toolchain.lock's [${p.toolchain}] says ${t.version}`);
    if (p.url && !Object.values(t).some((e) => e && e.url === p.url && e.sha256 === p.sha256)) fail(`parts.toml: ${where}: packaging/toolchain.lock's [${p.toolchain}] does not have ${p.url} with sha256 ${p.sha256}`);
    continue;
  }
  const s = script(p.pinned_in);
  if (p.url && !s.urls.includes(p.url)) fail(`parts.toml: ${where}: ${p.pinned_in} does not fetch ${p.url} (it fetches ${s.urls.join(', ') || 'nothing'})`);
  if (p.sha256 && !s.raw.includes(p.sha256)) fail(`parts.toml: ${where}: ${p.pinned_in} does not check sha256 ${p.sha256}`);
  if (p.git && !s.urls.includes(p.git)) fail(`parts.toml: ${where}: ${p.pinned_in} does not fetch ${p.git}`);
  if (p.commit && !s.raw.includes(p.commit)) fail(`parts.toml: ${where}: ${p.pinned_in} does not pin commit ${p.commit}`);
}
// every URL an app's scripts fetch is one of its parts'
let scanned = 0;
for (const [app, a] of Object.entries(apps)) {
  appProblems(app, all).forEach((e) => { if (!errors.includes(e)) fail(e); });
  for (const id of a.not_in_image ?? []) if (!parts[id]) fail(`parts.toml: [apps.${app}]: not_in_image: ${id} is not a part`);
  const mine = new Set([...(a.parts ?? []), ...(a.not_in_image ?? [])].flatMap((id) => [parts[id]?.url, parts[id]?.git, ...(parts[id]?.mirrors ?? [])]).filter(Boolean));
  const seen = new Set(), todo = [...(a.scripts ?? [])];
  while (todo.length) {
    const f = todo.shift(); if (seen.has(f)) continue; seen.add(f);
    if (!fs.existsSync(path.join(root, f))) { fail(`parts.toml: [apps.${app}]: ${f}: no such script`); continue; }
    const s = script(f); scanned++;
    for (const u of s.urls) if (!mine.has(u)) fail(`${f} fetches ${u}, which is not a part of ${app} in parts.toml (a part's url or git: say its licence and source there)`);
    todo.push(...s.runs);
  }
}
// every published app is in parts.toml, and every recipe parts.toml names is one
const published = execFileSync(path.join(root, 'tools/publish.sh'), ['--list'], { encoding: 'utf8', env: { ...process.env } }).split('\n').filter(Boolean);
for (const app of published) if (!apps[app]) fail(`tools/publish.sh publishes ${app}, and parts.toml has no [apps.${app}]`);
for (const app of Object.keys(apps)) if (!fs.existsSync(path.join(root, 'recipes', app, 'recipe.toml'))) fail(`parts.toml: [apps.${app}]: no such recipe`);

// the licence expressions, both ways
for (const [e, ok] of [['MIT', true], ['GPL-2.0-only WITH Linux-syscall-note', true], ['GPL-1.0-or-later OR Artistic-1.0-Perl', true], ['(MIT OR Unlicense) AND CC0-1.0', true], ['MIT AND', false], ['GPL (v2)', false], ['', false]])
  if (spdxOk(e) !== ok) fail(`spdxOk(${JSON.stringify(e)}) is ${!ok}`);
if (licenceOf(['MIT', 'GPL-1.0-or-later OR Artistic-1.0-Perl', 'MIT']) !== 'MIT AND (GPL-1.0-or-later OR Artistic-1.0-Perl)') fail('licenceOf: not each licence once, an OR in parentheses');

let measuredImage;
// ---- 2. annotate: a small image layout made here
{
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-annotate-'));
  const put = (o) => { const b = Buffer.from(JSON.stringify(o)); const h = crypto.createHash('sha256').update(b).digest('hex'); fs.mkdirSync(path.join(dir, 'blobs/sha256'), { recursive: true }); fs.writeFileSync(path.join(dir, 'blobs/sha256', h), b); return { digest: `sha256:${h}`, size: b.length }; };
  const config = put({ schema: 1, name: 'cowsay', abi: 'pisco.host/0', os: 'linux', run: { exe: '/usr/bin/cowsay', args: [] } });
  // two layers: the second removes a file of the first (a whiteout); two files have the same bytes
  // (the files by name, in this order: GNU's --sort=name would change nothing, and a Mac's tar does not know it)
  const layer = (files) => { const d = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-layer-')); for (const [f, t] of Object.entries(files)) { fs.mkdirSync(path.dirname(path.join(d, f)), { recursive: true }); fs.writeFileSync(path.join(d, f), t); }
    const b = execFileSync('tar', ['--format=ustar', '-cf', '-', '-C', d, ...Object.keys(files)]); fs.rmSync(d, { recursive: true }); const h = crypto.createHash('sha256').update(b).digest('hex'); fs.writeFileSync(path.join(dir, 'blobs/sha256', h), b); return { mediaType: 'application/vnd.pisco.layer.v1.tar', digest: `sha256:${h}`, size: b.length }; };
  const module = Buffer.from('wasm'.repeat(100)), mh = crypto.createHash('sha256').update(module).digest('hex'); fs.writeFileSync(path.join(dir, 'blobs/sha256', mh), module);
  const layers = [layer({ 'usr/bin/cowsay': 'moo '.repeat(1000), 'usr/share/a.cow': 'same', 'usr/share/b.cow': 'same', 'gone/x': 'x' }), layer({ '.wh.gone': '' }),
    { mediaType: 'application/vnd.pisco.module.v1.wasm', digest: `sha256:${mh}`, size: module.length }];
  const m = put({ schemaVersion: 2, artifactType: 'application/vnd.pisco.app.v1', config: { mediaType: 'application/vnd.pisco.app.config.v1+json', ...config }, layers, annotations: { 'org.opencontainers.image.title': 'cowsay', 'org.pisco.base': 'base/linux-x64:1' } });
  fs.writeFileSync(path.join(dir, 'index.json'), JSON.stringify({ schemaVersion: 2, manifests: [{ mediaType: 'application/vnd.oci.image.manifest.v1+json', ...m }] }));
  const d = annotate(dir, 'cowsay', '0.0.0', 'abc123');
  const index = JSON.parse(fs.readFileSync(path.join(dir, 'index.json'), 'utf8'));
  const bytes = fs.readFileSync(path.join(dir, 'blobs/sha256', d.slice(7)));
  const got = JSON.parse(bytes).annotations;
  if (index.manifests[0].digest !== d || index.manifests[0].size !== bytes.length) fail('annotate: index.json does not name the new manifest');
  if (crypto.createHash('sha256').update(bytes).digest('hex') !== d.slice(7)) fail('annotate: the manifest is not under its digest');
  if (fs.existsSync(path.join(dir, 'blobs/sha256', m.digest.slice(7)))) fail('annotate: the old manifest is left');
  if (got['org.opencontainers.image.title'] !== 'cowsay') fail('annotate: pisco build\'s annotations are lost');
  if (!/GPL-3\.0-only/.test(got['org.opencontainers.image.licenses'] ?? '') || !spdxOk(got['org.opencontainers.image.licenses'])) fail(`annotate: org.opencontainers.image.licenses is ${got['org.opencontainers.image.licenses']}`);
  if (!JSON.parse(got['org.pisco.parts']).some((p) => p.title === 'Perl' && p.sha256 === parts.perl.sha256)) fail('annotate: org.pisco.parts does not have perl\'s source');
  if (annotate(dir, 'cowsay', '0.0.0', 'abc123') !== d) fail('annotate: not the same manifest when run again');
  // what a page fetches of it: cowsay and one of the two same files; the removed one not
  const dl = await download(dir);
  if (dl.files !== 2 || dl.file_bytes !== 4004 || dl.module_bytes !== 400 || !(dl.gzip < dl.bytes)) fail(`measure download: ${JSON.stringify(dl)}: 2 files of 4004 bytes, a module of 400, smaller compressed expected`);
  measuredImage = dir;
}

// ---- 3. the catalogue against its schema (the part of JSON Schema it uses: type, const, enum, pattern, minimum,
// properties, required, additionalProperties, items, $ref to $defs)
export function validate(schema, v, where = '$', defs = schema.$defs, out = []) {
  if (schema.$ref) return validate(defs[schema.$ref.replace('#/$defs/', '')], v, where, defs, out);
  const type = Array.isArray(v) ? 'array' : v === null ? 'null' : Number.isInteger(v) ? 'integer' : typeof v;
  const types = [schema.type ?? []].flat();
  if (types.length && !types.includes(type) && !(type === 'integer' && types.includes('number'))) return out.push(`${where}: ${type}, and ${types.join(' or ')} is expected`), out;
  if ('const' in schema && v !== schema.const) out.push(`${where}: ${JSON.stringify(v)}, and ${JSON.stringify(schema.const)} is expected`);
  if (schema.enum && !schema.enum.includes(v)) out.push(`${where}: ${JSON.stringify(v)} is not one of ${schema.enum.join(', ')}`);
  if (schema.pattern && typeof v === 'string' && !new RegExp(schema.pattern).test(v)) out.push(`${where}: ${JSON.stringify(v)} does not match ${schema.pattern}`);
  if (schema.minimum !== undefined && typeof v === 'number' && v < schema.minimum) out.push(`${where}: ${v} < ${schema.minimum}`);
  if (type === 'array' && schema.items) v.forEach((x, i) => validate(schema.items, x, `${where}[${i}]`, defs, out));
  if (type === 'object') {
    for (const k of schema.required ?? []) if (!(k in v)) out.push(`${where}: no ${k}`);
    for (const [k, x] of Object.entries(v)) {
      if (schema.properties?.[k]) validate(schema.properties[k], x, `${where}.${k}`, defs, out);
      else if (schema.additionalProperties === false) out.push(`${where}: ${k} is not in the schema`);
      else if (typeof schema.additionalProperties === 'object') validate(schema.additionalProperties, x, `${where}.${k}`, defs, out);
    }
  }
  return out;
}
let catalogueApps = 0;
{
  const schema = JSON.parse(fs.readFileSync(path.join(root, 'docs/spec/catalogue.schema.json'), 'utf8'));
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-catalogue-test-'));
  fs.writeFileSync(path.join(tmp, 'sources.toml'), '[sources]\n');
  const pisco = path.resolve(root, process.env.PISCO || 'target/release/pisco');
  try {
    // a measurement of cowsay, as tools/publish.sh records it
    const version = execFileSync(pisco, ['--version'], { encoding: 'utf8' }).match(/^pisco (\S+)/m)[1];
    fs.writeFileSync(path.join(tmp, 'times.json'), JSON.stringify({ how: 'a test', first_seconds: 1.5, end_seconds: 2 }));
    fs.writeFileSync(path.join(tmp, 'poster.txt'), '< moo >\n');
    execFileSync('node', [path.join(root, 'tools/measure.mjs'), 'record', 'cowsay', version, measuredImage, path.join(tmp, 'times.json'), path.join(tmp, 'site'), '--poster', path.join(tmp, 'poster.txt')], { stdio: ['ignore', 'pipe', 'pipe'] });
    // doom measured too (cowsay's measurement, named doom's): its play link carries its [touch]
    const mc = JSON.parse(fs.readFileSync(path.join(tmp, 'site/measured/cowsay', `${version}.json`), 'utf8'));
    fs.mkdirSync(path.join(tmp, 'site/measured/doom'), { recursive: true });
    fs.writeFileSync(path.join(tmp, 'site/measured/doom', `${version}.json`), JSON.stringify({ ...mc, app: 'doom' }));
    // a builder in a page as the site has it: a part under 1 KiB (sent as it is) and 1 MiB of zeros (sent as gzip -9,
    // about 1 KB): what a first build fetches is about 1.1 KB, not the parts' 1 MiB
    const btree = path.join(tmp, 'builder'), small = Buffer.from('a part of 100 bytes'.padEnd(100, '.')), zeros = Buffer.alloc(1 << 20);
    const hex = (b) => crypto.createHash('sha256').update(b).digest('hex');
    fs.mkdirSync(path.join(btree, 'files/sha256'), { recursive: true }); fs.mkdirSync(path.join(btree, 'play', version), { recursive: true });
    for (const b of [small, zeros]) fs.writeFileSync(path.join(btree, 'files/sha256', hex(b)), b);
    // its kit carries these recipes, each input with the sha256 its recipe pins here; not stockfish's, ps5-raymarch's
    // with another input than its recipe has here, and the 800XL's Montezuma with another file pinned
    const pinned = (name) => (parseToml(fs.readFileSync(path.join(root, 'recipes', name, 'recipe.toml'), 'utf8'), name).input || []).map((i) => ({ id: i.id, sha256: [].concat(i.sha256 ?? []) }));
    const carried = ['tag', 'narbacular-drop', 'mohaa', 'montezumas-revenge-2600', 'hello32'].map((name) => ({ name, inputs: pinned(name) }));
    carried.push({ name: 'ps5-raymarch', inputs: [{ id: 'zip', sha256: [] }] }, { name: 'montezumas-revenge-800xl', inputs: pinned('montezumas-revenge-800xl').map((i) => ({ ...i, sha256: ['0'.repeat(64)] })) });
    fs.writeFileSync(path.join(btree, 'play', version, 'builder.json'), JSON.stringify({ schema: 1, pisco: version, clang_version: 'clang', apps: carried,
      parts: { pisco: { sha256: hex(small), size: small.length }, kit: { sha256: hex(zeros), size: zeros.length } } }));
    execFileSync('node', [path.join(root, 'tools/catalogue.mjs'), '--out', path.join(tmp, 'site/catalogue'), '--sources', path.join(tmp, 'sources.toml'), '--measured', path.join(tmp, 'site/measured'), '--builder', btree], { env: { ...process.env, PISCO: pisco }, stdio: ['ignore', 'pipe', 'pipe'] });
    const index = JSON.parse(fs.readFileSync(path.join(tmp, 'site/catalogue/index.json'), 'utf8'));
    validate(schema, index).forEach((e) => fail(`index.json ${e} (docs/spec/catalogue.schema.json)`));
    if (index.builder?.pisco !== version || !(index.builder.bytes > 1100 && index.builder.bytes < 2200)) fail(`index.json: builder is ${JSON.stringify(index.builder)}: pisco ${version} and about 1,150 bytes (100 raw, 1 MiB of zeros gzipped) expected`);
    // in_tab (docs/building-in-the-page.md, "The apps it builds"), as the plan names them, but for what this builder's
    // kit does not carry as the recipe is here (stockfish, ps5-raymarch, the 800XL's Montezuma); hello32 is carried, and not dropped
    const tab = Object.fromEntries(index.apps.map((a) => [a.app, a.in_tab]));
    for (const [app, want] of Object.entries({ tag: true, 'narbacular-drop': true, mohaa: true, stockfish: false, 'ps5-raymarch': false, 'montezumas-revenge-2600': true, 'montezumas-revenge-800xl': false,
      hello32: false, desire: false, 'ez-asteroids': false, daggerfall: false, doom: false, cowsay: false }))
      if (tab[app] !== want) fail(`index.json: ${app}: in_tab is ${tab[app]}, ${want} expected`);
    catalogueApps = index.apps.length;
    // checked.tests are steps of tests/run.sh (docs/spec/catalogue.md): its script's case labels. docs/status.md's
    // last column gives them, each word in backticks, so a file's path written so there would be listed as a step
    const steps = new Set([...fs.readFileSync(path.join(root, 'tests/run.sh'), 'utf8').matchAll(/^ *([a-z0-9|-]+)\)/gm)].flatMap((m) => m[1].split('|')));
    for (const a of index.apps) for (const t of a.checked?.tests ?? []) if (!steps.has(t)) fail(`index.json: ${a.app}: checked.tests has ${JSON.stringify(t)}, which is no step of tests/run.sh (docs/status.md#levels: the last column names steps only)`);
    const cow = index.apps.find((a) => a.app === 'cowsay');
    if (cow?.measured?.first_seconds !== 1.5 || cow?.download?.files !== 2 || cow?.media?.poster !== `/media/cowsay/${version}/poster.txt` || !fs.existsSync(path.join(tmp, 'site', cow.media.poster))) fail(`index.json: cowsay's measurement is not what was recorded: ${JSON.stringify({ measured: cow?.measured, download: cow?.download, media: cow?.media })}`);
    for (const a of index.apps) if (apps[a.app] && a.licences !== licenceOf(a.parts.map((p) => p.licence))) fail(`index.json: ${a.app}: its licences are not its parts'`);
    for (const [app] of Object.entries(apps)) if (!index.apps.find((a) => a.app === app)?.parts) fail(`index.json: ${app}: no parts`);
    // a listing's [touch] (experimental) is the entry's, and its play link gives it to the player
    const doom = index.apps.find((a) => a.app === 'doom');
    if (!doom?.touch?.pad.some((c) => c.control === 'b' && c.label === 'Fire') || !doom.play?.includes('&touch=left-stick:Move,') || !doom.play.includes(',b:Fire,')) fail(`index.json: doom: its listing's [touch] is not in its entry and its play link: ${JSON.stringify({ touch: doom?.touch, play: doom?.play })}`);
    // a published app (measured) has a play link; one this version has not published has none
    const hello = index.apps.find((a) => a.app === 'hello64');
    if (!hello || !cow?.play || hello.measured || hello.play) fail(`index.json: play links: cowsay's ${cow?.play}, hello64's (not measured) ${hello?.play}`);
    if (index.apps.some((a) => !a.touch && a.play?.includes('touch='))) fail('index.json: a play link has touch= for an app whose listing has no [touch]');
    // a listing's [card] is the entry's
    if (doom?.card?.motif !== 'frame' || doom.card.colours?.[0] !== '#3a1410') fail(`index.json: doom: its listing's [card] is not in its entry: ${JSON.stringify(doom?.card)}`);
    // what pisco search reads (name, display_name, base, install), with no checkout: a folder with the registry's file
    fs.mkdirSync(path.join(tmp, 'kit/packaging'), { recursive: true }); fs.copyFileSync(path.join(root, 'packaging/registry.toml'), path.join(tmp, 'kit/packaging/registry.toml'));
    for (const p of [pisco, process.env.PISCO_RELEASED].filter(Boolean)) {
      const env = { ...process.env, PISCO_HOME: path.join(tmp, 'home'), PISCO_CATALOGUE: path.join(tmp, 'site/catalogue/index.json'), ...(p === pisco ? { SW_ROOT: path.join(tmp, 'kit') } : {}) };
      const out = execFileSync(p, ['search', 'cow'], { cwd: tmp, env, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
      if (!/^cowsay\s.*pisco install cowsay$/m.test(out)) fail(`${p} search cow, from the catalogue: ${out.trim() || 'nothing'}`);
    }
  } catch (e) { fail(`tools/catalogue.mjs: ${e.stderr?.toString().trim() || e.message}`); }
  finally { fs.rmSync(tmp, { recursive: true, force: true }); fs.rmSync(measuredImage, { recursive: true, force: true }); }
}

// ---- 4. a listing read strictly: each change made to recipes/tag/listing.toml must be refused, saying the word
{
  const tag = fs.readFileSync(path.join(root, 'recipes/tag/listing.toml'), 'utf8'), inputs = [{ id: 'installer', how: 'publisher', file: 'Tag_setup.exe' }];
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-listing-'));
  for (const [change, want] of [[(t) => t.replace(/^blurb = .*$/m, ''), 'no blurb'], [(t) => t.replace(/^type = .*$/m, 'type = "demo"'), 'type demo'],
    [(t) => t.replace(/^devices = .*$/m, 'devices = ["joystick"]'), 'joystick'], [(t) => t.replace(/^saves =/m, 'save ='), 'save is not a key'],
    [(t) => t.replace('[get.installer]', '[get.setup]'), 'no [get.installer]'], [(t) => t.replace(/^year = .*$/m, 'year = "2008"'), 'year: not an integer'],
    [(t) => t.replace(/^date = .*$/m, 'date = "4 Dec"'), 'date'], [(t) => t.replace(/^schema = 1$/m, 'schema = 2'), 'schema 2']]) {
    fs.writeFileSync(path.join(tmp, 'listing.toml'), change(tag));
    const { errors: e } = readListing(path.join(tmp, 'listing.toml'), inputs);
    if (!e.some((x) => x.includes(want))) fail(`a wrong listing (${want}) is not refused as it should be: ${e.join('; ') || 'accepted'}`);
  }
  if (readListing(path.join(root, 'recipes/tag/listing.toml'), inputs).errors.length) fail('recipes/tag/listing.toml is refused');
  // [touch], experimental (recipes/doom/listing.toml has one): a control that is not a gamepad's, one given twice, a
  // label a player cannot draw, a key it does not have, and an app that takes no gamepad
  const doom = fs.readFileSync(path.join(root, 'recipes/doom/listing.toml'), 'utf8');
  for (const [change, want] of [[(t) => t.replace('["b", "Fire"]', '["z", "Fire"]'), 'pad: z'], [(t) => t.replace('["a", "Use"]', '["b", "Use"]'), 'b is given twice'],
    [(t) => t.replace('["b", "Fire"]', '["b", "Fire, twice"]'), 'its label'], [(t) => t.replace('["b", "Fire"]', '["b", ""]'), 'its label'],
    [(t) => t.replace(/^pad = /m, 'buttons = '), 'buttons is not a key'], [(t) => t.replace(/^devices = .*$/m, 'devices = ["keyboard", "mouse"]'), 'devices does not have gamepad']]) {
    fs.writeFileSync(path.join(tmp, 'listing.toml'), change(doom));
    const { errors: e } = readListing(path.join(tmp, 'listing.toml'), []);
    if (!e.some((x) => x.includes(want))) fail(`a wrong listing ([touch]: ${want}) is not refused as it should be: ${e.join('; ') || 'accepted'}`);
  }
  if (readListing(path.join(root, 'recipes/doom/listing.toml'), []).errors.length) fail('recipes/doom/listing.toml is refused');
  // [card] (recipes/tag/listing.toml has one): a colour that is not #rrggbb, one colour, a motif or a face not in the
  // list, a key it does not have, one missing
  for (const [change, want] of [[(t) => t.replace('ink = "#1b1812"', 'ink = "black"'), 'ink: black'], [(t) => t.replace('colours = ["#f1ebdf", "#d9cfbd"]', 'colours = ["#f1ebdf"]'), 'colours: two colours'],
    [(t) => t.replace('colours = ["#f1ebdf", "#d9cfbd"]', 'colours = ["#F1EBDF", "#d9cfbd"]'), 'colours: two colours'], [(t) => t.replace('motif = "paint"', 'motif = "box-art"'), 'motif: box-art'],
    [(t) => t.replace('face = "sans"', 'face = "comic"'), 'face: comic'], [(t) => t.replace('face = "sans"', 'face = "sans"\nart = "cover.png"'), 'art is not a key'],
    [(t) => t.replace(/^motif = .*$/m, ''), '[card]: no motif']]) {
    const changed = change(tag); if (changed === tag) { fail(`[card] test: ${want}: recipes/tag/listing.toml's [card] is not what the test changes`); continue; }
    fs.writeFileSync(path.join(tmp, 'listing.toml'), changed);
    const { errors: e } = readListing(path.join(tmp, 'listing.toml'), inputs);
    if (!e.some((x) => x.includes(want))) fail(`a wrong listing ([card]: ${want}) is not refused as it should be: ${e.join('; ') || 'accepted'}`);
  }
  const tagCard = readListing(path.join(root, 'recipes/tag/listing.toml'), inputs).listing?.card;
  if (JSON.stringify(tagCard) !== JSON.stringify({ colours: ['#f1ebdf', '#d9cfbd'], ink: '#1b1812', motif: 'paint', face: 'sans' })) fail(`recipes/tag/listing.toml: its [card] is read as ${JSON.stringify(tagCard)}`);
  fs.rmSync(tmp, { recursive: true, force: true });
}

for (const e of errors) console.error(e);
if (!errors.length) console.log(`parts.toml: ${Object.keys(parts).length} parts, ${Object.keys(apps).length} apps (the ${published.length} published among them), ${scanned} build scripts read; an image annotated and measured; the catalogue's ${catalogueApps} apps are its schema's, and pisco search reads it`);
leave(errors.length ? 1 : 0);
