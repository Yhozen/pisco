#!/bin/sh
# a2c ELF OUT.wasm [MEM_MB]: a static aarch64 ELF to a WASI module (wasi-sdk clang -O2)
set -e
here=$(cd "$(dirname "$0")" && pwd)
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
tmp=${TMPDIR:-/tmp}/a2c.$$; rm -rf $tmp
python3 "$here/a2c.py" "$1" $tmp
t0=$(date +%s.%N)
CF="--target=wasm32-wasip1 -O2 -fno-slp-vectorize -mllvm -join-liveintervals=false -fno-strict-aliasing -Wno-everything -I$here -I$tmp -DA_MEM_MB=${3:-128}"
ls $tmp/*.c "$here/a2c-rt.c" | xargs -P ${JOBS:-6} -I{} sh -c "\"$W/bin/clang\" $CF -c {} -o $tmp/\$(basename {} .c).o"
"$W/bin/clang" --target=wasm32-wasip1 -Wl,-z,stack-size=8388608 -o "$2" $tmp/*.o
echo "a2c: clang $(awk "BEGIN{printf \"%.1f\", $(date +%s.%N) - $t0}") s, $(stat -c %s "$2") bytes" >&2
rm -rf $tmp
