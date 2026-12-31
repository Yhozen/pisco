#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh bigapp: an app of gigabytes (docs/images.md#large-apps), made on the fly outside the repository
# (tests/bigapp.mjs: BIGAPP_MB MiB of pseudo-random files, 3072 by default, in $TMPDIR) and removed afterwards, with
# fixtures/bigread to read them back. Its recipe takes the folder (extract = "folder"). Checked:
#   1. pisco build: the image's tree digest is the folder's, computed here; the extraction (links to the folder's files)
#      was taken into the layer and is gone from the cache; the folder is as it was. Built again with one file changed,
#      the builder's peak memory (its own: what it compiles was compiled the first time) is under BIGAPP_RSS_MB (512),
#      and the disk it took at most, beyond the folder, about one copy of the app (the image): the old image goes first.
#      Built a third time, unchanged: the layer is the image's, linked, not written again.
#   2. pisco run (Node): bigread reads every file, and ranges of big.bin, and each is what tests/bigapp.mjs reads from
#      the folder; config.ini written, and read back on the next run (--saves). Node's peak memory under BIGAPP_RSS_MB.
#   3. with Chrome (CHROME, or the system's): pisco open's page, and tools/web-export.mjs's tree (when the disk has room
#      for its copy) served by tools/serve.mjs: bigread reads big.bin's ranges, some files whole, and config.ini. Each
#      page has BIGAPP_PAGE_SECONDS (600) to end.
# Skipped, with a line that says why, without llvm-mingw or with less free disk than three times the app.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
MB=${BIGAPP_MB:-3072}; LIMIT=${BIGAPP_RSS_MB:-512}
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
[ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "skipped: no llvm-mingw for fixtures/bigread (tools/setup-toolchain.sh mingw)"; exit 0; }
base=${TMPDIR:-/tmp}; base=${base%/}
free=$(df -Pk "$base" | awk 'NR==2 { print int($4 / 1024) }'); need=$((MB * 3 + 2048))
[ "$free" -ge "$need" ] || { echo "skipped: $free MB free in $base, and an app of $MB MB wants $need (BIGAPP_MB=<less>)"; exit 0; }
T=$(mktemp -d "$base/pisco-bigapp.XXXXXX"); pids=()
cleanup() { for p in ${pids[@]+"${pids[@]}"}; do kill "$p" 2> /dev/null; done; rm -rf "$T" "$root/out/bigapp-cache/extract" "$root/out/bigapp-cache/layers"; }
trap cleanup EXIT
fail() { echo "$*"; exit 1; }
# a cache of its own, whose extractions and layer records are measured with the rest and removed at the end (what
# it compiled stays, for the next run)
P=target/release/pisco; cache=$root/out/bigapp-cache; rm -rf "$cache/extract" "$cache/layers"
cargo build -q --release -p pisco -p pisco-lifter || fail "cargo build failed"

# ---- the app, its recipe ----
fixtures/bigread/build.sh "$T/app" > /dev/null || fail "fixtures/bigread does not compile"
made=$(node tests/bigapp.mjs make "$T/app" "$MB") || fail "tests/bigapp.mjs make failed"
size=$(du -sk "$T/app" | awk '{ print $1 }')
mkdir -p "$T/recipe"
printf '# written by tests/bigapp.sh: an app of gigabytes\nschema = 1\nname = "bigapp"\nfrom = "base/windows-x64:1"\n[[input]]\nid = "app"\nkind = "folder"\nfile = "../app"\nbuilt_by = "tests/bigapp.sh"\n[[extract]]\nkind = "folder"\ninput = "app"\napp = '"'"'C:\\Program Files\\bigapp'"'"'\n[run]\nexe = '"'"'C:\\Program Files\\bigapp\\bigread.exe'"'"'\n' > "$T/recipe/recipe.toml"
want=$(node tests/bigapp.mjs tree "$T/app" "Program Files/bigapp")

# a command's peak memory (MB) and the most disk the app's folder, the image and the cache's extractions took together
# (MB; a file linked twice is counted once), into $T/<name>.peak: measure <name> <command...>
measure() {
  local name=$1; shift
  if /usr/bin/time -l true > /dev/null 2>&1; then /usr/bin/time -l "$@" > "$T/$name.out" 2> "$T/$name.log" &
  elif /usr/bin/time -v true > /dev/null 2>&1; then /usr/bin/time -v "$@" > "$T/$name.out" 2> "$T/$name.log" &
  else "$@" > "$T/$name.out" 2> "$T/$name.log" & fi
  local pid=$! disk=0 rss=0 d r
  while kill -0 $pid 2> /dev/null; do
    d=$(du -sk "$T" "$cache/extract" "$cache/layers" 2> /dev/null | awk '{ s += $1 } END { print s + 0 }'); [ "$d" -gt "$disk" ] && disk=$d
    r=$(ps -o rss= -p "$pid$(pgrep -P $pid | sed 's/^/,/' | tr -d '\n')" 2> /dev/null | awk '{ if ($1 > m) m = $1 } END { print m + 0 }'); [ "$r" -gt "$rss" ] && rss=$r
    sleep 0.5
  done
  wait $pid; local st=$?
  # the kernel's own count when there is /usr/bin/time (bytes on macOS, KiB on Linux), else what was sampled (KiB)
  local k; k=$(awk '/maximum resident set size/ { print int($1 / 1024) } /Maximum resident set size/ { print $NF }' "$T/$name.log" | head -1)
  echo "$(( ${k:-$rss} / 1024 )) $(( disk / 1024 ))" > "$T/$name.peak"
  return $st
}
build() { measure "$1" $P build "$T/recipe" --out "$T/image" --cache "$cache"; }
config() { node -e 'const fs=require("fs"),d=process.argv[1],b=(x)=>JSON.parse(fs.readFileSync(d+"/blobs/sha256/"+x.slice(7)));console.log(b(b(JSON.parse(fs.readFileSync(d+"/index.json")).manifests[0].digest).config.digest).tree.digest)' "$T/image"; }

