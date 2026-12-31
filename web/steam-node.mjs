// SPDX-License-Identifier: GPL-2.0-or-later
// Node's (and the Bun host's) answer to host_steam_app: whether the Steam client running on this computer accepts the
// account signed in to it for an app (docs/spec/host.md#steam). pisco-steam asks it (crates/pisco/src/bin/pisco-steam.rs);
// this only finds that program and reads what it says. A yes is its exact last line for this app together with exit code
// 0. No program, a refusal, an error, a crash and no reply are all a no. Nothing is kept, and nothing sets the answer:
// the program is looked for in fixed places beside this file, and no variable or option names another. It gets an empty
// environment, so none of the caller's puts code into it; and pisco gives a host of such an app a short list of variables
// (none that names code), and runs no other host than its own (crates/pisco/src/kit.rs only_own, plain).
import { spawnSync } from 'node:child_process';
import fs from 'node:fs'; import path from 'node:path'; import { fileURLToPath } from 'node:url';

// In a kit, bin/ beside web/; in a checkout, target/release. The Bun host has no web/ folder of its own on the disk:
// it is bin/pisco-host, and the program lies beside it
function helper() {
  const here = path.dirname(fileURLToPath(import.meta.url)), own = path.basename(process.execPath).startsWith('pisco-host') ? [path.dirname(process.execPath)] : [];
  return [...own, path.join(here, '../bin'), path.join(here, '../target/release')].map((d) => path.join(d, `pisco-steam${process.platform === 'win32' ? '.exe' : ''}`)).find((p) => fs.existsSync(p)) || null;
}
// { accepted, why }: asked anew at each call
export function askSteam(app) {
  const p = helper(); if (!p) return { accepted: false, why: 'no pisco-steam here (cargo build --release -p pisco makes it)' };
  const r = spawnSync(p, [String(app)], { env: {}, stdio: ['ignore', 'pipe', 'ignore'], encoding: 'utf8', timeout: 20000, windowsHide: true, killSignal: 'SIGKILL' });
  const last = (r.stdout || '').replace(/\n+$/, '').split('\n').pop(), no = `pisco-steam: no ${app}: `;
  if (r.status === 0 && !r.error && last === `pisco-steam: accepted ${app}`) return { accepted: true, why: null };
  return { accepted: false, why: r.status !== 0 && last.startsWith(no) ? last.slice(no.length) : r.error?.code === 'ETIMEDOUT' ? 'Steam did not answer in time' : 'no answer from Steam' };
}
