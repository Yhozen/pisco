#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/oracle-atari800/setup.sh: the Atari 800XL platform's oracle, the atari800 emulator 5.2.0 built as a library
# (libatari800, from its source, checked by sha256), and harness.c linked against it, in ~/tools/atari800 (A800_DIR).
# Needs cc, make, zlib and libpng's headers.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
D=${A800_DIR:-$HOME/tools/atari800}; V=atari800-5.2.0
SHA=3874d02b89d83c8089f75391a4c91ecb4e94001da2020c2617be088eba1f461f
if [ ! -f "$D/$V/src/libatari800.a" ]; then
  mkdir -p "$D"; tmp=$(mktemp -d "$D/.fetch.XXXXXX")
  curl -fsSL -o "$tmp/src.tgz" "https://github.com/atari800/atari800/releases/download/ATARI800_5_2_0/$V-src.tgz"
  echo "$SHA  $tmp/src.tgz" | sha256sum -c --quiet
  tar -xzf "$tmp/src.tgz" -C "$tmp"; rm -rf "$D/$V"; mv "$tmp/$V" "$D/$V"; rm -rf "$tmp"
  (cd "$D/$V" && ./configure -q --target=libatari800 > /dev/null && make -s -j "$(nproc 2>/dev/null || sysctl -n hw.ncpu)" > /dev/null)
fi
[ "$D/harness" -nt "$here/harness.c" ] || cc -O1 -I"$D/$V/src/libatari800" "$here/harness.c" "$D/$V/src/libatari800.a" -lm -lz -lpng -o "$D/harness"
echo "atari800 in $D: $D/harness"