# ---- 1. pisco build, three times ----
s0=$(date +%s)
build build1 || fail "pisco build failed: $(tail -3 "$T/build1.log")"
t1=$(( $(date +%s) - s0 )); read -r rss1 disk1 < "$T/build1.peak"
[ "$(config)" = "$want" ] || fail "the image's tree digest is $(config), the folder's $want"
# (an app of more than 2 GiB: build.rs KEEP_EXTRACTION. A smaller one's links stay in the cache)
large=$(( MB > 2048 ? 1 : 0 ))
if [ $large = 1 ]; then grep -q "removed from the cache, its files in the app's layer" "$T/build1.log" || fail "the extraction was not taken into the layer: $(grep extract "$T/build1.log" | head -3)"
else grep -q "removed from the cache" "$T/build1.log" && fail "an extraction of less than 2 GiB was removed from the cache"; fi
[ "$(node tests/bigapp.mjs tree "$T/app" "Program Files/bigapp")" = "$want" ] || fail "the app's folder changed while it was built"
echo changed > "$T/app/small/s0.txt"; want2=$(node tests/bigapp.mjs tree "$T/app" "Program Files/bigapp")
s0=$(date +%s)
build build2 || fail "pisco build (again, a file changed) failed: $(tail -3 "$T/build2.log")"
t2=$(( $(date +%s) - s0 )); read -r rss2 disk2 < "$T/build2.peak"
[ "$(config)" = "$want2" ] || fail "built again: the tree digest is $(config), the folder's $want2"
app_mb=$((size / 1024)); img_mb=$(du -sk "$T/image" | awk '{ print int($1 / 1024) }')
[ "$rss2" -le "$LIMIT" ] || fail "pisco build of an app of $app_mb MB took $rss2 MB of memory at most (BIGAPP_RSS_MB: $LIMIT)"
# (the old image goes first only for an app layer of more than 2 GiB: a smaller one's is beside the new one a moment)
copies=$(( large ? 1 : 2 ))
for d in "$disk1" "$disk2"; do [ $((d - app_mb)) -le $((copies * img_mb + img_mb / 10 + 256)) ] || fail "pisco build took $((d - app_mb)) MB of disk beyond the app's $app_mb MB (its image: $img_mb MB)"; done
s0=$(date +%s)
build build3 || fail "pisco build (a third time) failed: $(tail -3 "$T/build3.log")"
t3=$(( $(date +%s) - s0 ))
grep -q "the same files as" "$T/build3.log" || fail "built again unchanged: the app's layer was written again"
echo "build: $made; tree digest the folder's; ${t1} s, again with a file changed ${t2} s (at most $rss2 MB of memory, $((disk2 - app_mb)) MB of disk beyond the app; the image $img_mb MB), unchanged ${t3} s (its layer linked)"

# ---- 2. pisco run (Node) ----
node tests/bigapp.mjs expect "$T/app" | sort > "$T/expect.txt"
measure run $P run "$T/image" || fail "pisco run failed: $(tail -3 "$T/run.log")"
read -r rssn _ < "$T/run.peak"
grep -E '^files? ' "$T/run.out" | tr -d '\r' | sort > "$T/got.txt"
cmp -s "$T/got.txt" "$T/expect.txt" || fail "pisco run: bigread read otherwise (< it, > the folder): $(diff "$T/got.txt" "$T/expect.txt" | head -4)"
[ "$rssn" -le "$LIMIT" ] || fail "pisco run read an app of $app_mb MB with $rssn MB of memory at most (BIGAPP_RSS_MB: $LIMIT)"
big=$(stat -c %s "$T/app/big.bin" 2> /dev/null || stat -f %z "$T/app/big.bin")
ranges=(0 1000 $((big - 5)) 5 $((big / 3)) $((5 << 20)) 1048575 3 $((big - (1 << 20) - 17)) $((2 << 20)))
node tests/bigapp.mjs ranges "$T/app/big.bin" "${ranges[@]}" > "$T/ranges-want.txt"
$P run "$T/image" -- ranges big.bin "${ranges[@]}" 2>&1 | grep '^range ' | tr -d '\r' > "$T/ranges.txt"
cmp -s "$T/ranges.txt" "$T/ranges-want.txt" || fail "pisco run: ranges of big.bin read otherwise: $(diff "$T/ranges.txt" "$T/ranges-want.txt" | head -4)"
ini=$( for i in 1 2; do $P run "$T/image" --saves "$T/saves" -- ini 2>&1 | grep '^ini ' | tr -d '\r'; done | tr '\n' ';')
[ "$ini" = "ini 3 run=1;ini 4 run=2;" ] || fail "pisco run: config.ini written and read back otherwise: $ini"
echo "pisco run: $(grep -c "^file " "$T/expect.txt") files read back as they are (at most $rssn MB of memory), $(( ${#ranges[@]} / 2 )) ranges of big.bin, config.ini written and found by the next run"

