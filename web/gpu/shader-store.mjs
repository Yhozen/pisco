// SPDX-License-Identifier: GPL-2.0-or-later
// What the native host translated while an app ran, kept in a folder for the next run (backend.js: shaderStore). A translation is
// good for the translator that made it only, so each has a folder of its own in there, named by what it is: its
// scripts' bytes and its library's. Those of other translators are deleted.
import fs from 'node:fs'; import path from 'node:path'; import { createHash } from 'node:crypto';

const SCRIPTS = /^(dxil|dxbc|spirv|rays)[\w-]*\.js$/, NAME = /^[0-9a-f]{16}$/;
export function translatorIs(files = []) {
  const h = createHash('sha256'), here = import.meta.dirname; for (const f of [...fs.readdirSync(here).filter((n) => SCRIPTS.test(n)).sort().map((n) => path.join(here, n)), ...files]) if (fs.existsSync(f)) h.update(fs.readFileSync(f));
  return h.digest('hex').slice(0, 16);
}
export function shaderStoreIn(folder, is) {
  const own = path.join(folder, is), at = (digest, e) => path.join(own, `${digest}.${e}`), read = (f) => fs.promises.readFile(f, 'utf8');
  fs.mkdirSync(own, { recursive: true });
  for (const n of fs.readdirSync(folder)) if (NAME.test(n) && n !== is) fs.rmSync(path.join(folder, n), { recursive: true, force: true });
  // (the WGSL is renamed to its place last: with it both are whole, also when the run was killed meanwhile)
  const write = async (f, text) => { await fs.promises.writeFile(`${f}.part`, text); await fs.promises.rename(`${f}.part`, f); };
  return {
    get: async (digest) => { const code = await read(at(digest, 'wgsl')).catch(() => null); return code === null ? null : { code, info: JSON.parse(await read(at(digest, 'json'))) }; },
    put: async (digest, { code, info }) => { await write(at(digest, 'json'), JSON.stringify(info)); await write(at(digest, 'wgsl'), code); },
  };
}
