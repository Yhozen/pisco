// SPDX-License-Identifier: GPL-2.0-or-later
// tools/listing.mjs: what a person reads about an app, from recipes/<app>/listing.toml (or listings/<app>.toml for an
// app that runs but has no recipe yet), read strictly (docs/spec/catalogue.md#listings), and what is derived beside
// it: needs_gpu (whether it draws, as the player decides it: web/image.mjs's settings(config).draws) and the level apart
// from its note, with its oracle, its tests and its date (docs/status.md#levels). tools/catalogue.mjs uses it.
import fs from 'node:fs'; import path from 'node:path'; import { execFileSync } from 'node:child_process';
import { parseToml } from './toml.mjs'; import { settings } from '../web/image.mjs'; import { CONTROLS } from '../web/browser/touch.js';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');

export const TYPES = ['game', 'program', 'test'];
export const DEVICES = ['keyboard', 'mouse', 'gamepad'];
// the keys of a listing: [required, kind]
const KEYS = {
  schema: [true, 'int'], type: [true, 'str'], title: [true, 'str'], subtitle: [false, 'str'], year: [false, 'int'],
  maker: [true, 'str'], publisher: [false, 'str'], blurb: [true, 'str'], about: [true, 'str'], devices: [true, 'list'],
  controls: [false, 'pairs'], saves: [false, 'str'], get: [false, 'table'], build: [false, 'table'], touch: [false, 'table'],
  card: [false, 'table'],
};
export const LISTING_KEYS = Object.keys(KEYS);
// an app without a recipe has these as well
const DRAFT_KEYS = { base: [true, 'str'], state: [true, 'str'], why: [true, 'str'] };
const GET_KEYS = { how: [true, 'str'], page: [false, 'str'] };
const BUILD_KEYS = { seconds: [true, 'num'], installed_bytes: [true, 'int'], machine: [true, 'str'], date: [true, 'date'] };
// [touch], experimental: the gamepad's controls a player draws on a touchscreen (the names are the player's:
// web/browser/touch.js), each with the word drawn on it
const TOUCH_KEYS = { pad: [true, 'pairs'] };
// the player's option for a listing's touch (&touch=<it>, docs/player.md#touch): control:label, separated by commas
// [card]: how the launcher draws the app's title card, since it shows no art of a game we do not build: a gradient of
// two colours, the title's ink and type, and a motif of ours (frame: the app's own poster, for an app we build and show)
const CARD_KEYS = { colours: [true, 'list'], ink: [true, 'str'], motif: [true, 'str'], face: [true, 'str'] };
export const MOTIFS = ['frame', 'portals', 'paint', 'rocks', 'chambers', 'moon', 'stripes', 'maze', 'pyramid'];
export const FACES = ['sans', 'serif', 'mono', 'wide'];
const COLOUR = /^#[0-9a-f]{6}$/;
export const touchOption = (touch) => touch.pad.map(({ control, label }) => `${control}:${encodeURIComponent(label)}`).join(',');

function check(t, keys, where, bad) {
  for (const [k, v] of Object.entries(t)) {
    const spec = keys[k]; if (!spec) { bad.push(`${where}: ${k} is not a key of a listing`); continue; }
    const ok = { int: Number.isInteger(v), num: typeof v === 'number', str: typeof v === 'string' && v.trim() !== '', list: Array.isArray(v) && v.every((x) => typeof x === 'string'),
      pairs: Array.isArray(v) && v.every((p) => Array.isArray(p) && p.length === 2 && p.every((x) => typeof x === 'string')), table: v && typeof v === 'object' && !Array.isArray(v),
      date: typeof v === 'string' && /^\d{4}-\d\d-\d\d$/.test(v) }[spec[1]];
    if (!ok) bad.push(`${where}: ${k}: not ${{ int: 'an integer', num: 'a number', str: 'a string', list: 'a list of strings', pairs: 'a list of [keys, what they do]', table: 'a table', date: 'a date (YYYY-MM-DD)' }[spec[1]]}`);
  }
  for (const [k, [req]] of Object.entries(keys)) if (req && !(k in t)) bad.push(`${where}: no ${k}`);
}

