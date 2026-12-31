// SPDX-License-Identifier: GPL-2.0-or-later
// What a debug run's launcher says of the computer beside what the recorder has (docs/debug-runs.md): whether it runs on its
// battery, which is another machine for a benchmark, and what an NVIDIA card says of itself. Each is asked of the system's own
// tool, and is null when that is not there or does not answer in time. Nothing here names the computer or its person.
import { execFile } from 'node:child_process'; import fs from 'node:fs';

// (each by its whole path where the system has one place for it: Windows looks for a program by its name in the current
// folder first, which may be a game's)
const windows = (name) => `${process.env.SystemRoot || 'C:\\Windows'}\\System32\\${name}`;
const ask = (program, args, within = 5000) => new Promise((go) => { try { execFile(program, args, { timeout: within, windowsHide: true }, (e, out) => go(e ? null : String(out))); } catch { go(null); } });

// { source: 'ac' | 'battery', percent } or null. `system`: process.platform; `asked`: what runs a tool, `dir`: where a Linux
// lists what powers it (both for the test)
export async function power(system = process.platform, asked = ask, dir = '/sys/class/power_supply') {
  if (system === 'darwin') {
    const t = await asked('/usr/bin/pmset', ['-g', 'batt']), m = t && /drawing from '([^']+)'/.exec(t); if (!m) return null;
    return { source: /battery/i.test(m[1]) ? 'battery' : 'ac', percent: Number(/(\d+)%/.exec(t)?.[1] ?? NaN) || null };
  }
  if (system === 'win32') {
    // (BatteryStatus 2, 3 and 6 to 9: on its charger, charging or full; a computer without a battery has no line)
    const t = await asked(windows('WindowsPowerShell\\v1.0\\powershell.exe'), ['-NoProfile', '-NonInteractive', '-Command', 'Get-CimInstance Win32_Battery | ForEach-Object { "$($_.BatteryStatus) $($_.EstimatedChargeRemaining)" }'], 15000);
    if (t === null) return null; const m = /^(\d+) (\d+)/m.exec(t); return m ? { source: ['2', '3', '6', '7', '8', '9'].includes(m[1]) ? 'ac' : 'battery', percent: Number(m[2]) } : { source: 'ac', percent: null };
  }
  if (system === 'linux') {
    try {
      const read = (n, f) => { try { return fs.readFileSync(`${dir}/${n}/${f}`, 'utf8').trim(); } catch { return null; } }, all = fs.readdirSync(dir);
      // (a battery of the computer's, not of a mouse)
      const battery = all.find((n) => read(n, 'type') === 'Battery' && read(n, 'scope') !== 'Device'), mains = all.filter((n) => read(n, 'type') === 'Mains'); if (!battery) return mains.length ? { source: 'ac', percent: null } : null;
      return { source: mains.some((n) => read(n, 'online') === '1') || read(battery, 'status') !== 'Discharging' ? 'ac' : 'battery', percent: Number(read(battery, 'capacity')) || null };
    } catch { return null; }
  }
  return null;
}
// An NVIDIA card's name, driver, watts and degrees now; null without one
export async function nvidia(asked = ask, system = process.platform) {
  const t = await asked(system === 'win32' ? windows('nvidia-smi.exe') : 'nvidia-smi', ['--query-gpu=name,driver_version,power.draw,temperature.gpu', '--format=csv,noheader,nounits']); if (!t) return null;
  const [name, driver, watts, degrees] = t.split('\n')[0].split(',').map((x) => x.trim()), n = (x) => (Number.isFinite(Number(x)) ? Number(x) : null);
  return name ? { name, driver, watts: n(watts), degrees: n(degrees) } : null;
}
export const machine = async () => { const [p, g] = await Promise.all([power(), nvidia()]); return { power: p, ...(g ? { nvidia: g } : {}) }; };
