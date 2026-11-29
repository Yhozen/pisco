#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/linux-sprout/build.sh [out dir, default out/linux-sprout]: sprout, the demo image's garden
# (recipes/linux-demo), a Linux x86-64 program statically linked with musl (tools/setup-toolchain.sh musl), not
# position-independent, with its symbols. Environment: MUSL (musl's folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/linux-sprout}; mkdir -p "$out"
MUSL=${MUSL:-$HOME/tools/musl-1.2.5}
"$MUSL/bin/musl-gcc" -O2 -Wall -Wextra -static -no-pie "$here/sprout.c" -o "$out/sprout"
echo "$out/sprout"
