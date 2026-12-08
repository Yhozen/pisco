#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# native.sh <lifted dir> [jobs]: compile each piece of an app's lifted C (app*.c, as `pisco build` leaves it in its
# cache's lift/<key>/) with wasi-sdk's clang, one at a time (jobs=1) or <jobs> at once, and print each one's seconds.
# The flags are `pisco build`'s for a 32-bit Windows app (crates/pisco/src/build.rs cflags), with OPT (default -O1,
# Narbacular Drop's). The baseline the page's numbers are set against (docs/research/builder-in-the-page.md).
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd); dir=$1; jobs=${2:-1}
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin
F="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext -mllvm -wasm-enable-sjlj ${OPT:--O1} -fno-strict-aliasing -Wno-everything -I$root/rt -DGUEST_BITS=${GUEST_BITS:-32} -ffreestanding"
t0=$(date +%s.%N)
ls "$dir"/app*.c | xargs -P "$jobs" -I{} bash -c 's=$(date +%s.%N); "$0"/clang $1 -c "{}" -o /tmp/x0-native-$(basename {}).o; e=$(date +%s.%N); printf "%s %s %.1f\n" "$(basename {})" "$(stat -c %s {})" "$(echo "$e - $s" | bc)"' "$W" "$F"
printf 'all %s jobs %.1f s\n' "$jobs" "$(echo "$(date +%s.%N) - $t0" | bc)"
