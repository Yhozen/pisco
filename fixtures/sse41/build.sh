#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/sse41/build.sh [out dir, default out/sse41]: the test as a static Linux program (musl), as the CPU runs it.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/sse41}; mkdir -p "$out"
MUSL=${MUSL:-$HOME/tools/musl-1.2.5}
"$MUSL/bin/musl-gcc" -O1 -msse4.2 -mpclmul -mmovbe -static -no-pie "$here/sse41.c" -o "$out/sse41"
echo "$out/sse41"
