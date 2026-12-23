// SPDX-License-Identifier: GPL-2.0-or-later
// The zone this computer is in, as the TZ rule of POSIX the runtime reads (SW_TZ, docs/spec/platforms/windows.md, Local
// time): "STD-1DST-2,M3.5.0/2:00,M10.5.0/3:00" for one hour east of UTC with a summer time, "STD-9" for nine hours east without.
// JavaScript tells only the offset at a moment, so the year's changes are looked for: the year of `now`. A year with
// more or fewer than two changes gets the offset of `now` alone. '' is UTC all year.
const DAY = 86400000;
const hm = (min) => `${min < 0 ? '-' : ''}${Math.floor(Math.abs(min) / 60)}${Math.abs(min) % 60 ? `:${String(Math.abs(min) % 60).padStart(2, '0')}` : ''}`;
export function zoneRule(now = new Date(), offsetAt = (ms) => new Date(ms).getTimezoneOffset()) {
  const year = now.getUTCFullYear(), changes = [];
  for (let t = Date.UTC(year, 0, 1); t < Date.UTC(year + 1, 0, 1); t += DAY) {
    if (offsetAt(t) === offsetAt(t + DAY)) continue;
    let a = t, b = t + DAY; while (b - a > 1000) { const m = a + Math.floor((b - a) / 2000) * 1000; if (offsetAt(m) === offsetAt(a)) a = m; else b = m; }
    changes.push({ at: b, from: offsetAt(a), to: offsetAt(b) });
  }
  if (changes.length !== 2 || changes[0].from !== changes[1].to || changes[0].to !== changes[1].from) { const o = offsetAt(now.getTime()); return o ? `STD${hm(o)}` : ''; }
  // a change as "month.week.day of the week/time", by the clocks before it: week 5 is the last one
  const rule = ({ at, from }) => {
    const d = new Date(at - from * 60000), day = d.getUTCDate(), last = new Date(Date.UTC(year, d.getUTCMonth() + 1, 0)).getUTCDate();
    return `M${d.getUTCMonth() + 1}.${day + 7 > last ? 5 : Math.ceil(day / 7)}.${d.getUTCDay()}/${d.getUTCHours()}:${String(d.getUTCMinutes()).padStart(2, '0')}`;
  };
  const start = changes[0].to < changes[0].from ? changes[0] : changes[1], end = start === changes[0] ? changes[1] : changes[0];   // (an offset is minutes west: the smaller one is the summer's)
  return `STD${hm(start.from)}DST${hm(start.to)},${rule(start)},${rule(end)}`;
}
