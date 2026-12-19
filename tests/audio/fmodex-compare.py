#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/audio/fmodex-compare.py <ours.wav> <fmod.wav>: fixtures/fmodex's recording through a device of ours
# (SW_AUDIO_WAV) against what FMOD Ex wrote itself with its WAV writer output (fmodoutput.wav), two runs of the same
# program on the virtual clock. In FMOD's file three places are found where the left channel starts to sound: the
# 2D sine (the first sound); the bank's sound (the first sound after 100 ms of silence on the left, which the 3D sine
# leaves silent: it plays on the right only); the sine through the reverb (after the bank's second, the first sound
# after 10 ms of silence). Each is looked for in ours, from where the last one was found: the first place where the
# same 256 frames are. From there both channels are compared sample for sample: 0.8 s of the 2D sine and of the bank,
# 0.2 s of the sine through the reverb (the program stops it at a time of its clock, which may fall in another of
# FMOD's blocks in the two runs). Prints, for each:
#   <what>: at <s> s in ours, <s> s in FMOD's; largest difference <dB> dB over <s> s, level <dB> dB
# then the level of our recording's reverb tail, 0.1 to 0.2 s and 0.4 to 0.5 s after the sine stopped:
#   the reverb's tail: <dB> dB, then <dB> dB
# A difference is relative to full scale (-180: none at all; FMOD's file has 16-bit samples, ours the mixer's floats).
import math, struct, sys

def read(path):
    d = open(path, 'rb').read(); at = 12; fmt = None
    while at + 8 <= len(d):
        cid, n = d[at:at + 4], struct.unpack('<I', d[at + 4:at + 8])[0]; body = d[at + 8:at + 8 + n]
        if cid == b'fmt ': fmt = struct.unpack('<HHIIHH', body[:16])
        if cid == b'data': break
        at += 8 + n + (n & 1)
    tag, ch, rate, _, _, bits = fmt
    s = struct.unpack(f'<{len(body) // 4}f', body[:len(body) // 4 * 4]) if bits == 32 else [v / 32768 for v in struct.unpack(f'<{len(body) // 2}h', body[:len(body) // 2 * 2])]
    return rate, s[0::ch], s[1::ch]

def onset(x, start):   # the first sample that is not silent
    for i in range(start, len(x)):
        if abs(x[i]) > 1e-6: return i
    return None

def quiet(x, start, n):   # the start of the first run of n silent samples
    run = 0
    for i in range(start, len(x)):
        run = run + 1 if abs(x[i]) <= 1e-6 else 0
        if run == n: return i - n + 1
    return None

def same(a, i, b, j, n):
    return all(abs(a[1][i + k] - b[1][j + k]) <= 1e-6 and abs(a[2][i + k] - b[2][j + k]) <= 1e-6 for k in range(n))

def find(a, start, b, j):   # the first place from start where a holds b's 256 frames from j
    for i in range(start, len(a[1]) - 256):
        if abs(a[1][i] - b[1][j]) <= 1e-6 and same(a, i, b, j, 256): return i
    return None

def db(v): return 20 * math.log10(v) if v > 1e-9 else -180
def rms(L, R, a, z): return math.sqrt(sum(L[k] ** 2 + R[k] ** 2 for k in range(a, z)) / (2 * (z - a))) if z > a else 0

a, b = read(sys.argv[1]), read(sys.argv[2])
rate = a[0]; i = j = 0
# what, the silence before it in FMOD's file (ms), where to look for the next (s after this one), how much to compare (s)
for what, quiet_ms, after, length in (('the 2D sine', 0, 0.5, 0.8), ("the bank's sound", 100, 0.9, 0.8), ('the sine through the reverb', 10, 0, 0.2)):
    q = quiet(b[1], j, rate * quiet_ms // 1000) if quiet_ms else j
    j = None if q is None else onset(b[1], q)
    i = None if j is None else find(a, i, b, j)
    if i is None: print(f"{what}: not found in {'ours' if j is not None else 'FMOD' + chr(39) + 's'}"); sys.exit(1)
    m = min(int(length * rate), len(a[1]) - i, len(b[1]) - j)
    worst = max(max(abs(a[1][i + k] - b[1][j + k]), abs(a[2][i + k] - b[2][j + k])) for k in range(m))
    print(f"{what}: at {i / rate:.3f} s in ours, {j / rate:.3f} s in FMOD's; largest difference {db(worst):.0f} dB over {m / rate:.2f} s, level {db(rms(a[1], a[2], i, i + m)):.1f} dB")
    start = i; i += int(after * rate); j += int(after * rate)
stop = start + rate // 4   # the sine played 0.25 s
early, late = (db(rms(a[1], a[2], stop + int(t * rate), min(len(a[1]), stop + int((t + 0.1) * rate)))) for t in (0.1, 0.4))
print(f"the reverb's tail: {early:.1f} dB, then {late:.1f} dB")
