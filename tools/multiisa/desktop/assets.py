#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
"""The desktop's icons and fonts in the form its programs start fastest with.

  assets.py icons ADWAITA OUT    the icon theme `Desk` from Adwaita's SVGs: OUT/<size>/<context>/<name>.svg, recoloured, and
                                 its index.theme; mkimage.sh renders each to the PNG beside it. A program then reads small
                                 PNGs and needs no SVG library (librsvg is 5 MB of code per instruction set).
  assets.py font IN.ttc OUT.ttf STYLE   one face of a font collection as a file of its own
"""
import os, re, struct, sys

SYMBOLIC, FULL = [16, 24, 32], [16, 24, 32, 48, 96]
# Contexts nothing here shows.
SKIP = {"emotes", "legacy"}
# GTK 3's names for a stock button, where Adwaita has the icon under a newer one.
ALIAS = {"application-exit": "window-close", "gtk-preferences": "emblem-system", "preferences-system": "emblem-system",
         "edit-delete": "user-trash", "dialog-ok": "object-select", "gtk-convert": "document-save-as"}


def icons(src, out):
    dirs, n = [], 0

    def put(size, context, name, svg):
        nonlocal n
        d = f"{size}/{context}"
        if d not in dirs:
            dirs.append(d)
            os.makedirs(os.path.join(out, d))
        with open(os.path.join(out, d, name + ".svg"), "w") as f:
            f.write(svg)
        n += 1

    for context in sorted(set(os.listdir(os.path.join(src, "symbolic"))) - SKIP):
        have = {f[:-13]: open(os.path.join(src, "symbolic", context, f)).read()
                for f in os.listdir(os.path.join(src, "symbolic", context)) if f.endswith("-symbolic.svg")}
        have.update({a: have[b] for a, b in ALIAS.items() if b in have and a not in have})
        for name, svg in have.items():
            paint = lambda c: re.sub(r"#(?:[0-9a-fA-F]{6}|[0-9a-fA-F]{3})\b", c, svg)
            for size in SYMBOLIC:
                # NAME.symbolic.png: red, green and blue say how much of the theme's success, warning and error colours a
                # pixel has; none of them (black) is the text's colour, with the pixel's alpha.
                put(size, context, name + "-symbolic.symbolic", paint("#000000"))
                # The same for the older programs that ask for a picture in colour.
                put(size, context, name, paint("#454a54"))
    for context in sorted(os.listdir(os.path.join(src, "scalable"))):
        for f in os.listdir(os.path.join(src, "scalable", context)):
            if f.endswith(".svg"):
                for size in FULL:
                    put(size, context, f[:-4], open(os.path.join(src, "scalable", context, f)).read())
    with open(os.path.join(out, "index.theme"), "w") as f:
        f.write("[Icon Theme]\nName=Desk\nComment=Adwaita's icons as PNG\nInherits=hicolor\nDirectories=" + ",".join(dirs) + "\n")
        for d in dirs:
            f.write(f"\n[{d}]\nSize={d.split('/')[0]}\nType=Threshold\nThreshold=3\n")
    print(f"icons: {n}")


def font(src, out, style):
    b = open(src, "rb").read()
    n = struct.unpack_from(">I", b, 8)[0]
    for base in struct.unpack_from(f">{n}I", b, 12):
        tables = [struct.unpack_from(">4sIII", b, base + 12 + 16 * i) for i in range(struct.unpack_from(">H", b, base + 4)[0])]
        at = next(o for t, _, o, _ in tables if t == b"name")
        count, strings = struct.unpack_from(">HH", b, at + 2)
        names = {}
        for i in range(count):
            plat, _, _, nid, length, off = struct.unpack_from(">6H", b, at + 6 + 12 * i)
            if plat == 3:
                names[nid] = b[at + strings + off:][:length].decode("utf-16-be")
        if f"{names.get(16, names[1])} {names.get(17, names[2])}" != style:
            continue
        # (hinting is off here, and the rest is for other programs)
        tables = [t for t in tables if t[0] not in (b"fpgm", b"prep", b"cvt ", b"DSIG", b"STAT")]
        head, body, pos = b[base:base + 4] + struct.pack(">HHHH", len(tables), 0, 0, 0), b"", 12 + 16 * len(tables)
        for t, c, o, l in tables:
            head += struct.pack(">4sIII", t, c, pos + len(body), l)
            body += b[o:o + l] + b"\0" * (-l % 4)
        with open(out, "wb") as f:
            f.write(head + body)
        print(f"{out}: {style}, {len(head) + len(body)} bytes")
        return
    sys.exit(f"{src}: no {style}")


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["icons"] and len(a) == 3:
        icons(*a[1:])
    elif a[:1] == ["font"] and len(a) == 4:
        font(*a[1:])
    else:
        sys.exit(__doc__)
