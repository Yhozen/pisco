#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# web/hevc/build.sh: the page's software HEVC decoder (web/hevc/hevc.cc over libde265, LGPL-3.0-or-later) built to
# web/hevc/hevc.wasm (git ignores it; the page loads it when WebCodecs decodes no HEVC) with wasi-sdk (tools/setup-toolchain.sh wasi). libde265's release archive is fetched once and
# checked against its sha256. Single-threaded, its C paths (no SSE: wasm has none).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
W=${WASI_SDK:-$(ls -d ~/tools/wasi-sdk-*/ 2>/dev/null | tail -1)}; W=${W%/}
[ -x "$W/bin/clang++" ] || { echo "build.sh: no wasi-sdk (tools/setup-toolchain.sh wasi)" >&2; exit 2; }
V=1.0.15; URL=https://github.com/strukturag/libde265/releases/download/v$V/libde265-$V.tar.gz
SHA=00251986c29d34d3af7117ed05874950c875dd9292d016be29d3b3762666511d
o=out/hevc; mkdir -p $o
[ -f $o/libde265-$V.tar.gz ] || curl -sfL -o $o/libde265-$V.tar.gz.part "$URL" && [ -f $o/libde265-$V.tar.gz ] || mv $o/libde265-$V.tar.gz.part $o/libde265-$V.tar.gz
echo "$SHA  $o/libde265-$V.tar.gz" | sha256sum -c --quiet || { echo "build.sh: libde265-$V.tar.gz does not have its sha256" >&2; rm -f $o/libde265-$V.tar.gz; exit 1; }
[ -d $o/libde265-$V ] || tar xzf $o/libde265-$V.tar.gz -C $o
S=$o/libde265-$V
# (its version header, as its build makes it)
sed -e "s/@NUMERIC_VERSION@/0x01001500/; s/@PACKAGE_VERSION@/$V/" $S/libde265/de265-version.h.in > $S/libde265/de265-version.h
srcs=$(ls $S/libde265/*.cc | grep -v -e en265.cc -e image-io.cc)
objs=()
for f in $srcs web/hevc/hevc.cc; do
  b=$o/obj/$(basename "${f%.cc}").o; mkdir -p $o/obj; objs+=("$b")
  [ "$b" -nt "$f" ] && continue
  "$W/bin/clang++" --target=wasm32-wasip1 -O3 -msimd128 -fno-exceptions -std=c++11 -DHAVE_STDINT_H -DHAVE_STDBOOL_H -DHAVE_POSIX_MEMALIGN -D_WASI_EMULATED_SIGNAL \
    -I$S -I$S/libde265 -Wno-everything -c "$f" -o "$b" &
  while [ "$(jobs -rp | wc -l)" -ge "${JOBS:-2}" ]; do wait -n; done
done
wait
"$W/bin/clang++" --target=wasm32-wasip1 -O3 -mexec-model=reactor -Wl,--export=malloc -Wl,-z,stack-size=8388608 -Wl,--stack-first -Wl,--initial-memory=67108864 \
  -Wl,--max-memory=536870912 "${objs[@]}" -lwasi-emulated-signal -o $o/hevc.wasm
cp $o/hevc.wasm web/hevc/hevc.wasm; echo "web/hevc/hevc.wasm: $(wc -c < web/hevc/hevc.wasm) bytes"
