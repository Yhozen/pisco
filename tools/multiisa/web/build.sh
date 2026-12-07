#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# Build the demo page into $SITE: the app bundled with the unkernel browser
# SDK from a source checkout (esbuild), xterm.js, and copies of the kernel,
# the initramfs and the snapshot.
#   SITE=dir UNKERNEL=checkout NODE_MODULES=dir (esbuild, @xterm/*) \
#   KERNEL=vmlinux32.wasm INITRD=file.cpio SNAP=file.snap RESULTS=results.json [WAD=freedoom1.wad] [DOOM_FILES=dir] web/build.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${SITE:?}" "${UNKERNEL:?}" "${NODE_MODULES:?}" "${KERNEL:?}" "${INITRD:?}" "${SNAP:?}"
mkdir -p "$SITE"
NODE_PATH="$NODE_MODULES" "$NODE_MODULES/.bin/esbuild" "$here/app.ts" --bundle --format=esm --platform=browser --target=es2023 \
	--alias:unkernel-web="$UNKERNEL/js/web.ts" --log-level=error --outfile="$SITE/app.js" \
	--external:./virgl.mjs --minify
# The WASI program worker (unkernel js/web/wasi.ts starts it by URL): bundled on its own, and the bundle's
# URL of it pointed there.
NODE_PATH="$NODE_MODULES" "$NODE_MODULES/.bin/esbuild" "$UNKERNEL/js/web/web-wasi-entry.ts" --bundle --format=esm --platform=browser \
	--target=es2023 --log-level=error --outfile="$SITE/wasi-worker.js" --minify
grep -q '"./web-wasi-entry.ts"' "$SITE/app.js"
sed -i 's#"./web-wasi-entry.ts"#"./wasi-worker.js"#' "$SITE/app.js"
# The kernel worker (createKernel({ worker: true }): the page's forks run in one each), the same way.
NODE_PATH="$NODE_MODULES" "$NODE_MODULES/.bin/esbuild" "$UNKERNEL/js/web/web-worker-entry.ts" --bundle --format=esm --platform=browser \
	--target=es2023 --log-level=error --outfile="$SITE/kernel-worker.js" --minify --external:./virgl.mjs
grep -q '"./web-worker-entry.ts"' "$SITE/app.js"
sed -i 's#"./web-worker-entry.ts"#"./kernel-worker.js"#' "$SITE/app.js"
cp "$here/index.html" "$here/style.css" "$SITE/"
cp "$NODE_MODULES/@xterm/xterm/css/xterm.css" "$SITE/"
cp "$KERNEL" "$SITE/kernel.wasm"
cp "$INITRD" "$SITE/initrd.cpio"
cp "$SNAP" "$SITE/multiisa.snap"
gzip -6 -n -c "$SNAP" > "$SITE/multiisa.snap.gz"
[ -z "${RESULTS:-}" ] || cp "$RESULTS" "$SITE/results.json"
# Freedoom (BSD-3-Clause), mounted in the guest at /wad by the page for doom3.
[ -z "${WAD:-}" ] || cp "$WAD" "$SITE/freedoom1.wad"
# mkinitrd.sh's DOOM_FILES: Doom's programs, mounted beside the WAD (the guest has links to /wad/doom-*).
if [ -n "${DOOM_FILES:-}" ]; then rm -rf "$SITE/doom"; mkdir -p "$SITE/doom"; cp "$DOOM_FILES"/* "$SITE/doom/"; (cd "$SITE/doom" && ls) > "$SITE/doom/index.txt"; fi
ls -la "$SITE"
