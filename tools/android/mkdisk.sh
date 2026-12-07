#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/android/mkdisk.sh <root> <files.txt> <out.img> [extra dir]: the Android runtime's disk (docs/android.md). The
# files a run opened (one absolute path a line, as the oracle's trace lists them) are copied from the system image's
# root tree, with the directories above them and the links on the way; the extra dir's files go on top. The disk is
# ext4, read-only to the machine, its files owned by root and dated 0, so the same files give the same disk.
set -euo pipefail
R=$1; list=$2; out=$3; extra=${4:-}
st=$(mktemp -d); trap 'rm -rf "$st"' EXIT
add() {   # a path and, while it is a link, what it points to
  local p=$1 n=0
  while [ $n -lt 8 ]; do
    [ -e "$R$p" ] || [ -L "$R$p" ] || return 0
    [ -d "$R$p" ] && [ ! -L "$R$p" ] && return 0   # a directory the run listed: only the files it opened in it
    (cd "$R" && cp -a --parents -P ".$p" "$st/") 2>/dev/null || true
    [ -L "$R$p" ] || return 0
    local t; t=$(readlink "$R$p"); case $t in /*) p=$t ;; *) p=$(dirname "$p")/$t ;; esac; n=$((n+1))
  done
}
while IFS= read -r p; do
  [ -n "$p" ] || continue
  # each directory on the way may itself be a link (/system/bin/linker64 -> /apex/...)
  d=""; IFS=/ read -ra parts <<< "${p#/}"
  for x in "${parts[@]}"; do d="$d/$x"; [ -L "$R$d" ] && add "$d"; done
  add "$p"
done < "$list"
[ -z "$extra" ] || cp -a "$extra"/. "$st/"
mkdir -p "$st/proc" "$st/sys" "$st/dev" "$st/data" "$st/tmp"
# (room for what the app writes: its databases and caches, DISK_FREE MiB, default 512)
sz=$(du -sm "$st" | awk -v free="${DISK_FREE:-512}" '{print int($1 * 1.15) + 32 + free}')
rm -f "$out"; E2FSPROGS_FAKE_TIME=0 mke2fs -q -t ext4 -O ^has_journal,^metadata_csum -E root_owner=0:0,hash_seed=00000000-0000-0000-0000-000000000000 -U 00000000-0000-0000-0000-000000000001 -d "$st" "$out" "${sz}M"
echo "$out: ${sz} MB, $(find "$st" -type f | wc -l) files"
