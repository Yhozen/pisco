#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Build the desktop into WORK (README.md in this folder), in the same WORK as ../build.sh:
#   tools/multiisa/desktop/build.sh WORK [step...]
# Steps (default: all, in order): machine relay doom image modules site snapshot
# - machine: ../build.sh's `unkernel` and `guest` steps (the kernel, the base initramfs, the console programs)
# - relay: wland's relay for the guest, from source with wland-patches/
# - doom: Doom in a window, and its three translations by pisco (doom.sh)
# - image: Alpine's packages for the three ISAs in one erofs (mkimage.sh)
# - modules, site: esbuild, wland and playwright-core from npm; the page's files in WORK/site
# - snapshot: the machine booted once in headless Chrome and saved, for the page to resume
# Needs what ../build.sh needs, and mkfs.erofs, unprivileged user namespaces and google-chrome.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
WORK=$(mkdir -p "$1" && cd "$1" && pwd); shift
WLAND_TAG=v0.1.0-261208-e72f4c9
for step in ${*:-machine relay doom image modules site snapshot}; do
	echo "== $step"
	case $step in
	machine) "$here/../build.sh" "$WORK" unkernel guest ;;
	relay)
		if [ ! -d "$WORK/wland-src/.git" ]; then
			rm -rf "$WORK/wland-new" # (it has its name when the patches are in)
			git clone -q --branch "$WLAND_TAG" --depth 1 https://github.com/pithings/wland "$WORK/wland-new"
			git -C "$WORK/wland-new" -c user.name=multiisa -c user.email=multiisa@localhost am -q "$here"/wland-patches/*.patch
			mv "$WORK/wland-new" "$WORK/wland-src"
		fi
		(cd "$WORK/wland-src" && "${ZIG:-zig}" build release) ;;
	doom) # (../build.sh has a Doom of its own in WORK/doom)
		OUT=$WORK/desk/doom SRC=$WORK/src "$here/doom.sh" ;;
	image) # (WORK last: what follows it on the line would see the new one)
		GUEST=$WORK/guest WLANDR=$WORK/wland-src/zig-out/release/wlandr-linux-arm64 DOOM=$WORK/desk/doom \
			OUT=$WORK/desk/desktop.erofs WORK=$WORK/desk "$here/mkimage.sh" ;;
	modules) mkdir -p "$WORK/node" && npm install --prefix "$WORK/node" --no-audit --no-fund --silent \
		esbuild@0.25.12 "wland@${WLAND_TAG#v}" playwright-core@1.65.2 ;;
	site) SITE=$WORK/site UNKERNEL=$WORK/unkernel NODE_MODULES=$WORK/node/node_modules DISK=$WORK/desk/desktop.erofs \
			FONT=$WORK/desk/InterVariable.ttf DOOM=true "$here/web/build.sh" ;;
	snapshot) node "$here/web/drive.mjs" "$WORK/site" "$WORK/node" snapshot ;;
	*) echo "unknown step $step" >&2; exit 2 ;;
	esac
done
echo "serve it: node tools/multiisa/desktop/web/serve.mjs $WORK/site 8766"
