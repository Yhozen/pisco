#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/window.sh: the native host's window (SW_WINDOW, docs/native-host.md), on an X server that shows nothing (Xvfb).
# fixtures/vulkan/vkwindow.c, lifted, is driven by keys and a mouse the X server takes for real ones (tests/gfx/x11.mjs); looked
# at: the picture in the window and around it, what the app is told against what the same program said on Windows 11
# with the same input (fixtures/vulkan/window-expected.txt), a window made smaller, one that is closed, and an app that
# does not go then; and PISCO Play's way to the window: the program's image installed from its folder and started through
# pisco serve (docs/spec/local.md#a-window-of-its-own). Then tests/audio/ring.mjs with the add-on's sound reader in the worklet's place.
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
# its image, for PISCO Play's way: on the native host it gets --deaf from its recipe
rm -rf $d/window-recipe $d/window-app $d/window-image $d/window-home; mkdir -p $d/window-recipe $d/window-app; cp $d/game/vkwindow.exe $d/window-app/
printf '# written by tests/gfx/window.sh\nschema = 1\nname = "vkwindow"\nfrom = "base/windows-x64:1"\n[about]\ndisplay_name = "A window"\n[[input]]\nid = "app"\nkind = "folder"\nfile = "../window-app"\nbuilt_by = "fixtures/vulkan"\n[[extract]]\nkind = "folder"\ninput = "app"\napp = '"'"'C:\\vkwindow'"'"'\n[run]\nexe = '"'"'C:\\vkwindow\\vkwindow.exe'"'"'\ndisplay = "320x240"\nnative = ["--deaf"]\n' > $d/window-recipe/recipe.toml
cargo build -q --release -p pisco -p pisco-lifter && target/release/pisco build $d/window-recipe --out $d/window-image > $d/window-image.log 2>&1 &&
  PISCO_HOME=$d/window-home target/release/pisco install $d/window-image >> $d/window-image.log 2>&1 || { tail -3 $d/window-image.log; echo "its image was not built or not installed ($d/window-image.log)"; echo FAIL; exit 1; }
# (the server chooses a free display and says which)
display=$(mktemp); Xvfb -displayfd 3 -ac -nolisten tcp -screen 0 1024x768x24 3> "$display" 2> $d/xvfb.log & x=$!; trap 'kill $x 2>/dev/null; rm -f "$display"' EXIT
for _ in $(seq 50); do [ -s "$display" ] && break; sleep 0.1; done; [ -s "$display" ] || { cat $d/xvfb.log; echo "Xvfb did not start"; echo FAIL; exit 1; }
env -u WAYLAND_DISPLAY timeout 90 node tests/gfx/window.mjs "$(cat "$display")" $w $d/game/vkwindow.exe target/release/pisco $d/window-home || fail=1
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
