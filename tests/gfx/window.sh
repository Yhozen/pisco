#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/window.sh: the native host's window (SW_WINDOW, docs/native-host.md), on an X server that shows nothing (Xvfb).
# fixtures/vulkan/vkwindow.c, lifted, is driven by keys and a mouse the X server takes for real ones (tests/gfx/x11.mjs); looked
# at: the picture in the window and around it, what the app is told against what the same program said on Windows 11
# with the same input (fixtures/vulkan/window-expected.txt), a window made smaller, one that is closed, and an app that
# does not go then. Then tests/audio/ring.mjs with the add-on's sound reader in the worklet's place.
# Needs the add-on (tools/build-native-gpu.sh), a Vulkan driver that shows in an X window (Mesa's llvmpipe), Xvfb, and
# libxkbcommon-x11-0; what is not there is named, and the test fails for it. Environment: MINGW, VULKAN_HEADERS (build.sh).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"; d=out/vulkan; w=$d/wasm-vkwindow/app.wasm; fail=0
addon=${PISCO_NATIVE_GPU:-target/native-gpu/pisco-native-gpu-$(node -p 'process.platform + "-" + process.arch').node}
[ -f "$addon" ] || { echo "no $addon: tools/build-native-gpu.sh"; echo FAIL; exit 1; }
node tests/audio/ring.mjs native > $d.ring.txt || { grep -v '^ok' $d.ring.txt; fail=1; }; echo "the sound's reader: $(grep -c '^ok' $d.ring.txt) of $(grep -c '^ok\|^FAIL' $d.ring.txt) ok ($d.ring.txt)"
command -v Xvfb > /dev/null || { echo "no Xvfb"; echo FAIL; exit 1; }
NATIVE=0 fixtures/vulkan/build.sh $d > $d.build.log 2>&1 || { tail -5 $d.build.log; echo FAIL; exit 1; }
if [ ! -f $w ] || [ ! $w -nt $d/game/vkwindow.exe ] || [ -n "$(find rt bases/windows-x64 tools/build-app.sh target/release/lifter -newer $w -print 2>/dev/null | head -1)" ]; then
  BASE=windows-x64 tools/build-app.sh $d/game/vkwindow.exe $d/wasm-vkwindow > $d/build-vkwindow.log 2>&1 || { tail -5 $d/build-vkwindow.log; echo FAIL; exit 1; }
fi
# (the server chooses a free display and says which)
display=$(mktemp); Xvfb -displayfd 3 -ac -nolisten tcp -screen 0 1024x768x24 3> "$display" 2> $d/xvfb.log & x=$!; trap 'kill $x 2>/dev/null; rm -f "$display"' EXIT
for _ in $(seq 50); do [ -s "$display" ] && break; sleep 0.1; done; [ -s "$display" ] || { cat $d/xvfb.log; echo "Xvfb did not start"; echo FAIL; exit 1; }
env -u WAYLAND_DISPLAY timeout 90 node tests/gfx/window.mjs "$(cat "$display")" $w $d/game/vkwindow.exe || fail=1
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
