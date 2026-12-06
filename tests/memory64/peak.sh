#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/memory64/peak.sh <command...>: runs the command, then says on stderr the peak resident memory of it and every
# process it started (Chrome's: tools/run-chrome.mjs), in MiB, and its time. The resident sizes of the tree are summed
# every 50 ms, and the command's own VmHWM is taken when larger. Linux only (/proc).
"$@" &
pid=$!; peak=0; t0=$(date +%s%N)
tree() { local p=$1; echo "$p"; for c in $(cat /proc/"$p"/task/*/children 2> /dev/null); do tree "$c"; done; }
while kill -0 "$pid" 2> /dev/null; do
  sum=0; for p in $(tree "$pid"); do kb=$(awk '/^VmRSS/ {print $2}' "/proc/$p/status" 2> /dev/null); sum=$((sum + ${kb:-0})); done
  hwm=$(awk '/^VmHWM/ {print $2}' "/proc/$pid/status" 2> /dev/null); [ "${hwm:-0}" -gt "$sum" ] && sum=$hwm
  [ "$sum" -gt "$peak" ] && peak=$sum
  sleep 0.05
done
wait "$pid"; code=$?
echo "peak: $((peak / 1024)) MiB resident, $(( ($(date +%s%N) - t0) / 1000000 )) ms" >&2
exit $code
