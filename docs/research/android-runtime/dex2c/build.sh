#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds the fixture to dex, dex to C, C to wasm; runs it in Node and on the JVM and diffs the outputs.
#   build.sh [OUT]   (OUT defaults to out/android-spike/dex2c/fixture under the repo)
# Env: CFLAGS_EXTRA (e.g. -DDEX2C_NO_ROOTS), OPT (default -O2), TARGET (default wasm32-wasip1-threads)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../../.." && pwd)
OUT=${1:-$REPO/out/android-spike/dex2c/fixture}
SDK=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
R8=${R8_JAR:-$REPO/out/android-spike/dex2c/r8dl/r8-9.5.34.jar}
OPT=${OPT:--O2}
TARGET=${TARGET:-wasm32-wasip1-threads}
JH=$(dirname "$(dirname "$(readlink -f "$(command -v java)")")")
mkdir -p "$OUT"
rm -rf "$OUT/classes" "$OUT/dex" "$OUT/c" "$OUT/obj"
mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/obj"
javac -Xlint:-options --release 8 -d "$OUT/classes" "$HERE"/fixture/fx/*.java
java -cp "$R8" com.android.tools.r8.D8 --release --min-api 21 --lib "$JH" --output "$OUT/dex" \
  $(find "$OUT/classes" -name '*.class')
python3 "$HERE/dex2c.py" --out "$OUT/c" --stats "$OUT/stats.json" "$OUT/dex/classes.dex"
FLAGS="--target=$TARGET $OPT -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -I$HERE/rt -Wno-unused-label ${CFLAGS_EXTRA:-}"
[ "$TARGET" = wasm32-wasip1-threads ] && FLAGS="$FLAGS -matomics -pthread"
ls "$OUT"/c/*.c "$HERE"/rt/rt.c | xargs -P 2 -I{} sh -c '"$0/bin/clang" $1 -c "$2" -o "$3/obj/$(basename "$2" .c).o"' "$SDK" "$FLAGS" {} "$OUT"
for m in Main Bench; do
  "$SDK/bin/clang" $FLAGS -c "$HERE/rt/rt.c" -o "$OUT/obj/rt.o" \
    -DMAIN_SYM=J_fx_${m}__main___3Ljava_lang_String_2__V -DMAIN_CLS=C_fx_$m
  LINK="-Wl,--max-memory=4294967296 -Wl,-z,stack-size=8388608"
  [ "$TARGET" = wasm32-wasip1-threads ] && LINK="$LINK -Wl,--import-memory,--shared-memory"
  "$SDK/bin/clang" $FLAGS $LINK "$OUT"/obj/*.o -o "$OUT/$m.wasm" -lm
done
java -cp "$OUT/classes" fx.Main > "$OUT/jvm.txt"
node --no-warnings "$HERE/run.mjs" "$OUT/Main.wasm" > "$OUT/wasm.txt"
if cmp -s "$OUT/jvm.txt" "$OUT/wasm.txt"; then
  echo "identical: $(wc -l < "$OUT/jvm.txt") lines, $(wc -c < "$OUT/jvm.txt") bytes"
else
  diff "$OUT/jvm.txt" "$OUT/wasm.txt"; exit 1
fi
