#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/galaxy.sh [can]: a GOG Galaxy installer read by pisco's innosetup step (docs/spec/recipe.md#gog-galaxy-installers).
# BioShock Remastered's offline installer from GOG (BIOSHOCK_SETUP, its four .bin files beside it) is extracted by
# pisco's own code (the ignored unit test installers::galaxy_tests::galaxy_installer) into a folder of its own outside
# the repository (below GALAXY_TMP, default TMPDIR), each of its 913 files rejoined from its parts and checked by its MD5.
# Then every file there is listed with its MD5 and size, and the list's count, bytes and sha256 must be these; the
# folder is removed, whatever happens. The run's time and its peak memory are said; the memory must stay under 100 MB
# (its largest file is 417 MB: none is held whole). `can`: why it cannot run (no installer, or under 25 GB free), else
# nothing. About 3 minutes, 22 GB written.
set -euo pipefail
cd "$(dirname "$0")/.."
setup=${BIOSHOCK_SETUP:-$HOME/games/setup_bioshock_remastered_1.0.122872_(25715).exe}
tmp=${GALAXY_TMP:-${TMPDIR:-/tmp}}
files=916 bytes=22393416098 list=2ebf65eca3b2975815578cd3bc4b173b281bc7fc0c49cbc82bc6de2fc87d63b2 need_gb=25 max_mb=100

why() {
  [ -f "$setup" ] || { echo "no installer at BIOSHOCK_SETUP=$setup"; return; }
  local n; for n in 1 2 3 4; do [ -f "${setup%.exe}-$n.bin" ] || { echo "no ${setup%.exe}-$n.bin beside BIOSHOCK_SETUP"; return; }; done
  local free; free=$(df -Pk "$tmp" | awk 'NR == 2 {print int($4 / 1048576)}')
  [ "$free" -ge $need_gb ] || echo "$free GB free in $tmp (GALAXY_TMP), $need_gb GB needed"
}
if [ "${1:-}" = can ]; then w=$(why); [ -z "$w" ] || { echo "$w"; exit 1; }; exit 0; fi
w=$(why); [ -z "$w" ] || { echo "galaxy: $w"; exit 1; }

# the unit tests' program, with the ignored one in it
bin=$(cargo test --release -p pisco --no-run 2>&1 | sed -n 's/.*Executable unittests src\/main.rs (\(.*\))$/\1/p' | tail -1)
[ -x "$bin" ] || { echo "galaxy: pisco's unit tests did not build"; exit 1; }
dir=$(mktemp -d "$tmp/pisco-galaxy.XXXXXX")
trap 'rm -rf "$dir"' EXIT
case "$(uname)" in Darwin) timing=(/usr/bin/time -l) ;; *) timing=(/usr/bin/time -v) ;; esac
start=$(date +%s)
PISCO_GALAXY_SETUP=$setup PISCO_GALAXY_OUT=$dir/x "${timing[@]}" "$bin" --ignored --exact installers::galaxy_tests::galaxy_installer --nocapture > "$dir/log" 2>&1 \
  || { tail -20 "$dir/log"; echo "galaxy: the extraction failed"; exit 1; }
secs=$(( $(date +%s) - start ))
grep '^pisco: innosetup:' "$dir/log" || true
# peak memory: macOS says bytes, GNU time kilobytes
mb=$(awk '/maximum resident set size/ {print int($1 / 1048576)} /Maximum resident set size \(kbytes\)/ {print int($NF / 1024)}' "$dir/log" | head -1)

python3 -I - "$dir/x" > "$dir/list" <<'PY'
import hashlib, os, sys
from concurrent.futures import ThreadPoolExecutor
root = sys.argv[1]
files = sorted((os.path.relpath(os.path.join(d, f), root) for d, _, fs in os.walk(root) for f in fs), key=lambda p: p.encode())
def md5(p):
    h = hashlib.md5()
    with open(os.path.join(root, p), 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()
with ThreadPoolExecutor(6) as ex:
    for p, m in zip(files, ex.map(md5, files)): print(m, os.path.getsize(os.path.join(root, p)), p)
PY
got_files=$(wc -l < "$dir/list" | tr -d ' ')
got_bytes=$(awk '{s += $2} END {printf "%d", s}' "$dir/list")
got_list=$(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())' "$dir/list")
echo "galaxy: $got_files files, $got_bytes bytes, in ${secs} s, ${mb:-?} MB of memory at most"
fail=0
[ "$got_files" = $files ] || { echo "galaxy: $got_files files, $files expected"; fail=1; }
[ "$got_bytes" = $bytes ] || { echo "galaxy: $got_bytes bytes, $bytes expected"; fail=1; }
[ "$got_list" = $list ] || { echo "galaxy: the list of MD5s, sizes and paths has sha256 $got_list, $list expected"; fail=1; }
[ -z "$mb" ] || [ "$mb" -lt $max_mb ] || { echo "galaxy: $mb MB of memory, under $max_mb expected"; fail=1; }
exit $fail
