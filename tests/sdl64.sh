#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/sdl64.sh: fixtures/sdl64, what SDL2, SDL2_mixer and mingw's C library ask of a 64-bit Windows program's processor and system
# at their start (pushfq and popfq, fsin and fcos, rcr, hid.dll and opengl32.dll by name, WASAPI at another rate), built with
# llvm-mingw, lifted and run in Node, strict: it must print fixtures/sdl64/expected.txt; and built again without the base's libraries, the same but that there is no OpenGL. On an x86-64 machine with a C compiler the
# processor's lines are asked of the machine too. Environment: MINGW, JOBS.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/sdl64; expected=fixtures/sdl64/expected.txt; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/sdl64/build.sh $d > $d/build.log 2>&1 || fail "fixtures/sdl64 did not compile ($d/build.log)"
JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/sdl64.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/sdl64 did not build ($d/lift.log)"
SW_STRICT=1 SW_CLOCK=16667 timeout 60 node web/run-node.mjs $d/wasm/app.wasm $d/sdl64.exe > $d/got.txt 2>&1; rc=$?
[ $rc = 0 ] || fail "exit $rc: $d/got.txt"
cmp -s <(tr -d '\r' < $d/got.txt) $expected || { echo "it prints otherwise than $expected (< ours):"; diff <(tr -d '\r' < $d/got.txt) $expected | head -12; exit 1; }
# the same program without the base's libraries (an app whose recipe names none): there is no OpenGL, and nothing else changes
mkdir -p $d/plain
printf 'schema = 1\nname = "sdl64"\nfrom = "base/windows-x64:1"\n[[input]]\nid = "program"\nfile = "../sdl64.exe"\nbuilt_by = "tests/sdl64.sh"\n[[extract]]\nkind = "file"\ninput = "program"\n[run]\nexe = "C:\\\\sdl64\\\\sdl64.exe"\n' > $d/plain/recipe.toml
JOBS=${JOBS:-2} RECIPE=$d/plain/recipe.toml tools/build-app.sh $d/sdl64.exe $d/plain/wasm > $d/plain.log 2>&1 || fail "fixtures/sdl64 did not build without libraries ($d/plain.log)"
SW_STRICT=1 SW_CLOCK=16667 timeout 60 node web/run-node.mjs $d/plain/wasm/app.wasm $d/sdl64.exe > $d/got-plain.txt 2>&1 || fail "without libraries: it did not end well: $d/got-plain.txt"
cmp -s <(tr -d '\r' < $d/got-plain.txt) <(sed 's/^opengl: .*/opengl: 0, wglGetProcAddress 0, a pixel format 0/' $expected) || { echo "without libraries (< ours):"; diff <(tr -d '\r' < $d/got-plain.txt) <(sed 's/^opengl: .*/opengl: 0, wglGetProcAddress 0, a pixel format 0/' $expected) | head -12; exit 1; }
own="not asked of a processor here"
if [ "$(uname -m)" = x86_64 ] && command -v "${CC:-cc}" > /dev/null; then
  ${CC:-cc} -O1 -mno-red-zone fixtures/sdl64/sdl64.c -o $d/native && $d/native > $d/native.txt || fail "the processor's lines did not build or run for this machine"
  cmp -s $d/native.txt <(head -"$(wc -l < $d/native.txt)" $expected) || { echo "this machine's processor says otherwise (< the processor):"; diff $d/native.txt <(head -"$(wc -l < $d/native.txt)" $expected); exit 1; }
  own="$(wc -l < $d/native.txt | tr -d ' ') of them this machine's own processor's"
fi
echo "$(wc -l < $expected | tr -d ' ') lines as they must be, with OpenGL's library and without it, $own"
