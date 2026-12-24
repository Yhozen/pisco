#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/vfs/run.sh: rt/vfs.c, the Windows runtimes' file system, by itself: compiled as tools/build-app.sh compiles it
# for a 32-bit app (wasm32, the runtime's stack first), linked with cases.c alone and run in Node with host.mjs as its
# host, in a memory of at most 256 MiB (384 for one run). What a program of fixtures/ cannot set up: an app from an image whose exe is in
# a folder below C:\ (the current folder and the names relative to it), files larger than the room there is, and what
# the host is told to keep. Each case is a run; together they must print expected.txt. `run.sh can` says whether it can
# run here. Environment: WASI_SDK, NODE.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"; here=tests/vfs
case "$(uname -s)-$(uname -m)" in Darwin-arm64) WASI_HOST=arm64-macos ;; Darwin-*) WASI_HOST=x86_64-macos ;; *-aarch64) WASI_HOST=arm64-linux ;; *) WASI_HOST=x86_64-linux ;; esac
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$WASI_HOST}/bin; NODE=${NODE:-node}
if [ "${1:-}" = can ]; then
  [ -x "$W/clang" ] || { echo "no wasi-sdk at $W (tools/setup-toolchain.sh wasi)"; exit 1; }
  command -v "$NODE" > /dev/null || { echo "no node"; exit 1; }
  exit 0
fi
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/vfs; mkdir -p $d
TARGET="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext"
CF="$TARGET -mllvm -wasm-enable-sjlj -O2 -fno-strict-aliasing -Irt -Wno-everything -DGUEST_BITS=32"
"$W/clang" $CF -c rt/vfs.c -o $d/vfs.o && "$W/clang" $CF -c $here/cases.c -o $d/cases.o || { echo "vfs: does not compile"; exit 1; }
"$W/clang" $TARGET -pthread $d/cases.o $d/vfs.o -o $d/vfs.wasm \
  -Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=1073741824,--stack-first,-z,stack-size=8388608 || { echo "vfs: does not link"; exit 1; }
run() { timeout 60 "$NODE" --no-warnings $here/host.mjs $d/vfs.wasm "$@" 2>&1; local rc=$?; [ $rc = 0 ] || echo "  (the run ended with status $rc)"; }
{ VFS_EXE='C:\App\Bin\app.exe' run image
  run title
  run room
  run fits
  run grow 256 120
  VFS_MAX_MIB=384 run grow 384 300
  run temp
  run kept
} > $d/got.txt
if cmp -s $d/got.txt $here/expected.txt; then
  echo "vfs: $(grep -c '^[a-z]' $here/expected.txt) runs, $(wc -l < $here/expected.txt | tr -d ' ') lines as expected: wherever the current folder is moved a name opens what its full name opens (an app from an image, .., the drive's root); a file whose bytes have no block is not opened for writing, and the host is not asked to copy to no block; a block that cannot double grows by less (300 MiB and more of 384), a refused write leaves the file where it stood; deleted files give their bytes back; a file renamed onto itself is kept, a folder is renamed with its files, but not with a file open below it; a drive's root is not removed or renamed"
else echo "vfs: differs from $here/expected.txt (< ours, > expected):"; diff $d/got.txt $here/expected.txt | head -40; exit 1; fi
