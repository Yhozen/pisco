# SPDX-License-Identifier: GPL-2.0-or-later
# Extract the inputs of an app's census, without mounting anything.
#   sh extract.sh APK SYSTEM_IMG DATA_IMG OUT
# APK: the app's apk. SYSTEM_IMG: Android 13 system.img (ext4, flattened apexes).
# DATA_IMG: the userdata image; only the app's primary.prof is read from it.
# OUT: output directory (out/android-spike/census, git-ignored).
set -eu
apk=$1 sys=$2 data=$3 out=$4
mkdir -p "$out/apk" "$out/boot" "$out/prof"
unzip -oq "$apk" 'classes*.dex' AndroidManifest.xml 'META-INF/*.version' '*.properties' \
  'assets/dexopt/*' -d "$out/apk"
# The binary manifest, decoded by jadx (resources only, no sources).
~/tools/jadx/bin/jadx --no-src -d "$out/jadx-res" "$apk" >/dev/null 2>&1 || true
pkg=$(grep -o ' package="[^"]*"' "$out/jadx-res/resources/AndroidManifest.xml" | head -1 | cut -d'"' -f2)
# Only this one file is read from the user's data image.
debugfs -R "dump /misc/profiles/cur/0/$pkg/primary.prof $out/prof/primary.prof" "$data"
# The boot classpath of Android 13 (from etc/classpaths/bootclasspath.pb in system and apexes).
for p in \
  apex/com.android.art/javalib/core-oj.jar apex/com.android.art/javalib/core-libart.jar \
  apex/com.android.art/javalib/okhttp.jar apex/com.android.art/javalib/bouncycastle.jar \
  apex/com.android.art/javalib/apache-xml.jar \
  framework/framework.jar framework/framework-graphics.jar framework/ext.jar \
  framework/telephony-common.jar framework/voip-common.jar framework/ims-common.jar \
  apex/com.android.i18n/javalib/core-icu4j.jar \
  apex/com.android.conscrypt/javalib/conscrypt.jar apex/com.android.media/javalib/updatable-media.jar \
  apex/com.android.mediaprovider/javalib/framework-mediaprovider.jar \
  apex/com.android.os.statsd/javalib/framework-statsd.jar \
  apex/com.android.permission/javalib/framework-permission.jar \
  apex/com.android.permission/javalib/framework-permission-s.jar \
  apex/com.android.scheduling/javalib/framework-scheduling.jar \
  apex/com.android.sdkext/javalib/framework-sdkextensions.jar \
  apex/com.android.tethering/javalib/framework-connectivity.jar \
  apex/com.android.tethering/javalib/framework-connectivity-t.jar \
  apex/com.android.tethering/javalib/framework-tethering.jar \
  apex/com.android.wifi/javalib/framework-wifi.jar \
  apex/com.android.appsearch/javalib/framework-appsearch.jar \
  apex/com.android.adservices/javalib/framework-adservices.jar \
  apex/com.android.adservices/javalib/framework-sdksandbox.jar \
  apex/com.android.ondevicepersonalization/javalib/framework-ondevicepersonalization.jar \
  apex/com.android.uwb/javalib/framework-uwb.jar \
  apex/com.android.btservices/javalib/framework-bluetooth.jar \
  apex/com.android.ipsec/javalib/android.net.ipsec.ike.jar
do
  n=$(basename "$p")
  debugfs -R "dump /system/$p $out/boot/$n" "$sys" 2>/dev/null
  echo "$n" >> "$out/boot/order.tmp"
done
mv "$out/boot/order.tmp" "$out/boot/order.txt"
for j in "$out"/boot/*.jar; do
  d="${j%.jar}"; mkdir -p "$d"; unzip -oq "$j" 'classes*.dex' -d "$d" || echo "no dex in $j"
done
