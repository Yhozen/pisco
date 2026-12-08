#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Times fx.Bench: HotSpot (JIT, warmed), HotSpot -Xint (interpreter), and the wasm module in Node, with and without
# the shadow-stack roots. Run build.sh first.   bench.sh [OUT] [ROUNDS]
# Each line: the median of the last half of the rounds, in microseconds, per benchmark.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../../.." && pwd)
OUT=${1:-$REPO/out/android-spike/dex2c/fixture}
ROUNDS=${2:-10}
SDK=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
FLAGS="--target=wasm32-wasip1-threads -O2 -matomics -pthread -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -I$HERE/rt -w"
LINK="-Wl,--import-memory,--shared-memory -Wl,--max-memory=4294967296 -Wl,-z,stack-size=8388608"
mkdir -p "$OUT/obj-noroots"
ls "$OUT"/c/*.c | xargs -P 2 -I{} sh -c '"$0/bin/clang" $1 -DDEX2C_NO_ROOTS -c "$2" -o "$3/obj-noroots/$(basename "$2" .c).o"' "$SDK" "$FLAGS" {} "$OUT"
"$SDK/bin/clang" $FLAGS -DDEX2C_NO_ROOTS -c "$HERE/rt/rt.c" -o "$OUT/obj-noroots/rt.o" \
  -DMAIN_SYM=J_fx_Bench__main___3Ljava_lang_String_2__V -DMAIN_CLS=C_fx_Bench
"$SDK/bin/clang" $FLAGS $LINK "$OUT"/obj-noroots/*.o -o "$OUT/Bench-noroots.wasm" -lm

summ() {  # label, then the program's output on stdin
  python3 -c '
import sys, statistics
label = sys.argv[1]
rows = [dict(kv.split("=") for kv in l.split()[2:]) for l in sys.stdin if l.startswith("time ")]
checks = set()
tail = rows[len(rows) // 2:] or rows
med = {k: int(statistics.median(int(r[k]) for r in tail)) for k in rows[0]}
print("%-22s %s" % (label, "  ".join("%s=%d" % kv for kv in med.items())))
' "$1"
}
{
  echo "node $(node --version), $(java -version 2>&1 | head -1)"
  java -cp "$OUT/classes" fx.Bench "$ROUNDS" | tee "$OUT/bench-jvm.log" | summ "hotspot"
  java -Xint -cp "$OUT/classes" fx.Bench 4 | tee "$OUT/bench-xint.log" | summ "hotspot -Xint"
  node --no-warnings --no-liftoff "$HERE/run.mjs" "$OUT/Bench.wasm" "$ROUNDS" | tee "$OUT/bench-wasm.log" | summ "wasm (roots)"
  node --no-warnings --no-liftoff "$HERE/run.mjs" "$OUT/Bench-noroots.wasm" "$ROUNDS" | tee "$OUT/bench-wasm-noroots.log" | summ "wasm (no roots)"
  for f in jvm xint wasm wasm-noroots; do grep -h '^check' "$OUT/bench-$f.log" | sort -u | sed "s/^/$f: /"; done
} | tee "$OUT/bench.txt"
