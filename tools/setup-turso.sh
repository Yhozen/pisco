#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# setup-turso.sh: a Turso sync server on this machine (docs/research/state-sync.md), for a machine's state file without
# Turso's cloud: tursodb, Turso's own CLI (MIT), whose --sync-server speaks the protocol @tursodatabase/sync and
# sync-wasm use (/v2/pipeline to push, /pull-updates to pull). Its release binary, pinned and checked, into
# out/tools/tursodb. That binary asks for glibc 2.35 for one function, hypot (2.35 gave it a new version; the old one,
# GLIBC_2.2.5, is the same function): on an older glibc (Amazon Linux 2023 has 2.34) its version need is rewritten to
# the old one. Then:
#   out/tools/tursodb --sync-server 127.0.0.1:8080 out/states/remote.db      # one database; no auth token
#   SW_STATE=a.db SW_STATE_URL=http://127.0.0.1:8080 target/release/pisco run out/images/linux
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$root/out/tools; mkdir -p "$out"
version=0.8.4; sum=8d30a4eb1b9f1d674067cbc13c9f30c33b5448488f1a90e55deafb1c5525793b
[ -x "$out/tursodb" ] && "$out/tursodb" --version 2>/dev/null | grep -q "Turso $version" && { echo "out/tools/tursodb: $("$out/tursodb" --version)"; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "setup-turso.sh: only x86-64 Linux is pinned here"; exit 1; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
curl -fsSL -o "$tmp/t.tar.xz" "https://github.com/tursodatabase/turso/releases/download/v$version/turso_cli-x86_64-unknown-linux-gnu.tar.xz"
echo "$sum  $tmp/t.tar.xz" | sha256sum -c --quiet
mkdir "$tmp/x"; tar -xJf "$tmp/t.tar.xz" -C "$tmp/x"; bin=$(find "$tmp/x" -name tursodb -type f)
if ! "$bin" --version > /dev/null 2>&1; then
  # the version need GLIBC_2.35 of libm.so.6 (hypot's) made GLIBC_2.2.5's: its vernaux entry's hash and name
  python3 -I - "$bin" <<'EOF'
import struct, sys
p = sys.argv[1]; b = bytearray(open(p, 'rb').read())
shoff, = struct.unpack_from('<Q', b, 0x28); shentsize, shnum = struct.unpack_from('<HH', b, 0x3a)
secs = [struct.unpack_from('<IIQQQQIIQQ', b, shoff + i * shentsize) for i in range(shnum)]
need = next(s for s in secs if s[1] == 0x6ffffffe); strtab = secs[need[6]][4]   # SHT_GNU_verneed, its .dynstr
name = lambda off: b[strtab + off: b.index(0, strtab + off)].decode()
at, done = need[4], 0
while True:
    _, cnt, file, aux, nxt = struct.unpack_from('<HHIII', b, at)
    if name(file) == 'libm.so.6':
        entries, a = [], at + aux
        for _ in range(cnt):
            h, _, _, nm, an = struct.unpack_from('<IHHII', b, a); entries.append((a, h, nm, name(nm))); a += an
        old = next(e for e in entries if e[3] == 'GLIBC_2.2.5')
        for e in entries:
            if e[3] == 'GLIBC_2.35': struct.pack_into('<I', b, e[0], old[1]); struct.pack_into('<I', b, e[0] + 8, old[2]); done += 1
    if not nxt: break
    at += nxt
if not done: sys.exit('no GLIBC_2.35 need of libm.so.6 to rewrite')
open(p, 'wb').write(b)
EOF
fi
install -m 755 "$bin" "$out/tursodb"
echo "out/tools/tursodb: $("$out/tursodb" --version)"
