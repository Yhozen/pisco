#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Runs a program in the image's root (chroot, so it needs sudo). The only way in: do not type `sudo chroot ROOT`.
#   in-root.sh PROGRAM [ARGS...]      PROGRAM is a path in the root; run.sh gives it an app process's environment
# ROOT (default ~/android-x86_64/root) is the tree root-overlay.sh prepared. STRACE="strace -f -o F" traces.
#
# Why not a bare chroot: without /proc in the root, bionic's linker aborts ("unable to stat /proc/self/exe"), and
# the abort's handler starts crash_dump64, which aborts the same way and starts another (153 of them in the first
# 80 ms, measured). That chain reached 33,000 processes and took all of an 8 GB machine's memory, three times in one
# day; killing the processes did not end it, since the ones started meanwhile went on. So this script:
#   - mounts the root's /proc itself, in a mount namespace of its own (nothing is left mounted afterwards), and
#     refuses to go on without it;
#   - runs the program in a PID namespace of its own: when the program ends, the kernel kills everything it left;
#   - caps the process numbers of that namespace at PISCO_ROOT_PIDS (default 2048; threads count). Linux has had
#     a pid_max per namespace since 6.14; on an older kernel the cap is skipped and the script says so.
#   - stops everything in the root when the machine has less than PISCO_ROOT_MIN_FREE_MB of memory left (default
#     1024, looked at twice a second; 0 turns it off), and says so, before the machine itself gives up.
set -eu
R=$(realpath "${ROOT:-$HOME/android-x86_64/root}")
[ $# -gt 0 ] || { echo "usage: in-root.sh PROGRAM [ARGS...]" >&2; exit 2; }
[ -d "$R/system/bin" ] && [ -d "$R/proc" ] || { echo "in-root.sh: not an image root: $R" >&2; exit 1; }
[ -c "$R/dev/null" ] || { echo "in-root.sh: $R/dev/null is not a device; the root's /dev is not set up" >&2; exit 1; }

# The first process of the namespace is this shell, not the program: it stays to the end, and its end is what makes
# the kernel kill the rest. --kill-child ends it when unshare itself is killed.
# shellcheck disable=SC2016
exec sudo unshare --mount --pid --fork --kill-child -- /bin/sh -c '
  set -eu
  R=$1 MAX=$2 MIN=$3 STRACE=$4; shift 4
  mount -t proc proc "$R/proc"
  [ -e "$R/proc/self/exe" ] || { echo "in-root.sh: no /proc in the root; not starting" >&2; exit 1; }
  k=$(uname -r); maj=${k%%.*}; min=${k#*.}; min=${min%%[!0-9]*}
  if [ "$maj" -gt 6 ] || { [ "$maj" -eq 6 ] && [ "${min:-0}" -ge 14 ]; }; then
    echo "$MAX" > "$R/proc/sys/kernel/pid_max"
  else
    echo "in-root.sh: Linux $k has no pid_max per namespace; the number of processes is not capped" >&2
  fi
  # The watch on memory. kill -1 reaches every process of this namespace but this shell and the watch; the program
  # ended, this shell ends, and the kernel kills what was started meanwhile.
  if [ "$MIN" -gt 0 ]; then
    ( while sleep 0.5; do
        while read -r key kb _; do [ "$key" = MemAvailable: ] && break; done < /proc/meminfo
        if [ "$kb" -lt $((MIN * 1024)) ]; then
          echo "in-root.sh: $((kb / 1024)) MB of memory left, under PISCO_ROOT_MIN_FREE_MB=$MIN: stopping what runs in the root" >&2
          kill -KILL -- -1
        fi
      done ) &
  fi
  # Not exec, and not the last command (bash would exec that one): see above. A program that is the first process
  # of the namespace could also not kill itself, which apps do (Process.killProcess). No apostrophes in here.
  $STRACE chroot "$R" "$@" && s=0 || s=$?
  exit "$s"
' in-root "$R" "${PISCO_ROOT_PIDS:-2048}" "${PISCO_ROOT_MIN_FREE_MB:-1024}" "${STRACE:-}" "$@"
