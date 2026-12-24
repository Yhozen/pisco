// SPDX-License-Identifier: GPL-2.0-or-later
// tools/in-tab.mjs: whether the builder in a page (web/builder/) builds an app, from its recipe.toml as written
// (docs/building-in-the-page.md, "The apps it builds"; docs/spec/catalogue.md, `in_tab`). tools/catalogue.mjs says it
// of each app; tools/builder-bundle.sh puts these apps' recipes in the bundle's kit.
//   node tools/in-tab.mjs          the official apps it builds, one a line
//   node tools/in-tab.mjs --why    every official app, and why not
// (`pisco recipe --json` lacks the extraction steps and [shaders]: the recipe is read here as it is.)
import fs from 'node:fs'; import path from 'node:path';
import { parseToml } from './toml.mjs';

// the bases the bundle's kit carries the runtime of and the page builds for
export const TAB_BASES = ['windows-x86', 'windows-x64', 'ps5', 'atari-2600', 'atari-800xl'];

// apps the rules below would let through, and why the page does not build them all the same
const NOT_IN_A_TAB = { 'prey-demo': '8 files of C of 13 to 16 MB: 75 minutes natively, two compilers at a time in 8 GB (docs/prey-demo.md)' };

// why the page does not build it (a list of reasons), or [] when it does
export function whyNot(recipe) {
  const why = [], platform = /^base\/([a-z0-9-]+):/.exec(recipe.from ?? '')?.[1];
  if (!TAB_BASES.includes(platform)) why.push(`its base ${recipe.from} is not one the bundle carries`);
  const inputs = recipe.input ?? [];
  if (!inputs.length) why.push('no input');
  for (const i of inputs) {
    if (i.built_by) why.push(`${i.id}: made by a script (built_by)`);
    else if (!i.sha256) why.push(`${i.id}: not pinned`);
    if ((i.kind ?? 'file') !== 'file') why.push(`${i.id}: a ${i.kind}`);
    if (i.steam && ![i.url ?? []].flat().length) why.push(`${i.id}: only from Steam`);
    if ((i.beside ?? []).length) why.push(`${i.id}: files beside it (beside)`);
  }
  if (recipe.warmup) why.push('[warmup]');
  if ((recipe.shaders?.translate ?? []).length) why.push('[shaders] translate');
  if (recipe.hints?.pisco?.width === 'wasm64') why.push('width = "wasm64"');
  if ((recipe.extract ?? []).some((e) => e.kind === 'copy')) why.push('a copy step');
  if (Object.hasOwn(NOT_IN_A_TAB, recipe.name)) why.push(NOT_IN_A_TAB[recipe.name]);
  return why;
}
export const inTab = (recipe) => whyNot(recipe).length === 0;
export const readRecipeToml = (dir) => parseToml(fs.readFileSync(path.join(dir, 'recipe.toml'), 'utf8'), path.join(dir, 'recipe.toml'));

if (import.meta.url === `file://${process.argv[1]}`) {
  const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
  const why = process.argv.includes('--why');
  for (const d of fs.readdirSync(path.join(root, 'recipes')).sort()) {
    const dir = path.join(root, 'recipes', d);
    if (!fs.existsSync(path.join(dir, 'recipe.toml'))) continue;
    const no = whyNot(readRecipeToml(dir));
    if (why) console.log(`${d.padEnd(28)} ${no.length ? `no: ${no.join('; ')}` : 'yes'}`);
    else if (!no.length) console.log(d);
  }
}
