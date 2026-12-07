#!/bin/sh
# rv2c ELF OUT.wasm [MEM_MB]: a static riscv64 ELF to a WASI module (wasi-sdk clang -O2, chunks in parallel)
set -e
here=$(cd "$(dirname "$0")" && pwd)
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
tmp=${TMPDIR:-/tmp}/rv2c.$$; rm -rf $tmp
python3 "$here/rv2c.py" "$1" $tmp
t0=$(date +%s.%N)
CF="--target=wasm32-wasip1 -O2 -fno-slp-vectorize -mllvm -join-liveintervals=false -fno-strict-aliasing -Wno-everything -I$here -I$tmp -DRV_MEM_MB=${3:-128}"
ls $tmp/*.c "$here/rv2c-rt.c" | xargs -P ${JOBS:-6} -I{} sh -c "\"$W/bin/clang\" $CF -c {} -o $tmp/\$(basename {} .c).o"
"$W/bin/clang" --target=wasm32-wasip1 -Wl,-z,stack-size=1048576 -o "$2" $tmp/*.o
echo "rv2c: clang $(echo "$(date +%s.%N) - $t0" | bc) s, $(stat -c %s "$2") bytes" >&2
rm -rf $tmp
