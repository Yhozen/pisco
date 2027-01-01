#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The picture the Pictures program opens: ridges at dusk, drawn here (nothing to download, nobody's photo).
#   picture.py out.png [width height]
import math, struct, sys, zlib
out, W, H = sys.argv[1], *(map(int, sys.argv[2:4]) if len(sys.argv) > 3 else (800, 500))
mix = lambda a, b, t: tuple(x + (y - x) * t for x, y in zip(a, b))
sky = [(0, (38, 48, 92)), (.35, (124, 92, 142)), (.58, (238, 146, 118)), (.75, (255, 208, 150)), (1, (255, 226, 178))]
def at(t):
    for (p, a), (q, b) in zip(sky, sky[1:]):
        if t <= q: return mix(a, b, (t - p) / (q - p))
    return sky[-1][1]
ridges = []
for i in range(6):
    s, base, amp = 1.7 + i * .9, .50 + i * .085, .11 - i * .008
    ridges.append([H * (base - amp * (.5 * math.sin(x / W * 3.1 * s + i * 2.4) + .3 * math.sin(x / W * 7.3 * s + i) + .13 * math.sin(x / W * 19 * s + i * 5) + .05 * math.sin(x / W * 53 * s))) for x in range(W)])
shade = [mix((214, 140, 140), (24, 28, 52), (i / 5) ** .8) for i in range(6)]
sx, sy, sr = W * .68, H * .40, H * .055
rows = bytearray()
for y in range(H):
    rows.append(0)
    s = at(y / H / .62 if y / H < .62 else 1)
    for x in range(W):
        d = math.hypot(x - sx, y - sy)
        c = mix(s, (255, 240, 205), max(0, min(1, sr - d + .5)) or .55 * math.exp(-d / (H * .16)))
        for i, r in enumerate(ridges):
            k = y - r[x]
            if k > 0:
                # haze gathers at a ridge's foot
                f = mix(shade[i], mix(shade[i], (255, 190, 160), .45), min(1, k / (H * .16)) * (1 - i / 6))
                c = mix(c, f, min(1, k))
        rows += bytes(int(v + .5) for v in c)
chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))
