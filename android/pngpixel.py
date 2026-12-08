# SPDX-License-Identifier: GPL-2.0-or-later
"""Prints the RGBA of pixels in a PNG the native host backend wrote (8-bit RGBA, one IDAT, filter 0 rows):
pngpixel.py FILE X,Y [X,Y...]"""
import struct
import sys
import zlib


def read(path):
    d = open(path, "rb").read()
    i, idat, w, h = 8, b"", 0, 0
    while i < len(d):
        n, t = struct.unpack(">I4s", d[i:i + 8])
        body = d[i + 8:i + 8 + n]
        if t == b"IHDR":
            w, h = struct.unpack(">II", body[:8])
        elif t == b"IDAT":
            idat += body
        i += 12 + n
    return w, h, zlib.decompress(idat)


def main():
    w, h, raw = read(sys.argv[1])
    out = []
    for xy in sys.argv[2:]:
        x, y = (int(v) for v in xy.split(","))
        o = y * (1 + w * 4) + 1 + x * 4
        out.append("%d,%d,%d,%d" % tuple(raw[o:o + 4]))
    print(" ".join(out))


if __name__ == "__main__":
    main()
