#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-linux.sh [out dir, default out/linux]: the Linux app's files (docs/linux.md). Nothing of them is in the
# repository:
#   vmlinux         Linux 6.18.65 (GPL-2.0-only), built from kernel.org's source with recipes/linux/kernel.config on
#                   top of the kernel's own tinyconfig, without jump tables (KCFLAGS): what the lifter reads
#   bzImage         the same kernel as a boot loader takes it: what QEMU boots (tools/oracle-qemu)
#   config          the configuration it was built with
#   initramfs.cpio  /init (recipes/linux/init), busybox (tools/build-busybox.sh) and a link to it for each applet,
#                   and /bin/hello (fixtures/linux-hello: a second program at busybox's addresses), uncompressed,
#                   written by the kernel's own gen_init_cpio
#   root/           the app's folder (recipes/linux): vmlinux, initramfs.cpio, and the programs lifted with the
#                   kernel (busybox, hello)
# The source is fetched once and checked by sha256. The build names no user, host or time, so two builds on one
# machine give the same files.
# Needs gcc, make, flex, bison, bc and libelf's headers (tools/setup-toolchain.sh kernel says which are missing),
# and musl for busybox. Environment: JOBS (default: every CPU), LINUX_VERSION and LINUX_SHA256 (another release),
# KERNEL_ONLY=1 (stop after the kernel), LINUX_CONFIG_EXTRA (a second fragment on top of the first, as the Android
# runtime's recipes/android/kernel.config: its kernel is then built apart, in that out dir).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$(mkdir -p "${1:-$root/out/linux}" && cd "${1:-$root/out/linux}" && pwd)
V=${LINUX_VERSION:-6.18.65}; SHA=${LINUX_SHA256:-c92606f956f09dc50b5a0e2af9e86763fce27ada1647de97f8d1ac8cfc95801d}
JOBS=${JOBS:-$(nproc)}
for t in gcc make flex bison bc; do command -v $t > /dev/null || { echo "build-linux.sh: $t is missing (tools/setup-toolchain.sh kernel)" >&2; exit 2; }; done
src=$out/build/linux-$V; obj=$out/build/obj-$V
# another out dir builds from the source out/linux has already unpacked
[ -f "$src/Makefile" ] || [ ! -f "$root/out/linux/build/linux-$V/Makefile" ] || src=$root/out/linux/build/linux-$V
if [ ! -f "$src/Makefile" ]; then
  f=$out/src/linux-$V.tar.xz; mkdir -p "$out/src" "$out/build"
  [ -f "$f" ] || { curl -fsSL -o "$f.part" "https://cdn.kernel.org/pub/linux/kernel/v${V%%.*}.x/linux-$V.tar.xz"; echo "$SHA  $f.part" | sha256sum -c --quiet; mv "$f.part" "$f"; }
  rm -rf "$src"; tar -xJf "$f" -C "$out/build"
fi
export KBUILD_BUILD_TIMESTAMP='Thu Jan  1 00:00:00 UTC 1970' KBUILD_BUILD_USER=pisco KBUILD_BUILD_HOST=pisco KBUILD_BUILD_VERSION=1 SOURCE_DATE_EPOCH=0
mk() { make -C "$src" O="$obj" ARCH=x86_64 "$@"; }
want=$root/recipes/linux/kernel.config; extra=${LINUX_CONFIG_EXTRA:-}
if [ -n "$extra" ]; then obj=$out/build/obj-$V-$(basename "$(dirname "$extra")"); cat "$want" "$extra" > "$out/kernel.config"; want=$out/kernel.config; fi
if [ ! -f "$obj/.config" ] || [ "$want" -nt "$obj/.config" ]; then
  mkdir -p "$obj"; mk tinyconfig > "$out/config.log" 2>&1
  (cd "$obj" && "$src/scripts/kconfig/merge_config.sh" -m -O . .config "$want" >> "$out/config.log" 2>&1)
  mk olddefconfig >> "$out/config.log" 2>&1
