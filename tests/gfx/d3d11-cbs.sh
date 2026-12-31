#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11-cbs.sh: what Direct3D 11's buffers with slots from the slabs cost, and where a draw's constants
# are in them, on six programs of our own:
# - fixtures/d3d11-many/cbs.c makes 50,000 constant buffers (as BioShock Remastered makes 50,176), writes a fifth of
#   them (Map with DISCARD, UpdateSubresource) 3,072 times a frame, two of them 32 times a frame each, and draws with
#   immutable ones never written and one never written at all (MIB_MAX 24)
# - fixtures/d3d11-many/dyn.c makes 1,400 dynamic vertex and index buffers, 83 MiB (as the game makes 1,363, 81 MiB,
#   when a new game starts), each written once when made, and writes 64 of them twice a frame with DISCARD, an index
#   buffer once, and a buffer of 1 MiB a square at a time with NO_OVERWRITE (MIB_MAX 128)
# - fixtures/d3d11-many/offs.c draws with the same constant buffers at other places draw by draw, with up to 13 of them,
#   one of 8 KiB among them, turned round, left empty, in pieces, across two targets, and with one that is too small (MIB_MAX 24)
# - fixtures/d3d11-many/moves.c writes default vertex and index buffers of up to 4,608 bytes 416 times a frame with a draw
#   after each write: they move to the slabs, 6 of them and one of every 4 made in a frame, and nothing waits (MIB_MAX 24)
# - fixtures/d3d11-many/stays.c, 4 frames: copies with a moved buffer, buffers with another use, which must not move, and
#   one of 64 KiB written 1,024 times in a batch: 2 or 3 buffers moved, and the slabs stay under MIB_MAX (32). The
#   buffers with another use are written 16 times a frame, one of 64 KiB 64 times: they get slots until they need not
#   wait, and the large one stops at 32 (2 MiB). It waits 16 times a frame: 12 where a part is written after a copy or a
#   clear, 3 for the slabs' limit, 1 for the large one (at most 20 allowed; with two slots a buffer 70)
# - fixtures/d3d11-many/clears.c, 4 frames: buffers cleared through a view between draws, writes and copies, and three
#   copies a frame into a buffer mapped a frame later (MIB_MAX 24). It waits where a part is written after a clear
# The last three run again with --small: the same with buffers of up to 512 bytes, which have slots of the slabs from the
# start, also those that shaders read. None moves then but stays' of 64 KiB, and three of stays' get a second slot, not five
# fixtures/d3d11-many/build.sh builds them for both widths, tools/build-app.sh lifts the 64-bit ones on
# base/windows-x64 and the 32-bit ones on base/windows-x86. Then, each said as PASS or FAIL:
# node    each, strict, in Node (the null GPU back end, which counts what the page's would make and send:
#         web/gpu/sent.js), 12 frames, with SW_GPU_VERIFY=1 and SW_D3D11_STATS=1: exit 0, the lines of
#         fixtures/d3d11-many/expected-<program>.txt without those of the GPU (" gpu "), no write the front end did
#         not report, the buffers that moved, those that got a second slot, for stays the waits, and the cost: the buffers' guest memory (their own and the slabs) at most MIB_MAX MiB, all the
#         program's (the module's memory) at most 512 MiB, the GPU buffers the page would make at most MIB_MAX MiB, no
#         wait for the GPU to write a buffer and none in any frame. (Before, each constant buffer and each dynamic
#         buffer had up to 1 MiB of slots of its own, and a constant buffer 64 KiB more on the GPU: the 32-bit cbs ran
#         out of memory at its 4,096th buffer, and dyn's buffers took 1,416 MiB.)
# chrome  each in headless Chrome (WebGPU), 12 frames, SW_GPU_VERIFY=1: all of expected-<program>.txt's lines (every
#         cell of the frame read back right, its checksum), no WebGPU error, no write not reported. For offs also the
#         page's counts (web/gpu/layouts.js): the pipelines with a layout of their own are those with no more constant
#         buffers than the device allows, uniform and storage ones together, at most 4 bind groups more than those are made
#         (and 10 for the pipeline whose buffers change slots: they are in two slabs, in 11 orders), and the draws with the buffer
#         that is too small are left out and counted.
#         clears: the lists are cut after two of its three copies a frame.
#         offs and moves also with --late: a buffer read back every 8 or 16 draws, in a batch of its own, each read back
#         held for 40 ms more, so that 16 lists are owed while the next ones are drawn with other bindings and ranges:
#         the same cells, every copy right. (What the page writes over from draw to draw must not be read later.)
# D3D11CBS_PARTS=node,chrome chooses the parts (default both); D3D11CBS_PROGRAMS=cbs,dyn,offs,moves,stays,clears the programs (default all). A
# run where no part ran is a FAIL.
# Environment: MINGW (see build.sh), JOBS (compiles, default 2), CHROME.
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/d3d11-many; fail=0; ran=0
programs=${D3D11CBS_PROGRAMS:-cbs,dyn,offs,moves,stays,clears}
mib_max() { case $1 in cbs|offs|moves|clears) echo 24;; stays) echo 32;; dyn) echo 128;; esac; }
frames_of() { case $1 in stays|clears) echo 4;; *) echo 12;; esac; }
parts=${D3D11CBS_PARTS:-node,chrome}
has() { case ",$parts," in *",$1,"*) return 0;; esac; return 1; }
for x in ${parts//,/ }; do case $x in node|chrome) ;; *) echo "D3D11CBS_PARTS: no part $x (node, chrome)"; echo FAIL; exit 1;; esac; done
for x in ${programs//,/ }; do case $x in cbs|dyn|offs|moves|stays|clears) ;; *) echo "D3D11CBS_PROGRAMS: no program $x (cbs, dyn, offs, moves, stays, clears)"; echo FAIL; exit 1;; esac; done
result() { printf '%-6s %-6s %s%s\n' "$1" "$2" "$3" "${4:+ ($4)}"; [ "$3" = PASS ] || fail=1; }
mkdir -p $d
fixtures/d3d11-many/build.sh $d > $d.fixture.log 2>&1 || { tail -5 $d.fixture.log; echo "the fixture did not build ($d.fixture.log)"; echo FAIL; exit 1; }
for prog in ${programs//,/ }; do for w in 64:windows-x64 32:windows-x86; do
  n=${w%%:*}; app=$d/$prog$n/app.wasm
  if [ ! -f $app ] || [ ! $app -nt $d/$prog$n.exe ] || [ -n "$(find rt bases/${w##*:} tools/build-app.sh target/release/lifter -newer $app -print 2>/dev/null | head -1)" ]; then
    env JOBS=${JOBS:-2} BASE=${w##*:} tools/build-app.sh $d/$prog$n.exe $d/$prog$n > $d/build-$prog$n.log 2>&1 || { tail -5 $d/build-$prog$n.log; echo "$prog$n.exe did not lift or compile ($d/build-$prog$n.log)"; echo FAIL; exit 1; }
  fi
done; done
lines() { grep "^$prog: " "$1" | tr -d '\r'; }
same() { local out=$1; shift; local drop=(-e '^$'); for p in "$@"; do drop+=(-e "$p"); done; cmp -s <(lines "$out" | grep -v "${drop[@]}") <(grep -v "${drop[@]}" $want); }
differ() { local out=$1; shift; local drop=(-e '^$'); for p in "$@"; do drop+=(-e "$p"); done; diff <(lines "$out" | grep -v "${drop[@]}") <(grep -v "${drop[@]}" $want) | head -4; }
missed() { sed -n 's/.*SW_GPU_VERIFY compared .*, \([0-9]*\) writes not reported.*/\1/p' "$1" | head -1; }
# the runtime's line (SW_D3D11_STATS): "d3d11: memory: <MiB> MiB; buffers: <MiB> MiB of guest memory of their own (<MiB> at most),
# <n> got a second slot (more than two <n> times); buffers in slabs: ... <MiB> MiB in <n> slabs; waits for the GPU: <n> (<n> to write a buffer) in <n> frames, <n> in the most"
stat() { grep 'd3d11: memory: ' "$1" | tail -1 | sed -n "s/.*$2.*/\\1/p"; }
mem() { stat "$1" 'd3d11: memory: \([0-9.]*\) MiB'; }
own() { stat "$1" '(\([0-9.]*\) at most)'; }
slabs() { stat "$1" ': \([0-9.]*\) MiB in [0-9]* slabs'; }
wwaits() { stat "$1" '(\([0-9]*\) to write a buffer)'; }
moved() { stat "$1" ' \([0-9]*\) moved there'; }
seconds() { stat "$1" ', \([0-9]*\) got a second slot'; }
mores() { stat "$1" ' got a second slot (more than two \([0-9]*\) times)'; }
# how many buffers moved ('': as many as should: moves' 6 that last and 16 a frame; of stays' the one copied and the
# large one, and the copies' target when the GPU is behind)
moves_wrong() {
  local n; n=$(moved $1)
  if [ -n "$small" ]; then local m=0; [ $prog = stays ] && m=1; [ "$n" = $m ] || echo "$n buffers moved to the slabs, not $m"; return; fi
  case $prog in moves) [ "$(moved $1)" = 198 ] || echo "$(moved $1) buffers moved to the slabs, not 198";; stays) [ "$(moved $1)" = 2 ] || [ "$(moved $1)" = 3 ] || echo "$(moved $1) buffers moved to the slabs, not 2 or 3";; clears) [ "$(moved $1)" = 1 ] || echo "$(moved $1) buffers moved to the slabs, not 1";; *) [ "$(moved $1)" = 0 ] || echo "$(moved $1) buffers moved to the slabs, not 0";; esac
}
# how many default buffers got a second slot ('': as many as are written again while the GPU may read them, and have
# another use, so that they do not move; the others keep one)
seconds_wrong() { local n=0; case $prog in stays) n=5; [ -z "$small" ] || n=3;; clears) n=2;; esac; [ "$(seconds $1)" = $n ] || echo "$(seconds $1) buffers got a second slot, not $n"; }
# stays' buffers with another use ('': they have the slots their writes need, so that a write waits only at the limit, and
# the one of 64 KiB is not past it: 2 MiB, all buffers' own memory 2.1)
grows_wrong() {
  [ $prog = stays ] || return
  local m w; m=$(mores $1); w=$(wwaits $1); [ "${m:-0}" -ge 4 ] && [ "${w:-999}" -le 80 ] || { echo "${w:-?} waits to write a buffer in 4 frames, 80 allowed; more than two slots ${m:-0} times"; return; }
  awk -v a="$(own $1)" 'BEGIN { exit !(a <= 3) }' || echo "the buffers' own memory is $(own $1) MiB, more than 3: the one of 64 KiB has more than 2"
}
fwaits() { stat "$1" ' frames, \([0-9]*\) in the most'; }
# the page's line: "gpu constants: <own> pipelines with a layout of their own, at most <most> constant buffers each
# (<moved> with up to <more> more, read as storage buffers), <auto> with WebGPU's; <made> bind groups of constants made
# for <set> draws"; offs has 16 pipelines: 13 with 1 to 13 constant buffers, one with 2, one with 3 and one with 13 of
# which one is large. ('': as they should be)
places() {
  local l; l=$(sed -n 's/^gpu constants: \([0-9]*\) .* at most \([0-9]*\) .*, \([0-9]*\) with .*; \([0-9]*\) bind groups .* for \([0-9]*\) draws.*/\1 \2 \3 \4 \5/p' "$1" | head -1)
  local m; m=$(sed -n 's/^gpu constants: .*(\([0-9]*\) with up to \([0-9]*\) more, .*/\1 \2/p' "$1" | head -1)
  set -- "$1" $l; [ $# = 6 ] || { echo "no account of the constants"; return; }
  set -- "$@" ${m:-0 0}; local lim=$(($3 + $8)); [ $lim -lt 13 ] || lim=13
  local own=$((lim + 2 + (lim == 13))) moved=$(($3 < 13 ? lim - $3 + (lim == 13) : 0))
  [ $2 = $own ] && [ $4 = $((16 - own)) ] && [ $7 = $moved ] || { echo "$2 pipelines with a layout of their own ($7 with storage buffers) and $4 without, not $own ($moved) and $((16 - own))"; return; }
  [ $5 -le $((own + 4 + (lim == 13 ? 10 : 0))) ] && [ $6 -ge 1400 ] || { echo "$5 bind groups made for $6 draws"; return; }
  grep -q '^gpu skipped: {"its constants run past their buffer":96}' "$1" || echo "not 96 draws left out: $(grep '^gpu skipped' "$1")"
}
# --late: every copy right, and 16 lists owed at once ('': so it is)
late_wrong() {
  lines "$1" | grep -q " late: \([0-9][0-9]*\) of \1 copies right" || { echo "a buffer read back late is wrong: $(lines "$1" | grep ' late: ')"; return; }
  grep -q '^gpu queries: .*, 16 owed at once at most' "$1" || echo "not 16 lists owed at once: $(grep '^gpu queries: ' "$1")"
}
# clears: each frame's list is cut after two of the three copies the program reads (the third ends it: no cut)
cuts_wrong() { local n; n=$(sed -n 's/^gpu queries: .*, \([0-9]*\) after a copy the app reads .*/\1/p' "$1" | head -1); [ "$n" = 8 ] || echo "the lists were cut ${n:-no} times after a copy the app reads, not 8"; }
gpumib() { sed -n 's/.*GPU buffers: [0-9]*, [0-9.]* MiB (at most \([0-9.]*\)).*/\1/p' "$1" | head -1; }

if has node; then
  for prog in ${programs//,/ }; do want=fixtures/d3d11-many/expected-$prog.txt; MIB_MAX=$(mib_max $prog); case $prog in moves|stays|clears) runs="64 32 64--small 32--small";; *) runs="64 32";; esac; for x in $runs; do
    n=${x%--small}; small=${x#$n}; o=$d/node-$prog$x.txt
    SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 SW_D3D11_STATS=1 timeout 600 node web/run-node.mjs $d/$prog$n/app.wasm $d/$prog$n.exe --frames $(frames_of $prog) $small > $o 2>&1; rc=$?
    m=$(missed $o); a=$(own $o); s=$(slabs $o); ww=$(wwaits $o); fw=$(fwaits $o); g=$(gpumib $o); mm=$(mem $o)
    if [ $rc != 0 ]; then result node $prog$x FAIL "exit $rc: $(grep -m1 -e 'failed' -e 'out of memory' $o | cut -c1-160) ($o)"
    elif ! same $o ' gpu '; then result node $prog$x FAIL "prints otherwise than $want: $o"; differ $o ' gpu '
    elif [ "$m" != 0 ]; then result node $prog$x FAIL "SW_GPU_VERIFY found ${m:-no account of} writes not reported: $(grep -m1 'SW_GPU_VERIFY:' $o | cut -c1-200) ($o)"
    elif [ -z "$a" ] || [ -z "$s" ] || [ -z "$g" ] || [ -z "$mm" ] || ! awk -v a="$a" -v s="$s" -v g="$g" -v m="$mm" -v x=$MIB_MAX 'BEGIN { exit !(a + s <= x && g <= x && m <= 512) }'; then result node $prog$x FAIL "the buffers took ${a:-?} + ${s:-?} MiB of guest memory (all of it ${mm:-?} MiB) and ${g:-?} MiB on the GPU, more than $MIB_MAX (512) ($o)"
    elif [ -n "$(moves_wrong $o)" ]; then result node $prog$x FAIL "$(moves_wrong $o) ($o)"
    elif [ -n "$(seconds_wrong $o)" ]; then result node $prog$x FAIL "$(seconds_wrong $o) ($o)"
    elif [ -n "$(grows_wrong $o)" ]; then result node $prog$x FAIL "$(grows_wrong $o) ($o)"
    elif { [ $prog = stays ] || [ $prog = clears ]; } && [ "$ww" -gt 0 ]; then result node $prog$x PASS "guest memory $a MiB of buffers' own and $s MiB of slabs; $(moved $o) buffers moved, $(seconds $o) got a second slot (more than two $(mores $o) times); $ww waits for the GPU"
    elif [ "$ww" != 0 ] || [ "$fw" != 0 ]; then result node $prog$x FAIL "the runtime waited for the GPU ${ww:-?} times to write a buffer, ${fw:-?} times in a frame ($o)"
    else result node $prog$x PASS "guest memory $a MiB of buffers' own and $s MiB of slabs ($mm MiB in all), $g MiB of GPU buffers; no wait for the GPU; no write not reported"; fi
  done; done
  ran=1
fi

if has chrome; then
  chrome=${CHROME:-}; [ -n "$chrome" ] || { [ "$(uname)" = Darwin ] && chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" || chrome=google-chrome; }
  if [ ! -x "$chrome" ] && ! command -v "$chrome" > /dev/null; then echo "chrome: skipped (no $chrome)"
  else
    # (a page script that holds each read back for 40 ms more: 16 lists are then owed however fast the GPU is)
    hold='const map = GPUBuffer.prototype.mapAsync; GPUBuffer.prototype.mapAsync = function (...a) { return map.apply(this, a).then(() => new Promise((r) => setTimeout(r, 40))); };'
    for prog in ${programs//,/ }; do case $prog in offs) runs="64 32 64--late 32--late";; moves) runs="64 32 64--late 32--late 64--small 64--late--small";; stays|clears) runs="64 32 64--small";; *) runs="64 32";; esac; want=fixtures/d3d11-many/expected-$prog.txt; for x in $runs; do
      n=${x%%--*}; case $x in *--late*) late=--late;; *) late=;; esac; case $x in *--small) small=--small;; *) small=;; esac; o=$d/chrome-$prog$x.txt
      CHROME="$chrome" INIT_SCRIPT="${late:+$hold}" SW_STRICT=1 SW_CLOCK=16667 SW_GPU_VERIFY=1 TIMEOUT=540 timeout 600 node tools/run-chrome.mjs $d/$prog$n/app.wasm $d/$prog$n.exe --frames $(frames_of $prog) $late $small > $o 2>&1; rc=$?
      m=$(missed $o)
      if [ $rc != 0 ]; then result chrome $prog$x FAIL "exit $rc: $o"
      elif grep -q -e '^gpu: WebGPU error' -e 'no translation' -e '^gpu: pipeline ' -e '^page exception' $o; then result chrome $prog$x FAIL "WebGPU refused something: $(grep -e '^gpu: WebGPU' -e 'no translation' -e '^gpu: pipeline' -e '^page exception' $o | head -1 | cut -c1-200)"
      elif ! same $o ' late: '; then result chrome $prog$x FAIL "prints otherwise than $want: $o"; differ $o ' late: '
      elif [ -n "$late" ] && [ -n "$(late_wrong $o)" ]; then result chrome $prog$x FAIL "$(late_wrong $o) ($o)"
      elif [ "$m" != 0 ]; then result chrome $prog$x FAIL "SW_GPU_VERIFY found ${m:-no account of} writes not reported ($o)"
      elif [ $prog = clears ] && [ -n "$(cuts_wrong $o)" ]; then result chrome $prog$x FAIL "$(cuts_wrong $o) ($o)"
      elif [ $prog = offs ] && [ -n "$(places $o)" ]; then result chrome $prog$x FAIL "$(places $o) ($o)"
      else result chrome $prog$x PASS "$(lines $o | grep -c ' gpu row ' | sed -n 's/^\([1-9].*\)/\1 rows of cells/p')$(lines $o | sed -n "s/^$prog: gpu cells: \\(.*\\)/cells \\1/p")$(lines $o | sed -n "s/^$prog: gpu frame \\(.*\\)/, the frame \\1/p")$([ $prog = offs ] && sed -n 's/^gpu constants: \(.*\)/, \1/p' $o)$(lines $o | sed -n "s/^$prog: late: \\(.*\\)/; \\1/p"); $(gpumib $o) MiB of GPU buffers"; fi
    done; done
    ran=1
  fi
fi
[ $ran = 1 ] || { echo "no part ran"; fail=1; }
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
