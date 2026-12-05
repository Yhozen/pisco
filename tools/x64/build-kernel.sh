#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-kernel.sh [--image] [src]: our fork of the x86-64 fork of unkernel (docs/research/x86-paths.md), from source.
# Our fork is the fork's commit BASE with tools/x64/patches/*.patch on top (kept here: we cannot host a fork on
# GitHub yet). src (default out/x64-fork/src) is a clone of the fork; it is checked out at BASE plus the patches, and
# refused if it has uncommitted changes. Builds with the fork's kernel/build.sh (x86-64 guest, no SMP): its LLVM lld
# and Binaryen on the first run (an hour or more), then the kernel and the base bundle. Needs the tools
# tools/x64/setup.sh puts on PATH (Zig 0.16, LLVM 22). Prints the bundle's path, for tests/x64.sh's KERNEL.
# --image: then the Debian amd64 image with X.Org on the framebuffer, xterm, twm, Xvfb and GTK 3's demos in it
# (vendor/build/distro-x64-gtk/debian.erofs: fetched from snapshot.debian.org, apt run in it on that kernel,
# about 20 minutes; needs mkfs.erofs's build tools and 2 GiB for that boot). The fork's page boots it:
# cd web && pnpm install && KW_KERNEL=../vendor/build/bundle-x64/unkernel.wasm
# KW_DISTROS=../vendor/build/distro-x64-gtk pnpm dev; then ?distro=debian&cpus=1&gpu=0 (x86-paths.md, section 10).
set -euo pipefail
image=; [ "${1:-}" = --image ] && { image=1; shift; }
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd); src=${1:-$root/out/x64-fork/src}
FORK=https://github.com/JeremySu0818/unkernel.git; BASE=e28415201a558a71ed9e90d27b1cfeb3a559a18c
export PATH="$HOME/tools/bin:$HOME/tools/zig-x86_64-linux-0.16.0:$HOME/tools/LLVM-22.1.8-Linux-X64/bin:$PATH:/usr/sbin:/sbin"
[ -d "$src/.git" ] || git clone -q --filter=blob:none -b x64-main "$FORK" "$src"
cd "$src"
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "$src has uncommitted changes; not touching it" >&2; exit 1; }
git cat-file -e "$BASE^{commit}" 2> /dev/null || git fetch -q origin x64-main
# (the patches applied on BASE, unless HEAD already is exactly that)
want=$(cat "$here"/patches/*.patch | sha256sum | cut -c1-16)
if [ "$(git config --get series.patches || true)" != "$BASE $want" ] || [ "$(git rev-list --count "$BASE..HEAD")" != \
  "$(ls "$here"/patches/*.patch | wc -l)" ]; then
  git -c advice.detachedHead=false checkout -q --detach "$BASE"
  git -c user.name=series-web -c user.email=series-web@localhost am -q --committer-date-is-author-date \
    "$here"/patches/*.patch
  git config series.patches "$BASE $want"
fi
export KW_ARCH=x64 KW_SMP=0 JOBS=${JOBS:-4}
[ -d vendor/build/lld22 ] || kernel/build.sh toolchain
[ -x vendor/toolchain/binaryen/bin/wasm-opt ] || kernel/build.sh binaryen
kernel/build.sh kernel >&2
kernel/build.sh base >&2
if [ -n "$image" ]; then
  KW_DISTRO_FORMATS=erofs KW_DEBIAN_VM_MEM=2048 KW_DISTRO_OUT="$src/vendor/build/distro-x64-gtk" \
  KW_DEBIAN_EXTRA="xvfb xauth x11-utils x11-apps librsvg2-common gtk-3-examples fonts-dejavu-core adwaita-icon-theme \
xterm twm xserver-xorg-core xserver-xorg-video-fbdev xserver-xorg-input-evdev" kernel/build.sh distro debian >&2
  echo "$src/vendor/build/distro-x64-gtk/debian.erofs"
fi
echo "$src/vendor/build/bundle-x64/unkernel.wasm"
