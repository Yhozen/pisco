#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The desktop's page into $SITE: bundled with unkernel's browser SDK (a source checkout) and wland's compositor.
#   SITE=dir UNKERNEL=checkout NODE_MODULES=dir (esbuild, wland) DISK=desktop.erofs FONT=InterVariable.ttf web/build.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${SITE:?}" "${UNKERNEL:?}" "${NODE_MODULES:?}" "${DISK:?}" "${FONT:?}"
mkdir -p "$SITE"
bundle() { NODE_PATH="$NODE_MODULES" "$NODE_MODULES/.bin/esbuild" "$1" --bundle --format=esm --platform=browser --target=es2023 --minify --log-level=error \
	--alias:unkernel-web="$UNKERNEL/js/web.ts" --external:./virgl.mjs --outfile="$SITE/$2"; }
bundle "$here/main.ts" app.js
# unkernel starts its workers by the URL of their source: each is bundled too, and the page's bundle pointed at it.
worker() { bundle "$UNKERNEL/js/web/$1.ts" "$2"; for f in app.js kernel-worker.js; do [ ! -f "$SITE/$f" ] || sed -i "s#\"./$1.ts\"#\"./$2\"#g" "$SITE/$f"; done; }
worker web-wasi-entry wasi-worker.js
worker web-worker-entry kernel-worker.js
cp "$here/index.html" "$here/style.css" "$SITE/"
cp "$NODE_MODULES/wland/dist/wland.wasm" "$SITE/"
cp "$FONT" "$SITE/inter.ttf"
cp "$UNKERNEL/vendor/build/kernel/vmlinux32.wasm" "$SITE/kernel.wasm"
cp "$UNKERNEL/vendor/build/initramfs/base.cpio" "$SITE/"
cp "$DISK" "$SITE/desktop.erofs"
rm -f "$SITE/desktop.snap.gz" # (drive.mjs snapshot makes it, and says so in config.json)
cat > "$SITE/config.json" <<X
{ "kernel": "kernel.wasm", "initrd": "base.cpio", "disk": "desktop.erofs",
  "memoryMiB": ${MEM:-512}, "doom": ${DOOM:-false}, "cmdline": "console=hvc0 rdinit=/init kw.user=player" }
X
