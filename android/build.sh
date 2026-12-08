#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds the Android runtime's own parts into <repo>/out/android/:
#   bin/pisco-android      the launcher (NDK, x86_64, bionic)
#   lib/libpisco_host.so   the host interface, native backend (frames as PNG, input from a file)
#   lib-machine/libpisco_host.so  the same on PISCO's machine (port 0xE6, rt/android-x64/host.c)
#   pisco.jar              our Java (dex inside), run on the image's framework
#   test-app.apk           the test app (an Activity, a TextView, a Button)
# Needs: the NDK r25c (~/tools/ndk), a JDK (javac --release 11), the d8 jar named below, curl; aapt2, apksig and
# dex2jar are downloaded into out/android/ on first use. The image root (AROOT) gives the framework to compile against.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
OUT=$REPO/out/android
AROOT=${AROOT:-$HOME/android-x86_64/root}
NDK=${NDK:-$HOME/tools/ndk/android-ndk-r25c}
CC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android33-clang
D8_JAR=${D8_JAR:-$OUT/dl-r8/r8.jar}
JDK=$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")
mkdir -p "$OUT/bin" "$OUT/lib" "$OUT/tmp"

# aapt2, from Google's Maven, in a directory of its own.
AAPT2=$OUT/dl-aapt2/aapt2
if [ ! -x "$AAPT2" ]; then
  mkdir -p "$OUT/dl-aapt2"
  curl -sSfL -o "$OUT/dl-aapt2/aapt2.jar" \
    https://dl.google.com/android/maven2/com/android/tools/build/aapt2/8.7.3-12006047/aapt2-8.7.3-12006047-linux.jar
  (cd "$OUT/dl-aapt2" && unzip -oq aapt2.jar aapt2 && chmod +x aapt2)
fi

# The image's own framework as class files, to compile against (hidden APIs included, signatures exactly the
# image's): dex2jar, from GitHub, in a directory of its own.
# d8 (R8's jar, from Google's Maven repository)
if [ ! -f "$D8_JAR" ] && [ "$D8_JAR" = "$OUT/dl-r8/r8.jar" ]; then
  mkdir -p "$OUT/dl-r8"
  curl -sSfL -o "$D8_JAR" https://dl.google.com/android/maven2/com/android/tools/r8/9.5.34/r8-9.5.34.jar
fi

D2J=2.4.39
SDK=$OUT/sdk
if [ ! -f "$SDK/done" ]; then
  if [ ! -d "$OUT/dl-dex2jar/x" ]; then
    mkdir -p "$OUT/dl-dex2jar/x"
    curl -sSfL -o "$OUT/dl-dex2jar/dex-tools.zip" \
      https://github.com/ThexXTURBOXx/dex2jar/releases/download/$D2J/dex-tools-$D2J.zip
    (cd "$OUT/dl-dex2jar/x" && unzip -q ../dex-tools.zip)
  fi
  mkdir -p "$SDK"
  for j in system/framework/framework.jar system/framework/ext.jar apex/com.android.art/javalib/core-libart.jar \
    apex/com.android.art/javalib/core-oj.jar apex/com.android.tethering/javalib/framework-connectivity.jar; do
    JAVA_OPTS=-Xmx3g sh "$OUT/dl-dex2jar/x/dex-tools-$D2J/d2j-dex2jar.sh" -f -n \
      -o "$SDK/$(basename "$j" .jar)-classes.jar" "$AROOT/$j" > "$SDK/$(basename "$j").log" 2>&1
  done
  touch "$SDK/done"
