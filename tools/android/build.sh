#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/android/build.sh <apk>: the Android runtime's machine for one app (docs/android.md), into out/android-vm/root
# (recipes/android's input folder):
#   vmlinux          Linux 6.18 with recipes/android/kernel.config on top of recipes/linux's (tools/build-linux.sh)
#   initramfs.cpio   busybox, logd and dnsproxyd (tools/android/: Android's log and netd's DNS proxy, in their
#                    simplest forms) and /init (recipes/android/init)
#   disk.img         ext4: the system image's files the app's process opens (recipes/android/files.txt, the native
#                    oracle's trace, android/oracle.sh), the runtime's launcher, its host library for the machine and
#                    pisco.jar (android/build.sh), the app installed, the properties, the linker's configuration
# Needs the system image's root at ROOT (default ~/android-x86_64/root) as android/root-overlay.sh leaves it, musl,
# the NDK and sudo (the disk's files keep their owners).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
apk=$1; R=${ROOT:-$HOME/android-x86_64/root}; o=out/android-vm; mkdir -p $o/root
LINUX_CONFIG_EXTRA=$root/recipes/android/kernel.config KERNEL_ONLY=1 tools/build-linux.sh out/android-linux > /dev/null
cp out/android-linux/vmlinux $o/root/vmlinux
sh android/build.sh > /dev/null
for p in logd dnsproxyd; do "${MUSL:-$HOME/tools/musl-1.2.5}/bin/musl-gcc" -O2 -static -no-pie tools/android/$p.c -o $o/$p; done
cat > $o/initramfs.list <<L
dir /bin 755 0 0
dir /dev 755 0 0
nod /dev/console 600 0 0 c 5 1
file /bin/busybox $root/out/linux/root/busybox 755 0 0
file /bin/logd $root/$o/logd 755 0 0
file /bin/dnsproxyd $root/$o/dnsproxyd 755 0 0
file /init $root/recipes/android/init 755 0 0
L
out/android-linux/build/obj-6.18.65-android/usr/gen_init_cpio -t 0 $o/initramfs.list > $o/root/initramfs.cpio
# what the disk adds to the image's files
ov=$o/overlay; sudo rm -rf $ov; mkdir -p $ov/system/etc/pisco $ov/linkerconfig $ov/apex $ov/data/pisco/bin $ov/data/pisco/lib $ov/data/app
sudo cp -a $R/linkerconfig/. $ov/linkerconfig/; sudo cp $R/apex/apex-info-list.xml $ov/apex/
sudo cp $R/dev/__properties__ $ov/system/etc/pisco/properties
sudo cp $R/system/etc/public.libraries.txt $ov/system/etc/public.libraries.txt
cp out/android/bin/pisco-android $ov/data/pisco/bin/; cp out/android/lib-machine/libpisco_host.so $ov/data/pisco/lib/; cp out/android/pisco.jar $ov/data/pisco/
mkdir -p $ov/system/lib64; cp out/android/lib/libmedia_jni.so $ov/system/lib64/   # the stub android.media loads (android/build.sh); the natives are the launcher's (media.c)
pkg=$(out/android/dl-aapt2/aapt2 dump packagename "$apk")
mkdir -p $ov/data/app/$pkg/lib/x86_64; cp "$apk" $ov/data/app/$pkg/base.apk
t=$(mktemp -d); unzip -q "$apk" 'lib/x86_64/*' -d $t 2>/dev/null && cp $t/lib/x86_64/* $ov/data/app/$pkg/lib/x86_64/; rm -rf $t
mkdir -p $ov/data/user/0/$pkg $ov/data/user_de/0/$pkg $ov/data/pisco/host $ov/data/system $ov/data/misc $ov/data/local/tmp $ov/data/dalvik-cache; ln -sfn user/0 $ov/data/data
# fixtures/android-hello, ART's first program on the machine
h=$(mktemp -d); javac --release 11 -d $h fixtures/android-hello/Hello.java && java -cp "${D8_JAR:-$root/out/android-spike/dex2c/r8dl/r8-9.5.34.jar}" com.android.tools.r8.D8 --min-api 33 --output $h $h/*.class
cp $h/classes.dex $ov/data/local/tmp/hello.dex; rm -rf $h
# COMPILED=1: ART's compiled code (docs/android.md): the image's boot image, the app's odex if
# tools/android/app-odex.sh made one, and libart without nterp (tools/android/nterp-off.sh). The process then runs
# with -Xnoimage-dex2oat -Xnorelocate instead of -Xint -Ximage:/nonexistent.art
if [ -n "${COMPILED:-}" ]; then
  mkdir -p $ov/system/framework/x86_64 $ov/apex/com.android.art/lib64
  cp -a $R/system/framework/x86_64/boot* $ov/system/framework/x86_64/; cp $R/system/framework/boot-*.vdex $ov/system/framework/
  if sudo test -f $R/data/local/tmp/odex/base.odex; then
    mkdir -p $ov/data/app/$pkg/oat/x86_64; sudo cp $R/data/local/tmp/odex/base.odex $R/data/local/tmp/odex/base.vdex $ov/data/app/$pkg/oat/x86_64/
  fi
  tools/android/nterp-off.sh $R/apex/com.android.art/lib64/libart.so $ov/apex/com.android.art/lib64/libart.so > /dev/null
fi
sudo chown -R 0:0 $ov; sudo chown -R 10100:10100 $ov/data/user/0/$pkg $ov/data/user_de/0/$pkg $ov/data/pisco/host
# the environment of an app's process (android/run.sh's)
BCP=$(sed -n '/^A=/,/^done/p' android/run.sh | sed 's/^R=.*//' | bash -c 'set -eu; eval "$(cat)"; echo "$BCP"')
echo "PATH=/system/bin:/apex/com.android.art/bin ANDROID_ROOT=/system ANDROID_DATA=/data ANDROID_ART_ROOT=/apex/com.android.art ANDROID_I18N_ROOT=/apex/com.android.i18n ANDROID_TZDATA_ROOT=/apex/com.android.tzdata ANDROID_STORAGE=/storage EXTERNAL_STORAGE=/sdcard BOOTCLASSPATH=$BCP ANDROID_NO_USE_FWMARK_CLIENT=1 PISCO_UID=10100" | sudo tee $ov/system/etc/pisco/environment > /dev/null
sudo tools/android/mkdisk.sh "$R" recipes/android/files.txt $o/root/disk.img $ov
sudo chown "$(id -u)" $o/root/disk.img
echo "$o/root: vmlinux, initramfs.cpio, disk.img ($pkg)"
