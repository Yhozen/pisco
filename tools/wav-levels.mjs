// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/wav-levels.mjs <wav>...: a recording's levels second by second (16-bit PCM, as the oracle records, or
// 32-bit float, as SW_AUDIO_WAV writes): its length, the second its sound starts, the RMS of each second from
// there (least, most, mean, in dB below full scale), the peak, how far the two channels differ, and the first 120
// seconds one by one. For a sound with no event to align by (an ambience), the levels are what compares.
import fs from 'node:fs';
for (const file of process.argv.slice(2)) {
const b = fs.readFileSync(file); let p = 12, fmt = null, data = null;
while (p + 8 <= b.length) { const id = b.toString('latin1', p, p + 4), n = b.readUInt32LE(p + 4); if (id === 'fmt ') fmt = { tag: b.readUInt16LE(p + 8), ch: b.readUInt16LE(p + 10), rate: b.readUInt32LE(p + 12), bits: b.readUInt16LE(p + 22) }; if (id === 'data') { data = b.subarray(p + 8, Math.min(b.length, p + 8 + (n || b.length))); break; } p += 8 + n + (n & 1); }
if (!data) data = b.subarray(44);
const bytes = fmt.bits / 8, frames = Math.floor(data.length / bytes / fmt.ch), get = fmt.tag === 3 ? (i) => data.readFloatLE(i * 4) : (i) => data.readInt16LE(i * 2) / 32768;
const db = (x) => (x > 0 ? 20 * Math.log10(x) : -Infinity), secs = [], per = fmt.rate; let peak = 0, diff = 0, all = 0;
for (let s = 0; s * per < frames; s++) { let sum = 0, n = 0; for (let i = s * per; i < Math.min(frames, (s + 1) * per); i++) { const l = get(i * fmt.ch), r = fmt.ch > 1 ? get(i * fmt.ch + 1) : l; sum += (l * l + r * r) / 2; n++; peak = Math.max(peak, Math.abs(l), Math.abs(r)); diff = Math.max(diff, Math.abs(l - r)); } secs.push(Math.sqrt(sum / n)); all += sum; }
const first = secs.findIndex((x) => db(x) > -60), on = first < 0 ? [] : secs.slice(first), dbs = on.map(db).filter(Number.isFinite), silent = on.filter((x) => db(x) <= -60).length;
console.log(`${file}: ${fmt.ch} channels, ${fmt.rate} Hz, ${fmt.bits} bits${fmt.tag === 3 ? ' float' : ''}, ${(frames / fmt.rate).toFixed(1)} s; sound from second ${first}`);
if (dbs.length) console.log(`from there: ${on.length} s, ${silent} silent; a second's RMS ${Math.min(...dbs).toFixed(1)} to ${Math.max(...dbs).toFixed(1)} dB, mean ${(dbs.reduce((a, c) => a + c, 0) / dbs.length).toFixed(1)} dB; peak ${db(peak).toFixed(1)} dB; left and right differ by at most ${diff.toFixed(4)}`);
console.log('seconds (dB): ' + secs.slice(0, 120).map((x) => (Number.isFinite(db(x)) ? db(x).toFixed(0) : '-')).join(' '));
}
