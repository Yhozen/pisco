#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# How much smaller wasm code gets once linked: compiles the first N classes of sample.py's sample (same seed) to
# objects, links them into one module (undefined symbols ignored, every function kept, relocations compressed) and
# compares the code sections.   linkcheck.sh C_DIR N [OPT]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
C=$1; N=$2; OPT=${3:--O2}
SDK=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}
T=$(mktemp -d)
python3 -c "
import json,random,sys
idx=json.load(open('$C/index.json')); s=random.Random(1).sample(idx, min(1000,len(idx)))[:$N]
print('\n'.join(e['file'] for e in s))" > "$T/list"
FLAGS="--target=wasm32-wasip1-threads $OPT -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -I$HERE/rt -w"
xargs -P 2 -I{} sh -c '"$0/bin/clang" $1 -c "$2/{}" -o "$3/{}.o"' "$SDK" "$FLAGS" "$C" "$T" < "$T/list"
"$SDK/bin/wasm-ld" --no-entry --export-all --unresolved-symbols=ignore-all --strip-debug --compress-relocations \
  --shared-memory --import-memory --max-memory=4294967296 "$T"/*.o -o "$T/linked.wasm"
python3 - "$T" <<'PY'
import sys, glob, os
sys.path.insert(0, os.environ.get('HERE', '.'))
def leb(b, o):
    r = s = 0
    while True:
        x = b[o]; o += 1; r |= (x & 0x7F) << s; s += 7
        if x < 0x80: return r, o
def code(p):
    b = open(p, 'rb').read(); o = 8; c = 0
    while o < len(b):
        sid = b[o]; n, o = leb(b, o + 1)
        if sid == 10: c = n
        o += n
    return c
t = sys.argv[1]
objs = sum(code(p) for p in glob.glob(t + '/*.o'))
lk = code(t + '/linked.wasm')
print('objects code %d, linked code %d, linked/objects %.3f' % (objs, lk, lk / objs))
PY
rm -rf "$T"
