#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/android/oat-starts.sh OAT...: oatdump (the image's own, in its root through android/run.sh --tool) lists
# each oat file's compiled methods and catch blocks, and tools/android/oat-starts.mjs gives their starts to the
# lifter: one lift of each oat file then holds all its code. OAT is a path in the root (/system/framework/x86_64/boot.oat,
# /data/app/<pkg>/oat/x86_64/base.odex). ROOT as for android/run.sh; PISCO_LIFT_CACHE as for
# tools/android/run-machine.sh (default out/android-vm/lifted). boot.oat takes 3 s and a listing of 140 MB, in a
# folder of its own (mktemp) removed after.
set -eu
cd "$(dirname "$0")/../.."
R=$(realpath "${ROOT:-$HOME/android-x86_64/root}")
cache=${PISCO_LIFT_CACHE:-$PWD/out/android-vm/lifted}
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
pairs=""
for f in "$@"; do
  n=$(basename "$f")
  ROOT=$R sh android/run.sh --tool /apex/com.android.art/bin/oatdump --oat-file="$f" \
    > "$tmp/$n.txt" 2> "$tmp/$n.err" || { echo "oatdump $f failed:" >&2; tail -3 "$tmp/$n.err" >&2; exit 1; }
  sudo cat "$R$f" > "$tmp/$n"
  pairs="$pairs $tmp/$n=$tmp/$n.txt"
done
# shellcheck disable=SC2086
node tools/android/oat-starts.mjs "$cache" $pairs
