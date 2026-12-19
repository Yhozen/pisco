// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/catalogue.mjs [--out <dir>] [--sources <sources.toml>] [--measured <dir>] [--builder <tree>]: the catalogue of apps, without a server
// (docs/images.md#the-catalogue): <dir>/index.json and <dir>/index.html, from the official recipes (recipes/) and the
// listed sources (sources.toml, or --sources: each fetched, one commit, only its recipes/). For each app: its base,
// what it needs (ready to pull / fetched from its publisher / your own file, with each input's sha256 and where),
// its level (docs/status.md#levels) and the command that installs it; what a person reads about it
// (recipes/<app>/listing.toml, listings/<app>.toml for an app with no recipe yet: tools/listing.mjs); its parts (parts.toml). Without --out it checks that every recipe is
// read and prints the list. --measured: what tools/publish.sh measured of this version's images
// (<dir>/<app>/<version>.json: docs/spec/catalogue.md#what-a-release-measures). .github/workflows/catalogue.yml writes it into out/site/catalogue/ (the site's /catalogue/,
// which .github/workflows/catalogue.yml puts on the site: docs/spec/catalogue.md#where), and pisco search reads index.json when there is
// no checkout (packaging/registry.toml's catalogue). --builder: this version's builder in a page as the site has it
// (the catalogue's `builder`); each app's `in_tab` is tools/in-tab.mjs's.
// Recipes are read by pisco itself (pisco recipe <dir> --json: the one reader of recipes); PISCO says which pisco.
import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import crypto from 'node:crypto'; import zlib from 'node:zlib'; import { execFileSync } from 'node:child_process';
import { readParts, appParts } from './parts.mjs'; import { readListing, needsGpu, touchOption, levels as readLevels } from './listing.mjs';
import { inTab, readRecipeToml } from './in-tab.mjs';
import { leave } from '../web/leave.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const opt = (k) => { const i = process.argv.indexOf(k); return i < 0 ? null : process.argv[i + 1]; };
const esc = (s) => String(s ?? '').replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');
const errors = [], warnings = [];   // an official recipe's problem fails the catalogue; a listed source's is left out, and said

let pisco = process.env.PISCO || path.join(root, 'target/release/pisco');
if (!process.env.PISCO) execFileSync('cargo', ['build', '-q', '--release', '-p', 'pisco'], { cwd: root, stdio: 'inherit' });
const version = execFileSync(pisco, ['--version'], { encoding: 'utf8' }).match(/^pisco (\S+)/m)[1];
const readRecipe = (dir) => JSON.parse(execFileSync(pisco, ['recipe', dir, '--json'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }));

