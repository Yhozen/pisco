#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# memslot.sh <bytes> <command...>: the command run once <bytes> of memory are free to reserve, among every
# memslot.sh of this machine (lift-side.sh's compiles, several lifts at once): reservations in a book under flock,
# against a budget of 60 % of the memory (MEMSLOT_BUDGET, bytes); one runs alone whatever it asks.
need=$1; shift
dir=${TMPDIR:-/tmp}; lock="$dir/tabc-pisco-mem.lock"; book="$dir/tabc-pisco-mem.book"
budget=${MEMSLOT_BUDGET:-$(awk '/MemTotal/ { printf "%d", $2 * 1024 * 0.6 }' /proc/meminfo)}
while :; do
  ok=$({
    flock 9
    touch "$book"
    # (the reservations of processes that are gone are forgotten)
    awk 'system("kill -0 " $1 " 2>/dev/null") == 0' "$book" > "$book.new"; mv "$book.new" "$book"
    used=$(awk '{ s += $2 } END { printf "%d", s }' "$book")
    if [ "$used" = 0 ] || [ $((used + need)) -le "$budget" ]; then echo "$$ $need" >> "$book"; echo yes; fi
  } 9>"$lock")
  [ "$ok" = yes ] && break
  sleep 2
done
"$@"; rc=$?
{ flock 9; grep -v "^$$ " "$book" > "$book.new"; mv "$book.new" "$book"; } 9>"$lock"
exit $rc
