#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/audio/tones.py <recording.wav> [from s] [to s]: the steady tones in a recording (SW_AUDIO_WAV's: 32-bit float
# or 16-bit PCM, stereo), one line each:
#   <start> <end> s: <Hz> Hz, left <dB> dB, right <dB> dB, worst step <dB> dB
# A tone is a run of 10 ms blocks louder than -50 dB whose frequency (from the zero crossings of the louder channel)
# stays within 1 % of the run's first block. "Worst step" is the largest departure of a sample from what a pure sine
# of that frequency predicts from the two before it (x[n] - 2 cos(w) x[n-1] + x[n-2]), relative to the tone's peak:
# a gap or a jump in the tone (a buffer played twice, a block left out) shows there, at about -20 dB or louder, where
# a clean tone stays below -60 dB. Times are rounded to 10 ms, frequencies to 1 Hz.
import math, struct, sys

def read(path):
    d = open(path, 'rb').read(); at = 12; fmt = None
    while at + 8 <= len(d):
        cid, n = d[at:at + 4], struct.unpack('<I', d[at + 4:at + 8])[0]; body = d[at + 8:at + 8 + n]
        if cid == b'fmt ': fmt = struct.unpack('<HHIIHH', body[:16])
        if cid == b'data': break
        at += 8 + n + (n & 1)
    tag, ch, rate, _, _, bits = fmt
    if (tag, bits) in ((3, 32), (0xFFFE, 32)): s = struct.unpack(f'<{len(body) // 4}f', body[:len(body) // 4 * 4])
    elif bits == 16: s = [v / 32768 for v in struct.unpack(f'<{len(body) // 2}h', body[:len(body) // 2 * 2])]
    else: sys.exit(f'{path}: format {tag}, {bits} bits: not read here')
    return rate, [s[i::ch] for i in range(ch)] if ch > 1 else [s, s]

def crossings(x):   # the upward zero crossings, at fractional sample positions
    return [i - 1 + x[i - 1] / (x[i - 1] - x[i]) for i in range(1, len(x)) if x[i - 1] < 0 <= x[i]]

def freq(x, rate):
    c = crossings(x)
    return (len(c) - 1) * rate / (c[-1] - c[0]) if len(c) > 2 else 0

def db(v): return 20 * math.log10(v) if v > 1e-9 else -180

def main():
    rate, (L, R) = read(sys.argv[1])
    lo = int(float(sys.argv[2]) * rate) if len(sys.argv) > 2 else 0
    hi = int(float(sys.argv[3]) * rate) if len(sys.argv) > 3 else len(L)
    B = rate // 100; runs = []; cur = None
    for b in range(lo // B, hi // B):
        l, r = L[b * B:(b + 1) * B], R[b * B:(b + 1) * B]
        el, er = sum(v * v for v in l) / B, sum(v * v for v in r) / B
        x = l if el >= er else r
        f = freq(x, rate) if db(math.sqrt(max(el, er))) > -50 else 0
        if cur and f and abs(f - cur[2]) <= cur[2] / 100 and b == cur[1]: cur[1] = b + 1; continue
        if cur: runs.append(cur)
        cur = [b, b + 1, f] if f else None
    if cur: runs.append(cur)
    for b0, b1, _ in runs:
        if b1 - b0 < 3: continue   # shorter than 30 ms: a tone's edge
        a, z = b0 * B, b1 * B
        l, r = L[a:z], R[a:z]
        el, er = sum(v * v for v in l) / len(l), sum(v * v for v in r) / len(r)
        x = l if el >= er else r
        f = freq(x, rate); k = 2 * math.cos(2 * math.pi * f / rate); peak = max(abs(v) for v in x)
        # the first and last block hold the tone's edges: the steps inside them are not the tone's
        worst = max(abs(x[i] - k * x[i - 1] + x[i - 2]) for i in range(B + 2, len(x) - B)) if len(x) > 2 * B + 2 else 0
        print(f'{a / rate:.2f} {z / rate:.2f} s: {f:.0f} Hz, left {db(math.sqrt(el)):.1f} dB, right {db(math.sqrt(er)):.1f} dB, worst step {db(worst / peak):.0f} dB')

main()
