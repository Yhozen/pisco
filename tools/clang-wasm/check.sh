#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/clang-wasm/check.sh <clang-wasm.wasm> [<log folder>]: the module of tools/build-clang-wasm.sh against wasi-sdk 34's own
# clang and wasm-ld (WASI_SDK, default ~/tools/wasi-sdk-34.0-<os-cpu>), run under Node's WASI (tools/clang-wasm/run.mjs)
# with the native clang's path as argv[0], so both read the same clang.cfg, headers and sysroot.
#   1. `clang --version`'s first line is wasi-sdk's (it is in every object's producers section and in the lift key).
#   2a. Without a log: one runtime file (rt/core.c) compiled with the flags `pisco build` gives hello32's
#      runtime (crates/pisco/src/build.rs cflags): the same bytes as wasi-sdk's clang's object.
#   2b. With a log (the folder tools/clang-wasm/logging-sdk.sh's clang wrote, a file per command): every compile in it run again by
#      the module, each object compared with the one the native clang left (pisco's cache keeps them); every link
#      in it run as the page will: `clang -###` by the module, then the wasm-ld line it prints run by the module, and
#      the module compared with the native link's.
# Prints what it compared; exits 1 on the first difference.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); mod=$(realpath "$1"); log=${2:-}
case "$(uname -s)-$(uname -m)" in Darwin-arm64) HOST=arm64-macos ;; Darwin-*) HOST=x86_64-macos ;; *-aarch64|*-arm64) HOST=arm64-linux ;; *) HOST=x86_64-linux ;; esac
W=$(realpath "${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$HOST}"); CLANG=$W/bin/clang
run() { node "$root/tools/clang-wasm/run.mjs" "$mod" "$@"; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT

# 1. the version line
# (read whole: a pipe closed early is an error for the module)
native=$("$CLANG" --version); native=${native%%$'\n'*}; ours=$(run "$CLANG" --version); ours=${ours%%$'\n'*}
[ "$native" = "$ours" ] || { echo "--version: differs: native \"$native\", module \"$ours\""; exit 1; }
echo "--version: the same: $ours"

# the time a compile takes, natively and in the module
compile() { # <out.o> <args...>: both compile; the module's object is <out.o>, the native one <out.o>.native
  local o=$1; shift
  local t0; t0=$(date +%s.%N); "$CLANG" "$@" -o "$o.native"; local t1; t1=$(date +%s.%N)
  run "$CLANG" "$@" -o "$o"; local t2; t2=$(date +%s.%N)
  awk -v a="$t0" -v b="$t1" -v c="$t2" 'BEGIN { printf "%.2f %.2f", b - a, c - b }'; }

if [ -z "$log" ]; then
  # 2. one runtime file, with hello32's runtime flags (base/windows-x86: -O2)
  flags=(--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj -O2
    -fno-strict-aliasing -Wno-everything -mllvm -memdep-block-scan-limit=2000 -mllvm -memdep-block-number-limit=5000
    -mllvm -dse-memoryssa-scanlimit=2000 -mllvm -dse-memoryssa-walklimit=1000 -mllvm -dse-memoryssa-defs-per-block-limit=50000
    -mllvm -earlycse-mssa-optimization-cap=5000 "-I$root/rt" -DGUEST_BITS=32 "-ffile-prefix-map=$tmp=/pisco-cache" "-ffile-prefix-map=$root=/pisco")
  for f in rt/core.c; do
    t=$(compile "$tmp/a.o" "${flags[@]}" -c "$root/$f")
    cmp -s "$tmp/a.o" "$tmp/a.o.native" || { echo "$f: the objects differ ($(wc -c < "$tmp/a.o") bytes, native $(wc -c < "$tmp/a.o.native"))"; exit 1; }
    echo "$f: the same object ($(wc -c < "$tmp/a.o") bytes); native ${t% *} s, module ${t#* } s"
  done
  exit 0
fi

# 2. every compile and link of the log (a file per command: its folder, then its arguments, each NUL-ended; by time:
# the links last)
# pisco writes <key>.o.tmp<pid> (a lift: in <key>.tmp<pid>/; a link: <key>.wasm.tmp<pid>/app.wasm) and renames it:
# a command is compared with what it was renamed to, and run in the folder it was renamed to
kept() { sed -E 's/\.tmp[0-9]+(\/|$)/\1/' <<< "$1"; }
n=0; same=0; tw=0; tn=0
for f in $(ls -tr "$log"); do
  mapfile -d '' -t a < "$log/$f"; cwd=$(kept "${a[0]}"); a=("${a[@]:1}")
  out=; is_link=1
  for ((i = 0; i < ${#a[@]}; i++)); do case ${a[i]} in -o) out=${a[i+1]} ;; -c) is_link=0 ;; esac; done
  [ -n "$out" ] || continue
  case $out in /*) ;; *) out=$cwd/$out ;; esac
  kept=$(kept "$out"); [ -f "$kept" ] || kept=$(dirname "$kept")   # (a link's <key>.wasm.tmp<pid>/app.wasm is <key>.wasm)
  [ -f "$kept" ] || { echo "skipped (not kept): $out"; continue; }
  # (WASI has no current folder: clang is told the command's, and given the output's path whole)
  args=(); [ "$cwd" = / ] || args=("-working-directory=$cwd")
  for ((i = 0; i < ${#a[@]}; i++)); do if [ "${a[i]}" = -o ]; then i=$((i + 1)); else args+=("${a[i]}"); fi; done
  n=$((n + 1))
  if [ $is_link = 0 ]; then
    t0=$(date +%s.%N); run "$CLANG" "${args[@]}" -o "$tmp/x.o"; t1=$(date +%s.%N); "$CLANG" "${args[@]}" -o "$tmp/n.o"; t2=$(date +%s.%N)
    tw=$(awk -v a="$tw" -v b="$t0" -v c="$t1" 'BEGIN { print a + c - b }'); tn=$(awk -v a="$tn" -v b="$t1" -v c="$t2" 'BEGIN { print a + c - b }')
    cmp -s "$tmp/x.o" "$kept" || { echo "compile $n: the objects differ: ${args[*]: -1} (module $(wc -c < "$tmp/x.o") bytes, native $(wc -c < "$kept"))"; exit 1; }
    same=$((same + 1))
  else
    # the link as the page does it: the driver's -### (nothing run), then its wasm-ld line run by the module
    # (in a folder of its own as app.wasm, as pisco links it: wasm-ld names the module after its file)
    mkdir -p "$tmp/l"; run "$CLANG" -### "${args[@]}" -o "$tmp/l/app.wasm" 2> "$tmp/###"
    ld=$(grep -E '^ "[^"]*wasm-ld"' "$tmp/###" | tail -1)
    [ -n "$ld" ] || { echo "link $n: clang -### printed no wasm-ld line"; cat "$tmp/###"; exit 1; }
    eval "ldargs=($ld)"
    echo "link $n: clang -### says: ${ldargs[0]} and $((${#ldargs[@]} - 1)) arguments"
    t0=$(date +%s.%N); run "$W/bin/wasm-ld" "${ldargs[@]:1}"; t1=$(date +%s.%N)
    cmp -s "$tmp/l/app.wasm" "$kept" || { echo "link $n: the modules differ (module $(wc -c < "$tmp/l/app.wasm") bytes, native $(wc -c < "$kept"))"; exit 1; }
    echo "link $n: the same module ($(wc -c < "$kept") bytes, sha256 $(sha256sum "$kept" | cut -c1-16)...), linked in $(awk -v a="$t0" -v b="$t1" 'BEGIN { printf "%.1f", b - a }') s"
    same=$((same + 1))
  fi
done
echo "$same of $n commands of the log: the same bytes as wasi-sdk's; its compiles one at a time: $(printf %.1f "$tw") s in the module, $(printf %.1f "$tn") s natively"
