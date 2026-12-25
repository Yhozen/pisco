// SPDX-License-Identifier: GPL-2.0-or-later
// An app's state in the page (web/state.mjs): an AgentFS database in OPFS, through agentfs-sdk on Turso's wasm build.
// web/browser/main.js imports this only with &state=<name> (or 1: the app's own name); without it the page fetches
// nothing of it. An app keeps its saves (rt/vfs.c's store) there, in /saves/<the app's name>/, instead of OPFS's folder.
// The SDK and Turso's wasm build are one module, agentfs-browser.js (16 MB: tools/setup-agentfs.sh page), not in the
// repository: it is looked for at ../npm/agentfs-browser.js beside the player (tools/serve.mjs serves out/npm there;
// tools/web-export.mjs --state copies it), and nowhere else: code a link names would be code of this address, which
// reads the person's saves and, where pisco serves the page, the local API's token. Where it is not, the player says so
// (`no-state`) and runs the app without a state file.
// Options: &state=<name> | 1 (the file: pisco-<name>.db in OPFS)
import { readSaves, writeSave, removeSave, settled } from '../state.mjs';

const host = () => `${navigator.userAgentData?.brands?.find((b) => /Chrom/.test(b.brand))?.brand || 'a browser'} on ${navigator.userAgentData?.platform || navigator.platform || 'a page'}`;

// main.js: { q, app, log, tell } -> the state, or null (said: `no-state`)
export async function openState({ q, app, log, tell }) {
  const no = (why) => { log(`state: ${why}: this run keeps no state file`); tell('no-state', { why }); return null; };
  const url = new URL('../npm/agentfs-browser.js', import.meta.url).href;
  let lib; try { lib = await import(url); } catch (e) { return no(`the AgentFS bundle is not served here (${url}: ${e.message})`); }
  const given = q.get('state'), name = given && given !== '1' ? given : app, file = `pisco-${name}.db`;
  const db = await lib.connect(file); await db.exec('PRAGMA cache_size=-65536').catch(() => {});   // (a 64 MiB page cache)
  const afs = await lib.AgentFS.openWith(db);
  const say = (s) => log(`state: ${s}`);
  // the saves: read now, written as the app saves (main.js's storeFile, in order)
  return {
    file,
    readSaves: async () => { const s = await readSaves(afs, app); if (s.length) say(`${s.length} file(s) of ${app} from ${file}`); return s; },
    persist: async (m) => {
      if (m.save) { await writeSave(afs, app, m.save.name, m.save.data, host()); say(`saved ${m.save.name} (${m.save.data.length} bytes) in ${file}`); tell('save', { name: m.save.name, bytes: m.save.data.length, where: 'state' }); }
      else { await removeSave(afs, app, m.remove, host()); say(`removed ${m.remove} from ${file}`); }
    },
    settled: () => settled(afs).then(() => db.exec('PRAGMA wal_checkpoint(TRUNCATE)')).catch(() => {}),
  };
}
