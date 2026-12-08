#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# stdcall-sizes.sh < names: for each "dll!name" line on stdin, prints "dll!name bytes" when the 32-bit import
# library of that DLL knows the function: the bytes of arguments a stdcall function removes from the stack
# (`_Name@12` -> 12), or 0 for a cdecl one (`_name`). A name that carries its own decoration (`_Name@12`,
# as fmod.dll exports them) needs no library. The C runtime's DLLs export only cdecl functions besides their C++
# ones (`?name@@...`): a plain name the library lacks (mingw keeps ldexp and others in its own static library) is
# cdecl too. Names nothing knows are left out: the runtime stops if one is called.
# The libraries are llvm-mingw's (MINGW); what each DLL exports is cached in out/apis/i686/. A kit has them all
# already, in apis/i686/ (made by `stdcall-sizes.sh --all <folder>` when the kit is made: packaging/kit.toml), and
# needs no llvm-mingw. Anywhere else, a DLL not cached yet and no llvm-mingw is an error, said on stderr.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
exports() { "$MINGW/bin/llvm-nm" "$1" 2>/dev/null | awk '$2 == "T" && $3 !~ /^__imp_/ {s = substr($3, 2); n = split(s, p, "@"); print p[1], (n > 1 ? p[2] : 0)}' | LC_ALL=C sort -u; }
if [ "${1:-}" = --all ]; then   # every import library's table, into $2
  [ -d "$MINGW/i686-w64-mingw32/lib" ] || { echo "stdcall-sizes.sh: no llvm-mingw in MINGW=$MINGW" >&2; exit 1; }
  mkdir -p "$2"; for lib in "$MINGW"/i686-w64-mingw32/lib/lib*.a; do n=${lib##*/lib}; n=${n%.a}; exports "$lib" > "$2/$n.dll"; [ -s "$2/$n.dll" ] || rm "$2/$n.dll"; done
  exit 0
fi
if [ -d "$root/apis/i686" ]; then cache=$root/apis/i686; kit=1; else cache=$root/out/apis/i686; kit=; mkdir -p "$cache"; fi
names=$(mktemp); trap 'rm -f "$names"' EXIT; sort -u > "$names"
for dll in $(cut -d! -f1 "$names" | sort -u); do
  lib=$MINGW/i686-w64-mingw32/lib/lib${dll%.dll}.a
  # not cached yet (or cached empty, by a build before this check, though the library is there): read from the library.
  # Without llvm-mingw this stops: a table left empty would build an app that does not know what its imports
  # remove from the stack, and stops at its first call (the hello32 image published with pisco 0.2.0 was built so)
  if [ -z "$kit" ] && { [ ! -f "$cache/$dll" ] || { [ ! -s "$cache/$dll" ] && [ -f "$lib" ]; }; }; then
    [ -d "$MINGW/i686-w64-mingw32/lib" ] || { echo "stdcall-sizes.sh: no llvm-mingw in MINGW=$MINGW (tools/setup-toolchain.sh mingw): a 32-bit app's imports need its import libraries, to know what each removes from the stack" >&2; exit 1; }
    if [ -f "$lib" ]; then exports "$lib" > "$cache/$dll.tmp$$"; mv "$cache/$dll.tmp$$" "$cache/$dll"; else : > "$cache/$dll"; fi
  fi
  tbl=$cache/$dll; [ -f "$tbl" ] || tbl=/dev/null   # (a kit's: no import library of that name)
  awk -v dll="$dll" 'FILENAME == ARGV[1] { size[$1] = $2; next }
    { split($0, a, "!"); if (a[1] != dll) next; n = a[2]
      if (n in size) print $0, size[n]
      else if (match(n, /@[0-9]+$/)) print $0, substr(n, RSTART + 1)
      else if (dll ~ /^(msvcrt?[0-9]*d?|ucrtbase|api-ms-win-crt-.*)\.dll$/ && n !~ /^\?/) print $0, 0 }' "$tbl" "$names"
done
