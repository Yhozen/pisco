// SPDX-License-Identifier: GPL-2.0-or-later
// What a debug run's launcher says of the computer beside what the recorder has (docs/debug-runs.md): whether it runs on its
// battery, which is another machine for a benchmark, and what an NVIDIA card says of itself. Each is asked of the system's own
// tool, and is null when that is not there or does not answer in time. Nothing here names the computer or its person.
import { execFile } from 'node:child_process'; import fs from 'node:fs';

const ask = (program, args, within = 5000) => new Promise((go) => { try { execFile(program, args, { timeout: within, windowsHide: true }, (e, out) => go(e ? null : String(out))); } catch { go(null); } });

// { source: 'ac' | 'battery', percent } or null. `system`: process.platform; `asked`: what runs a tool (for the test)
export async function power(system = process.platform, asked = ask) {
  if (system === 'darwin') {
    const t = await asked('pmset', ['-g', 'batt']), m = t && /drawing from '([^']+)'/.exec(t); if (!m) return null;
    return { source: /battery/i.test(m[1]) ? 'battery' : 'ac', percent: Number(/(\d+)%/.exec(t)?.[1] ?? NaN) || null };
  }
  if (system === 'win32') {
    // (BatteryStatus 2: on its charger; a computer without a battery has no line)
    const t = await asked('powershell', ['-NoProfile', '-NonInteractive', '-Command', 'Get-CimInstance Win32_Battery | ForEach-Object { "$($_.BatteryStatus) $($_.EstimatedChargeRemaining)" }'], 15000);
    if (t === null) return null; const m = /^(\d+) (\d+)/m.exec(t); return m ? { source: m[1] === '2' ? 'ac' : 'battery', percent: Number(m[2]) } : { source: 'ac', percent: null };
  }
  if (system === 'linux') {
    try {
      const dir = '/sys/class/power_supply', read = (n, f) => { try { return fs.readFileSync(`${dir}/${n}/${f}`, 'utf8').trim(); } catch { return null; } }, all = fs.readdirSync(dir);
      const battery = all.find((n) => read(n, 'type') === 'Battery'), mains = all.filter((n) => read(n, 'type') === 'Mains'); if (!battery) return mains.length ? { source: 'ac', percent: null } : null;
      return { source: mains.some((n) => read(n, 'online') === '1') || read(battery, 'status') !== 'Discharging' ? 'ac' : 'battery', percent: Number(read(battery, 'capacity')) || null };
    } catch { return null; }
  }
  return null;
}
// An NVIDIA card's name, driver, watts and degrees now; null without one
export async function nvidia(asked = ask) {
  const t = await asked('nvidia-smi', ['--query-gpu=name,driver_version,power.draw,temperature.gpu', '--format=csv,noheader,nounits']); if (!t) return null;
  const [name, driver, watts, degrees] = t.split('\n')[0].split(',').map((x) => x.trim()), n = (x) => (Number.isFinite(Number(x)) ? Number(x) : null);
  return name ? { name, driver, watts: n(watts), degrees: n(degrees) } : null;
}
export const machine = async () => { const [p, g] = await Promise.all([power(), nvidia()]); return { power: p, ...(g ? { nvidia: g } : {}) }; };
