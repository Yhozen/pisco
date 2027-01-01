#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/late-lift.sh <out dir of a LATE=1 build> <image snapshot> <entry hex> <data base> <module out> <table base>: translates the
# functions reached from <entry> in the snapshot into a module for the running app (web/run-node.mjs late_lift)
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); o=$1 snap=$2 e=$3 base=$4 mod=$5 tb=$6
{ read -r cc; read -r cf; read -r max; } < "$o/late.cf"
unset LIFTER_SKIP   # (what is lifted now is what runs)
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
"$R/target/release/lifter" "$snap" "$d/app.c" --split 1 --entry "$e" > "$d/lift.log" 2>&1 || { cat "$d/lift.log" >&2; exit 1; }
for c in "$d"/app*.c; do $cc $cf -ffreestanding -c "$c" -o "$c.o"; done
$cc $cf -nostdlib -pthread "$d"/app*.c.o -o "$mod" -Wl,--no-entry -Wl,--import-memory,--shared-memory,--max-memory=$max \
  -Wl,--import-table,--table-base="$tb",--import-undefined,--allow-undefined -Wl,--global-base="$base",--no-stack-first,-z,stack-size=65536 $(for f in $(grep -ho "^void f_[0-9a-f]*" "$d"/app*.c | sed "s/void //" | sort -u); do printf -- "-Wl,--export=%s " "$f"; done) > "$d/link.log" 2>&1 || { tail -5 "$d/link.log" >&2; exit 1; }
