# SPDX-License-Identifier: GPL-2.0-or-later
"""compare.py <oracle dir> <frames.rgba>: how close an Atari 800XL run's pictures (SW_DUMP_RAW: 384x240 RGBA a frame, the
runtime's palette) are to the oracle's (oracle.py: 384x240 colour bytes a frame), frame by frame.

The runtime's palette is its own, so each of its colours is taken as the colour byte it most often stands on in the
oracle's frames; then a frame is the oracle's when every pixel of its visible 336x240 is. Prints how many frames are,
and how many pixels differ in the others. It measures; it does not fail.
"""
import sys
from collections import Counter, defaultdict
from pathlib import Path

W, H, X0, VW = 384, 240, 24, 336


def main():
    ref = (Path(sys.argv[1]) / "frames.raw").read_bytes()
    ours = Path(sys.argv[2]).read_bytes()
    n = min(len(ref) // (W * H), len(ours) // (W * H * 4))
    frame = lambda f: [(ref[f * W * H + y * W + x], ours[(f * W * H + y * W + x) * 4:(f * W * H + y * W + x) * 4 + 3]) for y in range(H) for x in range(X0, X0 + VW)]
    votes = defaultdict(Counter)
    for f in range(0, n, max(1, n // 40)):
        for c, rgb in frame(f):
            votes[rgb][c] += 1
    byte = {rgb: v.most_common(1)[0][0] for rgb, v in votes.items()}
    diffs = []
    for f in range(n):
        diffs.append(sum(1 for c, rgb in frame(f) if byte.get(rgb, -1) != c))
    same = sum(1 for d in diffs if d == 0)
    diffs.sort()
    print(f"{same} of {n} frames the oracle's; pixels that differ in a frame: median {diffs[n // 2]}, most {diffs[-1]} (of {VW * H})")


if __name__ == "__main__":
    main()
