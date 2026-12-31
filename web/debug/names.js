// SPDX-License-Identifier: GPL-2.0-or-later
// The names of a debug run's files, and the addresses they are sent to (docs/debug-runs.md). They are the same for every place
// that takes a run: the Worker (cloud/apps/debug/src/names.ts says them for itself) and a developer's own computer
// (tools/debug/collect.mjs). tests/debug-addresses.json is sent to both, and both must answer it alike. For Node and the page.
export const RUN = /^\d{8}-\d{6}-[a-z0-9]{4,16}$/;   // when it began, UTC, and some chance: 20261230-141502-a1b2c3
const SAMPLE = /^\d{6}\.json\.gz$/, FILE = /^[a-z0-9][a-z0-9-]{0,63}(\.[a-z0-9]{1,8}){1,2}$/;
export const KINDS = { samples: SAMPLE, files: FILE };
export const MOST = { samples: 256 * 1024, files: 8 * 1024 * 1024 };   // the most bytes one file may have
export const FIRST = 'start.json', LAST = 'end.json';   // a run without the last was cut short, or is still going

// `/runs/<run>/samples/<number>.json.gz` or `/runs/<run>/files/<name>` as { run, kind, name }; null for any other path
export function placeOf(pathname) {
  const m = /^\/runs\/([^/]+)\/(samples|files)\/(.+)$/s.exec(pathname);
  return m && RUN.test(m[1]) && KINDS[m[2]].test(m[3]) ? { run: m[1], kind: m[2], name: m[3] } : null;
}
export const addressOf = ({ run, kind, name }) => `/runs/${run}/${kind}/${name}`;

// A new run's name. `chance`: six numbers below 36
export function runName(when = new Date(), chance = crypto.getRandomValues(new Uint8Array(6)).map((b) => b % 36)) {
  const two = (n) => String(n).padStart(2, '0'), d = when;
  return `${d.getUTCFullYear()}${two(d.getUTCMonth() + 1)}${two(d.getUTCDate())}-${two(d.getUTCHours())}${two(d.getUTCMinutes())}${two(d.getUTCSeconds())}-${[...chance].map((c) => c.toString(36)).join('')}`;
}