fi
FRAMEWORK_CP=$(ls "$SDK"/*-classes.jar | paste -sd: -)
LIBS=""
for j in "$SDK"/*-classes.jar; do LIBS="$LIBS --lib $j"; done

# 1. Native: the host library, then the launcher linked to it.
CFLAGS="-O2 -Wall -Wextra -fPIC"
$CC $CFLAGS -shared -o "$OUT/lib/libpisco_host.so" "$HERE/launcher/host_native.c" -lz -llog
# the same interface on PISCO's machine (rt/android-x64/host.c), installed as libpisco_host.so on its disk
mkdir -p "$OUT/lib-machine"; $CC $CFLAGS -shared -o "$OUT/lib-machine/libpisco_host.so" "$HERE/launcher/host_machine.c" -llog
$CC $CFLAGS -o "$OUT/bin/pisco-android" "$HERE/launcher/launcher.c" "$HERE/launcher/media.c" -I"$HERE/launcher" \
  -L"$OUT/lib" -lpisco_host -ljnigraphics -ldl -Wl,-rpath,/data/pisco/lib
# a libmedia_jni.so with nothing in it: MediaCodec's and MediaCodecList's classes load it, and their natives are
# the launcher's (media.c); installed in /system/lib64 on the machine's disk
echo 'int pisco_media_jni_stub;' > "$OUT/tmp/media_jni.c"; $CC $CFLAGS -shared -o "$OUT/lib/libmedia_jni.so" "$OUT/tmp/media_jni.c"

# 2. Java: compiled against the image's own framework (class files made by dex2jar above), dexed by d8.
J=$OUT/tmp/java
rm -rf "$J" && mkdir -p "$J/classes"
javac -nowarn --release 11 -encoding UTF-8 -cp "$FRAMEWORK_CP" \
  -d "$J/classes" $(find "$HERE/java" -name '*.java')
(cd "$J/classes" && jar cf ../classes.jar .)
java -cp "$D8_JAR" com.android.tools.r8.D8 --release --min-api 33 $LIBS --lib "$JDK" --output "$J" "$J/classes.jar"
(cd "$J" && rm -f ../../pisco.jar && jar cf "$OUT/pisco.jar" classes.dex)

# 3. The test app: resources by aapt2 against the image's framework-res.apk, code by javac + d8.
T=$OUT/tmp/test-app
rm -rf "$T" && mkdir -p "$T/res" "$T/gen" "$T/classes"
"$AAPT2" compile --dir "$HERE/test-app/res" -o "$T/res.zip"
"$AAPT2" link -o "$T/base.apk" -I "$AROOT/system/framework/framework-res.apk" \
  --manifest "$HERE/test-app/AndroidManifest.xml" --java "$T/gen" --min-sdk-version 21 --target-sdk-version 33 \
  "$T/res.zip"
javac -nowarn --release 11 -cp "$FRAMEWORK_CP" -d "$T/classes" \
  $(find "$HERE/test-app/src" "$T/gen" -name '*.java')
(cd "$T/classes" && jar cf ../classes.jar .)
java -cp "$D8_JAR" com.android.tools.r8.D8 --release --min-api 21 $LIBS --lib "$JDK" --output "$T" "$T/classes.jar"
(cd "$T" && zip -q base.apk classes.dex)
# Signed (v1 to v3) with a key made here, by apksig from Google's Maven: the package manager reports the certificate.
APKSIG=$OUT/dl-apksig/apksig.jar
if [ ! -f "$APKSIG" ]; then
  mkdir -p "$OUT/dl-apksig"
  curl -sSfL -o "$APKSIG" https://dl.google.com/android/maven2/com/android/tools/build/apksig/8.7.3/apksig-8.7.3.jar
fi
[ -f "$OUT/debug.keystore" ] || keytool -genkeypair -keystore "$OUT/debug.keystore" -storetype PKCS12 -storepass android \
  -keypass android -alias pisco -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=PISCO test" >/dev/null 2>&1
java -cp "$APKSIG" "$HERE/test-app/SignApk.java" "$OUT/debug.keystore" android pisco "$T/base.apk" "$OUT/test-app.apk"
echo "built: $OUT/bin/pisco-android $OUT/lib/libpisco_host.so $OUT/pisco.jar $OUT/test-app.apk"
