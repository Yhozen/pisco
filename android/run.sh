#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Runs the launcher in the image's root (chroot, so it needs sudo), with the environment an app process has:
#   run.sh [VM options] [MAIN.CLASS] [args...]      MAIN.CLASS defaults to pisco.android.Main
#   run.sh /data/app/pisco.testapp/base.apk         an app: the main class is filled in
#   run.sh --tool PROGRAM [args...]                 one of the image's programs instead (oatdump, dex2oat64, sh)
# ROOT (default ~/android-x86_64/root) is the tree root-overlay.sh prepared. STRACE="strace -f -o F" traces.
# in-root.sh does the chroot: it mounts /proc and bounds what a crash can start (see its header).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
A=/apex/com.android.art/javalib
BCP=$A/core-oj.jar:$A/core-libart.jar:$A/okhttp.jar:$A/bouncycastle.jar:$A/apache-xml.jar
BCP=$BCP:/system/framework/framework.jar:/system/framework/framework-graphics.jar:/system/framework/ext.jar
BCP=$BCP:/system/framework/telephony-common.jar:/system/framework/voip-common.jar:/system/framework/ims-common.jar
BCP=$BCP:/apex/com.android.i18n/javalib/core-icu4j.jar
for j in conscrypt/javalib/conscrypt.jar media/javalib/updatable-media.jar \
  mediaprovider/javalib/framework-mediaprovider.jar os.statsd/javalib/framework-statsd.jar \
  permission/javalib/framework-permission.jar permission/javalib/framework-permission-s.jar \
  scheduling/javalib/framework-scheduling.jar sdkext/javalib/framework-sdkextensions.jar \
  tethering/javalib/framework-connectivity.jar tethering/javalib/framework-connectivity-t.jar \
  tethering/javalib/framework-tethering.jar wifi/javalib/framework-wifi.jar uwb/javalib/framework-uwb.jar \
  btservices/javalib/framework-bluetooth.jar appsearch/javalib/framework-appsearch.jar \
  adservices/javalib/framework-adservices.jar adservices/javalib/framework-sdksandbox.jar \
  ondevicepersonalization/javalib/framework-ondevicepersonalization.jar ipsec/javalib/android.net.ipsec.ike.jar; do
  BCP=$BCP:/apex/com.android.$j
done
VMOPTS=""
while [ $# -gt 0 ]; do
  case "$1" in -X*|-D*|-verbose*) VMOPTS="$VMOPTS $1"; shift ;; *) break ;; esac
done
# The environment both get; the launcher's own variables follow it.
in_root() {
  exec sh "$HERE/in-root.sh" /system/bin/env -i PATH=/system/bin:/apex/com.android.art/bin \
    ANDROID_ROOT=/system ANDROID_DATA=/data ANDROID_ART_ROOT=/apex/com.android.art \
    ANDROID_I18N_ROOT=/apex/com.android.i18n ANDROID_TZDATA_ROOT=/apex/com.android.tzdata \
    BOOTCLASSPATH="$BCP" "$@"
}
case "${1:-}" in
  --tool) shift; [ $# -gt 0 ] || { echo "run.sh --tool PROGRAM [args...]" >&2; exit 2; }; in_root "$@" ;;
  *.apk) set -- pisco.android.Main "$@" ;;
  "") set -- pisco.android.Main ;;
esac
# shellcheck disable=SC2086
in_root ANDROID_STORAGE=/storage EXTERNAL_STORAGE=/sdcard ANDROID_NO_USE_FWMARK_CLIENT=1 \
  PISCO_UID="${PISCO_UID:-10100}" PISCO_HOST_DIR=/data/pisco/host PISCO_SCREEN="${PISCO_SCREEN:-960x540@160}" \
  ${PISCO_RUN_MS:+PISCO_RUN_MS=$PISCO_RUN_MS} ${PISCO_VERBOSE:+PISCO_VERBOSE=1} \
  /data/pisco/bin/pisco-android -Djava.class.path=/data/pisco/pisco.jar $VMOPTS "$@"
