#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/longjmp64.sh: fixtures/longjmp64, setjmp and longjmp of a C runtime inside a 64-bit exe (MSVC's /MT), and unwinding through a
# function in two parts (a chained unwind record, the handler the whole function's), built with llvm-mingw, lifted and run in Node,
# strict: it must print fixtures/longjmp64/expected.txt, which is what the same exe prints on Windows 11. Environment: MINGW, JOBS.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; fi
d=out/longjmp64; expected=fixtures/longjmp64/expected.txt; mkdir -p $d
fail() { echo "$*"; exit 1; }
fixtures/longjmp64/build.sh $d > $d/build.log 2>&1 || fail "fixtures/longjmp64 did not compile ($d/build.log)"
JOBS=${JOBS:-2} BASE=windows-x64 tools/build-app.sh $d/longjmp64.exe $d/wasm > $d/lift.log 2>&1 || fail "fixtures/longjmp64 did not build ($d/lift.log)"
SW_STRICT=1 SW_CLOCK=16667 timeout 60 node web/run-node.mjs $d/wasm/app.wasm $d/longjmp64.exe > $d/got.txt 2>&1; rc=$?
[ $rc = 0 ] || fail "exit $rc: $d/got.txt"
cmp -s <(tr -d '\r' < $d/got.txt) $expected || { echo "it prints otherwise than $expected (< ours):"; diff <(tr -d '\r' < $d/got.txt) $expected | head -12; exit 1; }
echo "$(wc -l < $expected | tr -d ' ') lines as on Windows 11: a setjmp of the exe's own, jumps through a function in two parts, the registers setjmp saved"