# ---- 3. the page ----
chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=$(command -v google-chrome || true); }
if [ -z "$chrome" ] || [ ! -x "$chrome" ]; then echo "skip  the page: no Chrome (CHROME=<its binary>)"; exit 0; fi
export CHROME=$chrome
smalls=(small/s3.txt data/00/part-0000.bin small/empty.dat)
grep -E "^file ($(IFS='|'; echo "${smalls[*]}")) " "$T/expect.txt" | sort > "$T/page-want.txt"; cat "$T/ranges-want.txt" >> "$T/page-want.txt"; echo "ini 3 run=1" >> "$T/page-want.txt"
SECONDS_A_PAGE=${BIGAPP_PAGE_SECONDS:-600}
page() { # name, then run-chrome's arguments, for each of bigread's three runs; with URL=<address> pisco open's
  local name=$1 st n=0; shift; : > "$T/$name.txt"
  for args in "${smalls[*]}" "ranges big.bin ${ranges[*]}" "ini"; do
    if [ "$name" = open ]; then
      local port; port=$(node -e 'const s=require("net").createServer().listen(0,"127.0.0.1",()=>{console.log(s.address().port);s.close()})')
      : > "$T/open.out"   # (else the loop below can read the round before's address, whose server is gone)
      PISCO_SERVE_LOG=1 $P open "$T/image" --no-browser --port "$port" -- $args > "$T/open.out" 2>&1 & local op=$!; pids+=($op)
      local url=""; for _ in $(seq 100); do url=$(grep -o 'http://[^ ]*' "$T/open.out" | head -1); [ -n "$url" ] && break; sleep 0.2; done
      [ -n "$url" ] || fail "pisco open printed no address: $(tail -3 "$T/open.out")"
      URL=$url TIMEOUT=$SECONDS_A_PAGE node tools/run-chrome.mjs > "$T/$name.run" 2>&1; st=$?; kill $op 2> /dev/null; wait $op 2> /dev/null
    else TIMEOUT=$SECONDS_A_PAGE node tools/run-chrome.mjs "$@" $args > "$T/$name.run" 2>&1; st=$?; fi
    cat "$T/$name.run" >> "$T/$name.log"; n=$((n + 1))
    # (a page that hangs has read nothing wrong: said as what it is, with the last lines it printed)
    if [ $st = 124 ]; then
      # (pisco open's requests that were asked and not answered; tools/serve.mjs, the other server, does not say)
      local left=""; [ "$name" != open ] || left="; requests not answered: $(awk '$1 == "serve:" { k = $3; if ($2 == "asked") { if (!(k in at)) order[++n] = k; sub(/^serve: asked [^ ]+ /, ""); at[k] = $0 } else delete at[k] } END { for (i = 1; i <= n; i++) if (order[i] in at) { printf "%s%s", s, at[order[i]]; s = ", " } if (s == "") printf "none of %d", n }' "$T/open.out")"
      fail "$name: page $n of 3 (bigread $args) did not end in $SECONDS_A_PAGE s$left; its last lines: $(tail -5 "$T/$name.run")"
    fi
    [ $st = 0 ] || fail "$name: page $n of 3 (bigread $args) ended with exit code $st; its last lines: $(tail -5 "$T/$name.run")"
  done
  grep -E '^(file|range|ini) ' "$T/$name.log" | tr -d '\r' > "$T/$name.got"
  sort <(grep '^file ' "$T/$name.got") > "$T/$name.txt"; grep -v '^file ' "$T/$name.got" >> "$T/$name.txt"
  cmp -s "$T/$name.txt" "$T/page-want.txt" || fail "$name: the page read otherwise (< it, > the folder): $(diff "$T/$name.txt" "$T/page-want.txt" | head -4); $(tail -3 "$T/$name.log")"
}
page open
line="the page: pisco open's: ${#smalls[@]} files, $(( ${#ranges[@]} / 2 )) ranges of big.bin and config.ini read as they are"
free=$(df -Pk "$base" | awk 'NR==2 { print int($4 / 1024) }')
if [ "$free" -ge $((img_mb + 2048)) ]; then
  node tools/web-export.mjs "$T/web" "$T/image" > "$T/export.log" 2>&1 || fail "tools/web-export.mjs failed: $(tail -3 "$T/export.log")"
  page export "$T/web" bigapp
  echo "$line; and tools/web-export.mjs's tree's"
else echo "$line; tools/web-export.mjs's not tried: $free MB free, its copy wants $img_mb"; fi
