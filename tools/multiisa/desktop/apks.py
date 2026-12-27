#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
"""The desktop's guest programs: Alpine's own packages, unpacked into one root per instruction set.

  apks.py lock CACHE            resolve PACKAGES for every ISA from Alpine's indexes and write apks.lock
  apks.py unpack CACHE ROOTS    fetch what apks.lock names (checked by SHA-256) and unpack it: ROOTS/<isa>/, ROOTS/tools/

Package scripts are not run: mkimage.sh does what the ones needed would do (caches of loaders, schemas, MIME types).
The three ISAs must resolve to the same packages and versions: the roots then share every file that is the same.
"""
import concurrent.futures as cf, hashlib, os, re, shutil, subprocess, sys, tarfile, threading, urllib.request

CDN = "https://dl-cdn.alpinelinux.org/alpine"
RELEASE = "v3.24"
ISAS = ["x86_64", "aarch64", "riscv64"]
REPOS = ["main", "community"]
PACKAGES = """alpine-baselayout busybox busybox-binsh musl musl-utils
foot mousepad pcmanfm galculator gpicview htop wl-clipboard mimalloc2-insecure
adwaita-icon-theme hicolor-icon-theme font-inter font-jetbrains-mono shared-mime-info desktop-file-utils gtk-update-icon-cache
wayland-libs-client libxkbcommon""".split()
# From an older release: the last gdk-pixbuf with its image loaders built in, and the librsvg with a loader for it.
# 3.24's gives every image to glycin, a sandboxed process of its own per format, a second or more per start under kwemu.
OLDER = {"gdk-pixbuf": "v3.22", "librsvg": "v3.22"}
# Asked for by gtk+3.0 and of no use with those two.
LEAVE = {"glycin-svg", "glycin-loaders"}
# What mkimage.sh runs and the image does not have: a root of its own, `tools`, of x86_64 programs.
TOOLS = "busybox busybox-binsh musl rsvg-convert".split()
here = os.path.dirname(os.path.abspath(__file__))
LOCK = os.path.join(here, "apks.lock")


def fetch(url, path, sha=None):
    if not (os.path.exists(path) and (sha is None or hashlib.sha256(open(path, "rb").read()).hexdigest() == sha)):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        data = urllib.request.urlopen(url, timeout=60).read()
        got = hashlib.sha256(data).hexdigest()
        if sha and got != sha:
            sys.exit(f"{url}: sha256 {got}, apks.lock says {sha}")
        part = f"{path}.{threading.get_ident()}.part"
        with open(part, "wb") as f:
            f.write(data)
        os.replace(part, path)
    return path


def where(cache, isa, repo, p, v):
    arch = "x86_64" if isa == "tools" else isa
    return f"{CDN}/{repo}/{arch}/{p}-{v}.apk", os.path.join(cache, arch, f"{p}-{v}.apk")


def index(isa, cache, release):
    pkgs, prov = {}, {}
    for repo in REPOS:
        p = os.path.join(cache, "index", release, isa, repo + ".tar.gz")
        if os.path.exists(p):
            os.remove(p)
        with tarfile.open(fetch(f"{CDN}/{release}/{repo}/{isa}/APKINDEX.tar.gz", p)) as t:
            text = t.extractfile("APKINDEX").read().decode()
        for block in text.split("\n\n"):
            e = {l[0]: l[2:] for l in block.splitlines() if l}
            if "P" not in e:
                continue
            e["repo"] = f"{release}/{repo}"
            pkgs.setdefault(e["P"], e)
            for x in e.get("p", "").split():
                prov.setdefault(re.split("[=<>~]", x)[0], []).append(e["P"])
    return pkgs, prov


def resolve(isa, cache, packages=PACKAGES, older=OLDER):
    pkgs, prov = index(isa, cache, RELEASE)
    for name, release in older.items():
        pkgs[name] = index(isa, cache, release)[0][name]
    seen = {}

    def add(name, why):
        name = re.split("[=<>~]", name)[0]
        if name.startswith("!") or name in seen or name in LEAVE:
            return
        if name not in pkgs:
            c = prov.get(name)
            if not c:
                sys.exit(f"{isa}: nothing provides {name} ({why})")
            if any(x in seen for x in c):
                return
            name = max(c, key=lambda x: (int(pkgs[x].get("k", "0")), -len(x)))
            if name in seen:
                return
        seen[name] = pkgs[name]
        for d in pkgs[name].get("D", "").split():
            add(d, name)

    for w in packages:
        add(w, "PACKAGES")
    return seen


def lock(cache):
    sets = {isa: resolve(isa, cache) for isa in ISAS}
    vers = {isa: {(p, e["V"]) for p, e in s.items()} for isa, s in sets.items()}
    for isa in ISAS[1:]:
        if vers[isa] != vers[ISAS[0]]:
            print(f"note: {isa} differs from {ISAS[0]}: {sorted(vers[isa] ^ vers[ISAS[0]])}", file=sys.stderr)
    sets["tools"] = resolve("x86_64", cache, TOOLS, {})
    rows = [(isa, e["repo"], p, e["V"]) for isa, s in sets.items() for p, e in sorted(s.items())]

    def one(r):
        isa, repo, p, v = r
        f = fetch(*where(cache, isa, repo, p, v))
        return *r, hashlib.sha256(open(f, "rb").read()).hexdigest()

    with cf.ThreadPoolExecutor(16) as ex:
        rows = list(ex.map(one, rows))
    with open(LOCK, "w") as f:
        f.write("# SPDX-" "License-Identifier: GPL-2.0-or-later\n# Written by apks.py lock: ISA, repository, package, version, SHA-256 "
                "(Alpine).\n# Alpine's CDN drops a revision when it has a newer one: then lock again.\n")
        f.writelines(" ".join(r) + "\n" for r in rows)
    print(f"{LOCK}: {len(rows)} packages")


def unpack(cache, roots):
    rows = [l.split() for l in open(LOCK) if l.strip() and not l.startswith("#")]
    with cf.ThreadPoolExecutor(16) as ex:
        files = list(ex.map(lambda r: (r[0], fetch(*where(cache, *r[:4]), r[4])), rows))
    def one(isa):
        root = os.path.join(roots, isa)
        shutil.rmtree(root, ignore_errors=True)
        os.makedirs(root)
        for i, f in files:
            if i == isa:
                # An apk is gzipped tar segments one after the other (signature, control, data); its own files start with a dot.
                subprocess.run(["tar", "-xzf", f, "-C", root, "--no-same-owner", "--warning=no-unknown-keyword",
                                "--exclude=.PKGINFO", "--exclude=.SIGN.*", "--exclude=.pre-*", "--exclude=.post-*", "--exclude=.trigger"], check=True)

    with cf.ThreadPoolExecutor(4) as ex:
        list(ex.map(one, [*ISAS, "tools"]))


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["lock"] and len(a) == 2:
        lock(a[1])
    elif a[:1] == ["unpack"] and len(a) == 3:
        unpack(a[1], a[2])
    else:
        sys.exit(__doc__)
