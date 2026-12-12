#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/a64svc/run.sh: the lifted `svc #0x80` (svc.c) in rt/linux-a64/sys.c, against xnu's platform call, with the
# host's clang; then the same function in tools/multiisa/a2c/a2c-rt.c (wasm only, so not built here) has the same
# lines as sys.c's. Fails when the cases that differ are not known.txt's list (a new one, or one of these gone)
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd); H=$R/tests/a64svc; o=$(mktemp -d); trap 'rm -rf "$o"' EXIT
clang -std=gnu11 -O1 -Wall -Wno-unused-function -o "$o/svc" "$H/svc.c" || exit 1
"$o/svc" > "$o/log"
got=$(sed -n 's/^differs \([^:]*\):.*/\1/p' "$o/log" | sort); want=$(grep -v '^#' "$H/known.txt" | awk 'NF {print $1}' | sort)
echo "$(grep -c '^ok ' "$o/log") of $(grep -c . "$o/log") cases as xnu, $(echo -n "$want" | grep -c .) known"
rc=0
[ "$got" = "$want" ] || { echo "a64svc: the cases that differ are not known.txt's:"; diff <(echo "$want") <(echo "$got") | grep '^[<>]'; grep '^differs' "$o/log"; rc=1; }
fn() { awk '/^void SVC80\(u64 pc\) \{/ { on = 1 } on { print; if (/^}/ || /\}$/ && !/\{$/) exit }' "$1"; }
[ -n "$(fn "$R/rt/linux-a64/sys.c")" ] && [ "$(fn "$R/rt/linux-a64/sys.c")" = "$(fn "$R/tools/multiisa/a2c/a2c-rt.c")" ] ||
  { echo "a64svc: tools/multiisa/a2c/a2c-rt.c's SVC80 is not rt/linux-a64/sys.c's"; rc=1; }
exit $rc
