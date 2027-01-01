#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/winchild.sh: a 32-bit Windows program starts another beside it and waits for it (fixtures/win-child; the spec,
# docs/spec/platforms/windows.md#a-program-beside-the-exe), in Node. expected.txt is what it prints; on Windows it
# prints the same but for the program with no module, which Windows starts. Needs llvm-mingw (MINGW) and wasi-sdk.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"; T=out/winchild; mkdir -p $T
no() { echo "winchild: $*"; exit 1; }
cargo build -q --release -p pisco -p pisco-lifter || no "cargo build failed"
fixtures/win-child/build.sh $T || no "the fixture does not compile"
tools/build-app.sh $T/parent.exe $T/p > $T/p.log 2>&1 || no "parent.exe did not build ($T/p.log)"
tools/build-app.sh "$T/my child.exe" $T/c > $T/c.log 2>&1 || no "my child.exe did not build ($T/c.log)"
cp $T/c/app.wasm "$T/my child.exe.wasm"
SW_STRICT=1 timeout 300 node web/run-node.mjs $T/p/app.wasm $T/parent.exe > $T/run.txt 2>&1 || no "the run failed: $(tail -3 $T/run.txt)"
grep -v '^pisco: ' $T/run.txt | cmp -s - fixtures/win-child/expected.txt || { grep -v '^pisco: ' $T/run.txt | diff - fixtures/win-child/expected.txt | head; no "not the expected lines"; }
echo "winchild: 101 programs started and waited for, a missing one and one with no module refused"