fi
# every line of the recipe's configuration must be in the kernel's, as written (an option's last line, when the
# second fragment sets it again)
last=$(awk '{ n = $0; sub(/^# /, "", n); sub(/[= ].*/, "", n) } n ~ /^CONFIG_/ { at[n] = NR } { l[NR] = $0; k[NR] = n } END { for (i = 1; i <= NR; i++) if (!(k[i] ~ /^CONFIG_/) || at[k[i]] == i) print l[i] }' "$want")
bad=0
while IFS= read -r line; do
  case $line in
    CONFIG_*=*) grep -qxF "$line" "$obj/.config" || { echo "build-linux.sh: the kernel did not take $line" >&2; bad=1; } ;;
    "# CONFIG_"*" is not set") n=${line#\# }; n=${n% is not set}; ! grep -q "^$n=" "$obj/.config" || { echo "build-linux.sh: the kernel kept $(grep "^$n=" "$obj/.config") ($line)" >&2; bad=1; } ;;
  esac
done <<< "$last"
[ $bad = 0 ] || exit 1
mk -j "$JOBS" KCFLAGS=-fno-jump-tables vmlinux bzImage > "$out/make.log" 2>&1 || { echo "build-linux.sh: the kernel did not build (see $out/make.log)" >&2; tail -5 "$out/make.log" >&2; exit 1; }
cp "$obj/vmlinux" "$out/vmlinux"; cp "$obj/arch/x86/boot/bzImage" "$out/bzImage"; cp "$obj/.config" "$out/config"
# KERNEL_ONLY=1: the kernel alone (and gen_init_cpio, $obj/usr), no programs (tools/tabc-poc builds its own initramfs)
[ "${KERNEL_ONLY:-}" != 1 ] || { echo "$out: vmlinux ($(stat -c %s "$out/vmlinux") bytes), bzImage"; exit 0; }

# the initramfs: a list for gen_init_cpio (every file owned by root, at time 0)
bb=$("$root/tools/build-busybox.sh" "$out")
MUSL=${MUSL:-$HOME/tools/musl-1.2.5} "$root/fixtures/linux-hello/build.sh" "$out/build/hello" > /dev/null; hello=$out/build/hello/hello
# fastfetch 2.71.0 (MIT), static (tools/build-fastfetch.sh): a real program that reads the kernel's /proc and /sys
ff=$root/out/fastfetch/fastfetch; [ -x "$ff" ] || "$root/tools/build-fastfetch.sh" > /dev/null
# cowsay 3.8.4 on perl 5.44.0 (tools/build-cowsay.sh): perl, the modules cowsay loads (perl names them: %INC), the cows
cr=$root/out/cowsay/root; [ -x "$cr/usr/bin/perl" ] || "$root/tools/build-cowsay.sh" > /dev/null
# bash 5.2.37 (GPL-3.0-or-later; tools/build-bash.sh): a program in a module of its own, not linked with the kernel
bash_=$("$root/tools/build-bash.sh" "$out")
# fixtures/linux-proc's program: in the initramfs only, lifted by no build (the host lifts it when it first runs)
proc=$(MUSL=${MUSL:-$HOME/tools/musl-1.2.5} "$root/fixtures/linux-proc/build.sh" "$out/build/proc")
# a distribution's program: Alpine 3.24.4's busybox (GPL-2.0-only), dynamically linked and position-independent, with
# its loader and C library, musl's ld-musl (MIT): from Alpine's minirootfs, checked by sha256
af=$out/src/alpine-minirootfs-3.24.4-x86_64.tar.gz
[ -f "$af" ] || { curl -fsSL -o "$af.part" https://dl-cdn.alpinelinux.org/alpine/v3.24/releases/x86_64/alpine-minirootfs-3.24.4-x86_64.tar.gz
  echo "cdaa38cb8de3537967ee5b6c9b6cd00cc962da2b018e6eea48696bb274923012  $af.part" | sha256sum -c --quiet; mv "$af.part" "$af"; }
al=$out/build/alpine; rm -rf "$al"; mkdir -p "$al"; tar -xzf "$af" -C "$al" ./bin/busybox ./lib/ld-musl-x86_64.so.1
# fixtures/linux-dyn: a program of our own with libraries of its own, one it is linked against and one it opens
dyn=$(MUSL=${MUSL:-$HOME/tools/musl-1.2.5} "$root/fixtures/linux-dyn/build.sh" "$out/build/dyn" "$al/lib/ld-musl-x86_64.so.1")
mods=$(cd "$cr" && PERL5LIB=$cr/usr/lib/perl5/5.44.0/x86_64-linux:$cr/usr/lib/perl5/5.44.0 COWPATH=$cr/usr/share/cowsay/cows ./usr/bin/perl \
  -e 'BEGIN { @ARGV = ("moo") } open STDOUT, ">", "/dev/null"; do "./usr/bin/cowsay"; print STDERR "$_\n" for sort values %INC' 2>&1 >/dev/null | grep "^$cr/usr/lib/" | sed "s|^$cr/||")
{ echo "dir /bin 755 0 0"; for d in dev proc sys tmp etc root; do echo "dir /$d 755 0 0"; done
  echo "nod /dev/console 600 0 0 c 5 1"
  echo "file /bin/busybox $bb 755 0 0"
  echo "file /bin/hello $hello 755 0 0"
  echo "file /bin/fastfetch $ff 755 0 0"
  echo "file /bin/bash $bash_ 755 0 0"
  echo "file /bin/proc $proc 755 0 0"
  echo "dir /lib 755 0 0"; echo "dir /alpine 755 0 0"
  echo "file /lib/ld-musl-x86_64.so.1 $al/lib/ld-musl-x86_64.so.1 755 0 0"; echo "slink /lib/libc.musl-x86_64.so.1 ld-musl-x86_64.so.1 777 0 0"
  echo "file /alpine/busybox $al/bin/busybox 755 0 0"
  echo "file /bin/dyn $dyn/dyn 755 0 0"; echo "file /lib/libgreet.so $dyn/libgreet.so 755 0 0"; echo "file /lib/libplug.so $dyn/libplug.so 755 0 0"
  for d in usr usr/bin usr/lib usr/share usr/share/cowsay usr/share/cowsay/cows; do echo "dir /$d 755 0 0"; done
  echo "file /usr/bin/perl $cr/usr/bin/perl 755 0 0"; echo "file /usr/bin/cowsay $cr/usr/bin/cowsay 755 0 0"; echo "slink /usr/bin/env /bin/busybox 777 0 0"
  for c in "$cr"/usr/share/cowsay/cows/*.cow; do echo "file /usr/share/cowsay/cows/$(basename "$c") $c 644 0 0"; done
  for m in $mods; do d=$(dirname "$m"); while [ "$d" != usr/lib ] && [ "$d" != . ]; do echo "dir /$d 755 0 0"; d=$(dirname "$d"); done; done | sort -u
  for m in $mods; do echo "file /$m $cr/$m 644 0 0"; done
  for a in $("$bb" --list); do echo "slink /bin/$a busybox 777 0 0"; done
  echo "file /init $root/recipes/linux/init 755 0 0"; } > "$out/initramfs.list"
"$obj/usr/gen_init_cpio" -t 0 "$out/initramfs.list" > "$out/initramfs.cpio"
rm -rf "$out/root"; mkdir -p "$out/root"; cp "$out/vmlinux" "$out/initramfs.cpio" "$out/root/"; cp "$bb" "$out/root/busybox"; cp "$hello" "$out/root/hello"; cp "$ff" "$out/root/fastfetch"; cp "$cr/usr/bin/perl" "$out/root/perl"; cp "$bash_" "$out/root/bash"
echo "$out: vmlinux ($(stat -c %s "$out/vmlinux") bytes), bzImage, initramfs.cpio ($(stat -c %s "$out/initramfs.cpio") bytes), root/"