// packaging/registry.toml: where the official images are, and which official apps are not published (and why)
const registry = fs.readFileSync(path.join(root, 'packaging/registry.toml'), 'utf8');
const images = registry.match(/^images = "([^"]*)"/m)[1];
const unpublished = Object.fromEntries([...(registry.split(/^\[unpublished\]$/m)[1] ?? '').split(/^\[/m)[0].matchAll(/^([a-z0-9-]+) = "([^"]*)"/gm)].map((m) => [m[1], m[2]]));

// parts.toml: the parts of the official images, their licences and sources (docs/spec/catalogue.md#parts)
const partsList = readParts();

// docs/status.md#levels: recipe -> its level as written, and apart (level, note, oracle, tests, date)
const levels = readLevels();

// sources.toml: "@ns" = "<git url>"
const sourcesFile = opt('--sources') || path.join(root, 'sources.toml');
const listed = [...fs.readFileSync(sourcesFile, 'utf8').matchAll(/^"(@[a-z0-9-]+)" = "([^"]+)"/gm)].map((m) => ({ ns: m[1], url: m[2] }));

function entry(r, source, ns, dir) {
  const name = ns ? `${ns}/${r.name}` : r.name;
  const builtBy = r.inputs.length > 0 && r.inputs.every((i) => i.pin.built_by);
  const inputs = r.inputs.map((i) => ({
    id: i.id, kind: i.kind, file: i.file,
    how: i.pin.built_by ? 'built' : i.url.length ? 'publisher' : 'yours',
    sha256: i.pin.sha256 ?? null, unpinned: i.pin.unpinned ?? null, url: i.url, size: i.size ?? null, where: i.where ?? null,
    // the Steam app that ships it ([input.steam]): pisco finds it in the person's Steam libraries
    steam: i.steam ? { app: i.steam.app, depot: i.steam.depot ?? null, manifest: i.steam.manifest ?? null, path: i.steam.path } : null,
    // the files it reads beside it ([[input.beside]]): an installer's .bin files
    beside: (i.beside ?? []).map((b) => ({ file: b.file, size: b.size, sha256: b.sha256 })),
  }));
  let needs, install, image = null;
  if (builtBy && !ns && !unpublished[r.name]) { needs = 'pull'; image = `${images}/${r.name}:${version}`; install = `pisco install ${name}`; }
  else if (builtBy) { needs = 'checkout'; install = ns ? null : `pisco install ${name} (in a checkout of the repository)`; }
  else if (inputs.every((i) => i.how !== 'yours')) { needs = 'publisher'; install = `pisco install ${name}`; }
  // an input Steam ships is found in the person's Steam libraries: no path to type
  else { needs = 'yours'; install = [`pisco install ${name}`, ...inputs.filter((i) => i.how === 'yours' && !i.steam).map((i) => `--input ${i.id}=<${i.kind === 'folder' ? 'folder' : i.file}>`)].join(' '); }
  // what a person reads (recipes/<app>/listing.toml): required of an official recipe; a listed source's may have one
  const file = path.join(dir, 'listing.toml');
  const { listing, errors: lerr } = ns && !fs.existsSync(file) ? { listing: null, errors: [] } : readListing(file, inputs);
  if (lerr.length) (ns ? warnings : errors).push(...lerr.map((e) => (ns ? `${ns}: ${e}: the listing left out` : e)));
  return {
    name, app: r.name, source, display_name: r.about.display_name ?? null, version: r.about.version ?? null, base: r.from, platform: r.platform,
    needs, image, unpublished: (!ns && unpublished[r.name]) || null, level: ns ? null : (levels[r.name]?.full ?? null), inputs, install,
    ...(ns ? {} : appParts(r.name, version, partsList) ?? {}),
    ...(listing && !lerr.length ? listing : {}), needs_gpu: needsGpu(r.from, r.run), checked: ns ? null : (levels[r.name]?.checked ?? null),
    // the builder in a page builds it (tools/in-tab.mjs): an official recipe only, as the bundle carries those
    in_tab: !ns && inTab(readRecipeToml(dir)),
  };
}

const apps = [];
for (const d of fs.readdirSync(path.join(root, 'recipes')).sort()) {
  try { apps.push(entry(readRecipe(path.join(root, 'recipes', d)), 'official', null, path.join(root, 'recipes', d))); } catch (e) { errors.push(`recipes/${d}: ${e.stderr?.toString().trim() || e.message}`); }
}
for (const { ns, url } of listed) {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-catalogue-'));
  try {
    const git = (...a) => execFileSync('git', ['-C', tmp, ...a], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }).trim();
    git('init', '-q'); git('remote', 'add', 'origin', url); git('config', 'core.sparseCheckout', 'true');
    fs.writeFileSync(path.join(tmp, '.git/info/sparse-checkout'), '/recipes/\n');
    git('fetch', '-q', '--depth', '1', '--filter=blob:none', 'origin', 'HEAD'); git('checkout', '-q', '--detach', 'FETCH_HEAD');
    const commit = git('rev-parse', 'HEAD');
    for (const d of fs.readdirSync(path.join(tmp, 'recipes')).sort()) {
      // a third party's recipe: in the folder of its name, no built_by, inputs by a plain file name (docs/spec/distribution.md#third-party-recipes)
      try {
        const r = readRecipe(path.join(tmp, 'recipes', d));
        const bad = r.name !== d ? 'not in the folder of its name' : r.inputs.some((i) => i.pin.built_by) ? 'an input is built_by: a third party\'s recipe may not run a script'
          : r.inputs.some((i) => /[/\\]|^\.\.?$/.test(i.file)) ? 'an input is not named by a plain file name' : null;
        if (bad) warnings.push(`${ns}: recipes/${d}: ${bad}: left out`); else apps.push(entry(r, `git:${url}@${commit}`, ns, path.join(tmp, 'recipes', d)));
      } catch (e) { warnings.push(`${ns}: recipes/${d}: ${e.stderr?.toString().trim() || e.message}: left out`); }
    }
  } catch (e) { warnings.push(`${ns} (${url}): ${e.stderr?.toString().trim() || e.message}: left out`); }
  finally { fs.rmSync(tmp, { recursive: true, force: true }); }
}

// what the release measured of each image it published (tools/publish.sh: out/site/measured/<app>/<version>.json)
const measuredDir = opt('--measured');
for (const a of apps) {
  const f = measuredDir && a.source === 'official' && a.needs === 'pull' ? path.join(measuredDir, a.app, `${version}.json`) : null;
  const m = f && fs.existsSync(f) ? JSON.parse(fs.readFileSync(f, 'utf8')) : null;
  if (m && (m.schema !== 1 || m.app !== a.app || m.pisco !== version)) { errors.push(`${f}: not ${a.app}'s measurement for pisco ${version}`); continue; }
  a.measured = m ? { date: m.date, machine: m.machine, host: m.host, how: m.how, first_seconds: m.first_seconds, end_seconds: m.end_seconds, image: m.image } : null;
  a.download = m?.download ?? null;
  a.media = m ? { poster: m.media?.poster ?? null, recording: m.media?.recording ?? null } : null;
  // the player of this version, on the site (docs/player.md): a published app's link, which says before any fetch that it
  // draws, and which controls to draw on a touchscreen (its listing's [touch], experimental). Only where the release
  // measured it (m): publish.yml measures each image it publishes, so an app this version has not published (yet, or
  // whose job failed) gets no link to a page that would not find it
  a.play = m ? `/play/${version}/?app=${a.app}${a.needs_gpu ? '&needs=webgpu' : ''}${a.touch ? `&touch=${touchOption(a.touch)}` : ''}` : null;
}

// apps that run but have no recipe yet (listings/<app>.toml): said apart, so that pisco search does not offer them
const withoutRecipe = [];
for (const f of (fs.existsSync(path.join(root, 'listings')) ? fs.readdirSync(path.join(root, 'listings')) : []).filter((f) => f.endsWith('.toml')).sort()) {
  const { listing, errors: lerr } = readListing(path.join(root, 'listings', f), null);
  if (lerr.length) { errors.push(...lerr); continue; }
  const platform = /^base\/([a-z0-9-]+):/.exec(listing.base)?.[1];
  if (!fs.existsSync(path.join(root, 'bases', platform ?? '-'))) { errors.push(`listings/${f}: base ${listing.base} is not a base`); continue; }
  withoutRecipe.push({ app: f.replace(/\.toml$/, ''), ...listing, platform, needs_gpu: needsGpu(listing.base) });
}

// --builder <tree>: this version's builder in a page as the site has it (play/<v>/builder.json and files/sha256/,
// tools/builder-bundle.sh; .github/workflows/catalogue.yml gives it only once the site has that builder.json). bytes:
// what a first build fetches, each part as the site sends it to a browser that takes gzip (its gzip -9 copy where
// the uploader keeps one: at least 1 KiB and a tenth smaller, cloud/apps/site/scripts/objects.ts)
let builder = null;
const builderTree = opt('--builder');
if (builderTree) {
  const f = path.join(builderTree, 'play', version, 'builder.json');
  if (!fs.existsSync(f)) errors.push(`--builder ${builderTree}: no play/${version}/builder.json`);
  else {
    const b = JSON.parse(fs.readFileSync(f, 'utf8')); let bytes = 0;
    if (b.schema !== 1 || b.pisco !== version) errors.push(`${f}: not pisco ${version}'s builder.json`);
    for (const [name, p] of Object.entries(b.parts ?? {})) {
      const file = path.join(builderTree, 'files/sha256', p.sha256), raw = fs.existsSync(file) ? fs.readFileSync(file) : null;
      if (!raw || raw.length !== p.size || crypto.createHash('sha256').update(raw).digest('hex') !== p.sha256) { errors.push(`${f}: its part ${name} is not files/sha256/${p.sha256} of ${p.size} bytes`); continue; }
      if (name === 'licenses') continue;   // (published beside the parts; a build does not fetch it)
      // the uploader's rule (worthCompressing in cloud/apps/site/scripts/objects.ts): its gzip -9 copy when that is
      // at least 1 KiB raw and a tenth smaller
      const gz = zlib.gzipSync(raw, { level: 9 }).length;
      bytes += raw.length >= 1024 && gz <= raw.length * 0.9 ? gz : raw.length;
    }
    builder = { pisco: version, bytes };
    // in_tab only for an app this builder's kit carries, with the inputs its recipe has here: the same ids, each
    // pinned by the same sha256 (a kit whose recipe pins another file builds another app)
    const pins = (list) => list.map((i) => `${i.id}=${[].concat(i.sha256 ?? []).sort().join(',')}`).join(' ');
    const carried = new Map((b.apps ?? []).map((a) => [a.name, pins((a.inputs ?? []).map((i) => (typeof i === 'string' ? { id: i } : i)))]));
    for (const a of apps) if (a.in_tab && carried.get(a.app) !== pins(a.inputs)) a.in_tab = false;
  }
}

const index = { schema: 1, pisco: version, images, ...(builder ? { builder } : {}), apps, without_recipe: withoutRecipe };
const NEEDS = { pull: 'ready to pull', publisher: 'fetched from its publisher', yours: 'your own file', checkout: 'built in a checkout' };
const size = (n) => (n == null ? '' : `, ${(n / 1e6).toFixed(1)} MB`);
const inputHtml = (i) => {
  if (i.how === 'built') return `<li><code>${esc(i.id)}</code>: made from this repository's sources</li>`;
  const sha = i.sha256 ? `sha256 <code>${esc(i.sha256.join(' or '))}</code>` : `not pinned: ${esc(i.unpinned)}`;
  const from = i.how === 'publisher' ? `from ${i.url.map((u) => `<a href="${esc(u)}">${esc(new URL(u).host)}</a>`).join(' or ')}${size(i.size)}` : 'your own';
  return `<li><code>${esc(i.file)}</code> (${from}): ${sha}${i.where ? `<br><span class="where">where: ${esc(i.where)}</span>` : ''}</li>`;
};
const page = `<!doctype html>
<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<!-- made by tools/catalogue.mjs; index.json beside it is the same list for pisco search -->
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>PISCO: the catalogue</title>
<style>
body { font: 15px/1.5 system-ui, sans-serif; max-width: 1100px; margin: 2em auto; padding: 0 1em; color: #222; }
table { border-collapse: collapse; width: 100%; } th, td { text-align: left; vertical-align: top; padding: .5em; border-bottom: 1px solid #ddd; }
code { font-size: 13px; background: #f4f4f4; padding: 0 .2em; word-break: break-all; } ul { margin: 0; padding-left: 1.1em; }
.needs { white-space: nowrap; } .pull { color: #176f2c; } .publisher { color: #1d4f91; } .yours { color: #8a4b00; } .checkout { color: #666; }
.where { color: #555; font-size: 13px; }
</style></head><body>
<h1>The catalogue</h1>
<p>Every app of PISCO's official recipes and of the listed sources (<code>sources.toml</code>), for <code>pisco</code> ${esc(version)}.
<b>Ready to pull</b>: made only from this repository's sources, published as <code>${esc(images)}/&lt;app&gt;:${esc(version)}</code>.
<b>Fetched from its publisher</b>: your machine fetches each file from where its publisher gives it away, checks its sha256 and builds the app.
<b>Your own file</b>: you give it (<code>--input</code>), it is checked by its sha256, and the app is built on your machine.
No input, and nothing made from one, is kept or published here. Install pisco: <code>curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh</code>.
The same list as JSON: <a href="index.json">index.json</a>.</p>
<table><thead><tr><th>App</th><th>Base</th><th>Needs</th><th>Level</th><th>Install</th></tr></thead><tbody>
${apps.map((a) => `<tr id="${esc(a.name)}"><td><b>${esc(a.title ?? a.display_name ?? a.app)}</b>${a.subtitle ? ` <span class="where">${esc(a.subtitle)}</span>` : ''}${a.blurb ? `<br>${esc(a.blurb)}` : ''}<br><code>${esc(a.name)}</code>${a.licences ? `<br><span class="where">${esc(a.licences)}</span>` : ''}${a.source === 'official' ? '' : `<br><span class="where">a listed source's, not reviewed</span>`}</td>
<td><code>${esc(a.base)}</code></td>
<td class="needs ${a.needs}">${NEEDS[a.needs]}${a.unpublished ? `<br><span class="where">not published: ${esc(a.unpublished)}</span>` : ''}${a.needs === 'pull' ? '' : `<ul>${a.inputs.map(inputHtml).join('')}</ul>`}</td>
<td>${esc(a.level ?? '')}</td><td>${a.install ? `<code>${esc(a.install)}</code>` : ''}</td></tr>`).join('\n')}
</tbody></table>
${withoutRecipe.length ? `<h2>Running, with no recipe yet</h2><ul>${withoutRecipe.map((a) => `<li id="${esc(a.app)}"><b>${esc(a.title)}</b> (<code>${esc(a.base)}</code>): ${esc(a.state)} ${esc(a.why)}</li>`).join('')}</ul>` : ''}
</body></html>
`;

for (const e of [...warnings, ...errors]) console.error(`catalogue: ${e}`);
const out = opt('--out');
if (out) {
  fs.mkdirSync(out, { recursive: true });
  fs.writeFileSync(path.join(out, 'index.json'), JSON.stringify(index, null, 1) + '\n');
  fs.writeFileSync(path.join(out, 'index.html'), page);
  console.log(`${out}: ${apps.length} apps (${Object.keys(NEEDS).map((k) => `${apps.filter((a) => a.needs === k).length} ${NEEDS[k]}`).join(', ')})`);
} else for (const a of apps) console.log(`${a.name.padEnd(28)} ${NEEDS[a.needs].padEnd(26)} ${a.base.padEnd(24)} ${a.level ?? ''}`);
leave(errors.length ? 1 : 0);
