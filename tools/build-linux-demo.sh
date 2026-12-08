#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-linux-demo.sh [out dir, default out/linux-demo]: the demo image's files (recipes/linux-demo, docs/linux.md):
# the kernel tools/build-linux.sh built (out/linux: run it first) and busybox's source it fetched, busybox with few
# applets, and sprout (fixtures/linux-sprout).
#   initramfs.cpio  /init (recipes/linux-demo/init), busybox and a link to it for each applet, /bin/sprout;
#                   uncompressed, written by the kernel's own gen_init_cpio
#   root/           the app's folder: vmlinux, initramfs.cpio, and the programs lifted with the kernel
# Environment: LINUX (tools/build-linux.sh's out dir, default out/linux), MUSL (musl's folder), TOOLS (default ~/tools).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$(mkdir -p "${1:-$root/out/linux-demo}" && cd "${1:-$root/out/linux-demo}" && pwd)
lx=${LINUX:-$root/out/linux}; V=6.18.65
src=$lx/src/busybox-1.36.1.tar.bz2; cpio=$lx/build/obj-$V/usr/gen_init_cpio
for f in "$lx/vmlinux" "$src" "$cpio"; do [ -f "$f" ] || { echo "build-linux-demo.sh: no $f (tools/build-linux.sh first)" >&2; exit 2; }; done
# busybox with only the applets the demo needs (the full one's 401 are 19 MB of the module's 92): its shell with line
# editing, and what /init and a look around use. Built as tools/build-busybox.sh builds it, from busybox's allnoconfig
T=${TOOLS:-$HOME/tools}; MUSL=${MUSL:-$T/musl-1.2.5}; HEADERS=$T/linux-headers-6.6-r0/include
APPLETS="ASH SH_IS_ASH BASH_IS_NONE ASH_JOB_CONTROL ASH_ALIAS ASH_GETOPTS ASH_CMDCMD ASH_ECHO ASH_PRINTF ASH_TEST ASH_OPTIMIZE_FOR_SIZE
  FEATURE_EDITING FEATURE_EDITING_HISTORY FEATURE_TAB_COMPLETION FEATURE_EDITING_FANCY_PROMPT FEATURE_SH_MATH SHELL_ASH
  MOUNT UMOUNT HOSTNAME SETSID CTTYHACK DD POWEROFF HALT REBOOT UPTIME PS FEATURE_PS_LONG DMESG FEATURE_DMESG_PRETTY HEAD TAIL LS FEATURE_LS_COLOR
  FEATURE_LS_COLOR_IS_DEFAULT FEATURE_LS_SORTFILES FEATURE_LS_TIMESTAMPS FEATURE_LS_USERNAME FEATURE_LS_FILETYPES FEATURE_LS_FOLLOWLINKS
  FEATURE_FANCY_HEAD FEATURE_FANCY_TAIL CAT RM MKDIR CP MV LN TOUCH ECHO PRINTF SLEEP CLEAR UNAME DATE DF FREE TOP KILL TRUE FALSE ENV WHICH GREP WC SORT UPTIME ID
  STAT DU TREE SEQ TEST TEST1 TEST2 STATIC BUSYBOX"
bbd=$out/build/busybox-1.36.1; bb=$bbd/busybox_unstripped
if [ ! -x "$bb" ]; then
  rm -rf "$bbd"; mkdir -p "$out/build"; tar -xjf "$src" -C "$out/build"; export SOURCE_DATE_EPOCH=0   # (its banner's date too)
  (cd "$bbd" && make allnoconfig > /dev/null 2>&1 && for a in $APPLETS; do sed -i "s/^# CONFIG_$a is not set\$/CONFIG_$a=y/" .config; done \
   && { yes "" || :; } | make oldconfig > /dev/null 2>&1 \
   && make -j "$(nproc)" CC="$MUSL/bin/musl-gcc" HOSTCC=gcc CONFIG_EXTRA_CFLAGS="-O2 -fno-stack-protector -isystem $HEADERS -ffile-prefix-map=$out=." EXTRA_LDFLAGS="-no-pie" busybox_unstripped > make.log 2>&1) \
   || { echo "build-linux-demo.sh: busybox did not build (see $bbd/make.log)" >&2; exit 1; }
fi
sp=$(MUSL=${MUSL:-$HOME/tools/musl-1.2.5} "$root/fixtures/linux-sprout/build.sh" "$out/build/sprout")
{ echo "dir /bin 755 0 0"; for d in dev proc sys tmp etc root; do echo "dir /$d 755 0 0"; done
  echo "nod /dev/console 600 0 0 c 5 1"
  echo "file /bin/busybox $bb 755 0 0"
  echo "file /bin/sprout $sp 755 0 0"
  for a in $("$bb" --list); do echo "slink /bin/$a busybox 777 0 0"; done
  echo "file /init $root/recipes/linux-demo/init 755 0 0"; } > "$out/initramfs.list"
"$cpio" -t 0 "$out/initramfs.list" > "$out/initramfs.cpio"
rm -rf "$out/root"; mkdir -p "$out/root"; cp "$lx/vmlinux" "$out/initramfs.cpio" "$out/root/"; cp "$bb" "$out/root/busybox"; cp "$sp" "$out/root/sprout"
echo "$out: initramfs.cpio ($(stat -c %s "$out/initramfs.cpio") bytes), root/"
