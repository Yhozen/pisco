#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-postal.sh [out dir, default out/postal]: the program of POSTAL (1997, Running With Scissors), built from the
# source its publisher released under the GPL, version 2 -> <out>/exe/Postal.exe, a 32-bit Windows program. It is the
# publisher's own "Release" configuration (Postal Plus.vcxproj): the one Steam ships but for WITH_STEAMWORKS=0
# (docs/postal.md says why). The game's data is not here: the recipe takes it from the person's copy.
# The source is fetched at one commit and checked by sha256; nothing of it is in the repository.
# Environment: MINGW (llvm-mingw's folder), TOOLS (default ~/tools), JOBS (default: every processor).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$(mkdir -p "${1:-$root/out/postal}" && cd "${1:-$root/out/postal}" && pwd)
T=${TOOLS:-$HOME/tools}; MINGW=${MINGW:-$(ls -d "$T"/llvm-mingw-20261117-ucrt-* 2>/dev/null | head -1 || true)}
# (the publisher's repository, bitbucket.org/gopostal/postal-1-open-source, no longer answers: a copy of it, at its last
# commit, 2017-11-27, the day the program Steam ships was linked)
COMMIT=1b5d7b9ffe0af4b20ca6825a7471a810ab6a6ef9
SHA=a009d6433a78b4ea045b77e3d4cf8030d8ac7bcb960d8741e6e64c6289f6379a
[ -x "$MINGW/bin/i686-w64-mingw32-clang++" ] || { echo "build-postal.sh: no llvm-mingw in $T (tools/setup-toolchain.sh mingw)" >&2; exit 2; }
src=$out/src-$COMMIT
if [ ! -d "$src" ]; then
  curl -fsSL -o "$out/src.tar.gz" "https://codeload.github.com/classiccoding/postal-1-open-source/tar.gz/$COMMIT"
  echo "$SHA  $out/src.tar.gz" | sha256sum -c --quiet
  rm -rf "$src.part"; mkdir "$src.part"
  # (without Steam's SDK, which the build does not use)
  tar -xzf "$out/src.tar.gz" -C "$src.part" --strip-components=1 --exclude='*/steamworks' --exclude='*/steam'
  mv "$src.part" "$src"; rm "$out/src.tar.gz"
fi
mkdir -p "$out/exe"
# (C++14: the source has names of its own that C++17 took, and uses ones it removed)
flags=(-std=gnu++14 -O2 -DNDEBUG -DWIN32 -D_WINDOWS -DLOCALE=US -DTARGET=POSTAL_2015 -DWITH_STEAMWORKS=0 -DALLOW_TWINSTICK
  -fsigned-char -fno-strict-aliasing -fwrapv -fms-extensions -w "-ffile-prefix-map=$src=." -ISDL2/include)
for d in . RSPiX RSPiX/Inc RSPiX/Src RSPiX/Src/BLUE RSPiX/Src/BLUE/unix RSPiX/Src/CYAN RSPiX/Src/CYAN/Unix RSPiX/Src/ORANGE \
  RSPiX/Src/ORANGE/CDT RSPiX/Src/ORANGE/GameLib RSPiX/Src/ORANGE/File RSPiX/Src/ORANGE/MultiGrid RSPiX/Src/GREEN/Image \
  WishPiX WishPiX/Spry; do flags+=("-I$d"); done
# (a name the source writes in another case than its file's: Windows does not mind)
mkdir -p "$out/case"; echo '#include "Log.h"' > "$out/case/log.h"; flags+=("-I$out/case")
# objects are kept, in a folder named by the flags and the compiler that made them
CXX=$MINGW/bin/i686-w64-mingw32-clang++
obj=$out/obj-$({ echo "${flags[*]}"; "$CXX" --version; } | sha256sum | cut -c1-12); mkdir -p "$obj"
cd "$src"
# the list of sources is the makefile's
files=(); while read -r f; do files+=("$f"); done < <(sed -n '/^SRCS := /,/^    # wtf/p' makefile | grep -o '[A-Za-z0-9_/]\+\.cpp')
[ "${#files[@]}" -gt 100 ] || { echo "build-postal.sh: the makefile's list of sources was not read" >&2; exit 1; }
# (ScaleFlat.cpp marks two functions other files call `inline` when WIN32 is defined, and `extern` when it is not: only
# Visual C++ links the first)
one() { local o x=; [ "${1##*/}" != ScaleFlat.cpp ] || x=-UWIN32; o=$obj/$(echo "${1%.*}" | tr / _).o; [ -f "$o" ] && return; "$CXX" -c "${@:2}" $x -o "$o" "$1" 2> "$o.log" || { echo "$1:" >&2; grep -m4 error: "$o.log" >&2; exit 1; }; }
export -f one; export obj CXX
printf '%s\n' "${files[@]}" | xargs -P "${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}" -I{} bash -c 'one "$@"' _ {} "${flags[@]}"
"$CXX" -s -static -mwindows -Wl,--no-insert-timestamp -o "$out/exe/Postal.exe" "$obj"/*.o \
  SDL2/libs/win32/SDL2main.lib SDL2/libs/win32/SDL2.lib -lwsock32 -lwinmm
echo "$out/exe/Postal.exe"