// A listing read: { listing, errors }. inputs: the recipe's (id, how), to check [get.<id>] against; null for a draft
export function readListing(file, inputs) {
  const where = path.relative(root, file), bad = [];
  if (!fs.existsSync(file)) return { listing: null, errors: [`${where}: no listing (what a person reads about the app: docs/spec/catalogue.md#listings)`] };
  let t; try { t = parseToml(fs.readFileSync(file, 'utf8'), where); } catch (e) { return { listing: null, errors: [e.message] }; }
  check(t, inputs ? KEYS : { ...KEYS, ...DRAFT_KEYS }, where, bad);
  if (t.schema !== undefined && t.schema !== 1) bad.push(`${where}: schema ${t.schema}: 1 is expected`);
  if (t.type && !TYPES.includes(t.type)) bad.push(`${where}: type ${t.type}: one of ${TYPES.join(', ')}`);
  for (const d of t.devices ?? []) if (!DEVICES.includes(d)) bad.push(`${where}: devices: ${d}: one of ${DEVICES.join(', ')}`);
  if (typeof t.blurb === 'string' && (t.blurb.length > 120 || /\n/.test(t.blurb))) bad.push(`${where}: blurb: one line of at most 120 characters`);
  for (const [id, g] of Object.entries(t.get ?? {})) {
    check(g, GET_KEYS, `${where}: [get.${id}]`, bad);
    if (g.page && !/^https:\/\//.test(g.page)) bad.push(`${where}: [get.${id}]: page is an https:// address`);
    if (inputs && !inputs.some((i) => i.id === id && i.how !== 'built')) bad.push(`${where}: [get.${id}]: not an input the person gives or fetches`);
  }
  if (inputs) for (const i of inputs) if (i.how !== 'built' && !t.get?.[i.id]) bad.push(`${where}: no [get.${i.id}]: where a person gets ${i.file}`);
  if (t.build) check(t.build, BUILD_KEYS, `${where}: [build]`, bad);
  if (t.touch) {
    check(t.touch, TOUCH_KEYS, `${where}: [touch]`, bad);
    const pad = Array.isArray(t.touch.pad) ? t.touch.pad.filter((p) => Array.isArray(p) && p.length === 2 && p.every((x) => typeof x === 'string')) : [];
    if (Array.isArray(t.touch.pad) && !pad.length) bad.push(`${where}: [touch]: pad: no control`);
    for (const [i, [control, label]] of pad.entries()) {
      if (!CONTROLS.includes(control)) bad.push(`${where}: [touch]: pad: ${control}: one of ${CONTROLS.join(', ')}`);
      else if (pad.findIndex((p) => p[0] === control) !== i) bad.push(`${where}: [touch]: pad: ${control} is given twice`);
      if (!label.trim() || label.length > 12 || /[,:\n]/.test(label)) bad.push(`${where}: [touch]: pad: ${control}: its label is 1 to 12 characters, without a comma or a colon`);
    }
    if (!(t.devices ?? []).includes('gamepad')) bad.push(`${where}: [touch]: the pad drawn is the app's gamepad, and devices does not have gamepad`);
  }
  if (t.card) {
    check(t.card, CARD_KEYS, `${where}: [card]`, bad);
    const { colours, ink, motif, face } = t.card;
    if (Array.isArray(colours) && (colours.length !== 2 || !colours.every((c) => COLOUR.test(c)))) bad.push(`${where}: [card]: colours: two colours, each #rrggbb (lower case)`);
    if (typeof ink === 'string' && !COLOUR.test(ink)) bad.push(`${where}: [card]: ink: ${ink}: a colour, #rrggbb (lower case)`);
    if (typeof motif === 'string' && !MOTIFS.includes(motif)) bad.push(`${where}: [card]: motif: ${motif}: one of ${MOTIFS.join(', ')}`);
    if (typeof face === 'string' && !FACES.includes(face)) bad.push(`${where}: [card]: face: ${face}: one of ${FACES.join(', ')}`);
  }
  const listing = {
    type: t.type, title: t.title, subtitle: t.subtitle ?? null, year: t.year ?? null, maker: t.maker, publisher: t.publisher ?? null,
    blurb: t.blurb, about: (t.about ?? '').trim().split(/\n\s*\n/).map((p) => p.replace(/\s*\n\s*/g, ' ').trim()).filter(Boolean),
    devices: t.devices ?? [], controls: (t.controls ?? []).map(([keys, does]) => ({ keys, does })), saves: t.saves ?? null,
    get: t.get ? Object.fromEntries(Object.entries(t.get).map(([id, g]) => [id, { how: g.how, page: g.page ?? null }])) : null,
    build: t.build ? { seconds: t.build.seconds, installed_bytes: t.build.installed_bytes, machine: t.build.machine, date: t.build.date } : null,
    touch: Array.isArray(t.touch?.pad) ? { pad: t.touch.pad.filter((p) => Array.isArray(p)).map(([control, label]) => ({ control, label })) } : null,
    card: t.card ? { colours: t.card.colours, ink: t.card.ink, motif: t.card.motif, face: t.card.face } : null,
  };
  if (!inputs) Object.assign(listing, { base: t.base, state: t.state, why: t.why });
  return { listing, errors: bad };
}

// needs_gpu: whether the app draws, decided as the player decides it (web/image.mjs: settings(config).draws), from
// what its config will say: its base's os and the recipe's [run]
export function needsGpu(base, run = {}) {
  const m = /^base\/([a-z0-9-]+):([0-9]+)$/.exec(base ?? ''); if (!m) throw new Error(`${base}: not a base`);
  const os = parseToml(fs.readFileSync(path.join(root, 'bases', m[1], m[2], 'base.toml'), 'utf8'), `bases/${m[1]}/${m[2]}/base.toml`).os;
  return settings({ name: 'x', os, run: { exe: run.exe ?? run.kernel ?? '/x', args: run.args ?? [], display: run.display ?? null }, registry: [] }).draws;
}

// docs/status.md#levels, a row per recipe: | recipe | base | level (note) | oracle | tests |. The date is the day the
// row last changed (git; null in a shallow clone, where history is not there to say)
export function levels(statusFile = path.join(root, 'docs/status.md')) {
  const text = fs.readFileSync(statusFile, 'utf8').split(/^## Levels$/m)[1]?.split(/^## /m)[0] ?? '';
  let shallow = true;
  try { shallow = execFileSync('git', ['-C', root, 'rev-parse', '--is-shallow-repository'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim() !== 'false'; } catch {}
  const out = {};
  for (const m of text.matchAll(/^\| ([a-z0-9-]+) \| [^|]* \| ([^|]*) \| ([^|]*) \| ([^|]*) \|$/gm)) {
    const [, app, full, oracle, by] = m; const lv = /^(builds|starts|plays)(?: \((.*)\))?$/.exec(full.trim());
    let date = null;
    if (!shallow) try { date = execFileSync('git', ['-C', root, 'log', '-1', '--format=%cs', '-S', m[0], '--', path.relative(root, statusFile)], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim() || null; } catch {}
    out[app] = { full: full.trim(), checked: { level: lv?.[1] ?? null, note: lv?.[2]?.replace(/`/g, '') ?? null, oracle: oracle.trim(), tests: [...by.matchAll(/`([^`]+)`/g)].map((x) => x[1]), date } };
  }
  return out;
}
