#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Runs an app's launcher activity under Robolectric with the network dead-ended, then counts what it loaded.
#   run.sh APK [OUT]      OUT defaults to <repo>/out/android-spike/robolectric
# ACTIVITY names the activity (default <package>.MainActivity, the package read from the manifest).
# Everything downloaded or derived from the APK goes under OUT (git-ignored). Needs java/javac (17+), curl, unzip.
# Set JADX to a jadx launcher to decode the manifest (default ~/tools/jadx/bin/jadx).
set -eu
APK=$(realpath "$1")
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../../.." && pwd)
OUT=$(realpath -m "${2:-$REPO/out/android-spike/robolectric}")
JADX=${JADX:-$HOME/tools/jadx/bin/jadx}
ROBO=4.18.1
ALL=13-robolectric-9030017
ALLI=$ALL-i7
D2J=2.4.39
mkdir -p "$OUT"
cd "$OUT"

# 1. Downloads, each in its own directory.
if [ ! -f dl-coursier/coursier.jar ]; then
  mkdir -p dl-coursier
  curl -sSfL -o dl-coursier/coursier.jar https://github.com/coursier/coursier/releases/download/v2.1.27/coursier.jar
fi
export COURSIER_CACHE="$OUT/dl-coursier/cache"
cs() { java -Xmx512m -jar dl-coursier/coursier.jar "$@"; }
if [ ! -s deps.txt ]; then
  # Robolectric needs androidx.test:monitor, published as an .aar: take its classes.jar.
  cs fetch -A jar,aar,bundle -r central -r google org.robolectric:robolectric:$ROBO junit:junit:4.13.2 > deps.raw
  mkdir -p aar && : > deps.txt
  while read -r f; do
    case "$f" in
      *.aar) n=aar/$(basename "$f" .aar).jar; unzip -p "$f" classes.jar > "$n"; realpath "$n" >> deps.txt ;;
      *) echo "$f" >> deps.txt ;;
    esac
  done < deps.raw
fi
[ -s android-all.txt ] || cs fetch --intransitive org.robolectric:android-all-instrumented:$ALLI org.robolectric:android-all:$ALL > android-all.txt
AA_I=$(grep instrumented android-all.txt)
AA=$(grep -v instrumented android-all.txt)
mkdir -p android-all-dir && ln -sf "$AA_I" android-all-dir/android-all-instrumented-$ALLI.jar
if [ ! -d dl-dex2jar/x ]; then
  mkdir -p dl-dex2jar/x
  curl -sSfL -o dl-dex2jar/dex-tools.zip https://github.com/ThexXTURBOXx/dex2jar/releases/download/$D2J/dex-tools-$D2J.zip
  (cd dl-dex2jar/x && unzip -q ../dex-tools.zip)
fi

# 2. The app: dex -> one jar, manifest -> text, test_config.properties naming them.
mkdir -p app
if [ ! -f app/app.jar ]; then
  (cd app && unzip -oq "$APK" 'classes*.dex')
  for d in app/classes*.dex; do
    JAVA_OPTS=-Xmx1500m sh dl-dex2jar/x/dex-tools-$D2J/d2j-dex2jar.sh -f -o "${d%.dex}.jar" "$d"
  done
  rm -rf app/merged && mkdir app/merged
  for j in app/classes*.jar; do (cd app/merged && unzip -oq "../$(basename "$j")"); done
  (cd app/merged && jar cf ../app.jar .) && rm -rf app/merged
fi
if [ ! -f app/manifest.xml ]; then
  "$JADX" --no-src -d app/jadx-res "$APK" > app/jadx.log 2>&1 || true
  cp app/jadx-res/resources/AndroidManifest.xml app/manifest.xml
fi
mkdir -p app/assets && (cd app/assets && unzip -oq "$APK" 'assets/*' && true)
PKG=$(grep -o ' package="[^"]*"' app/manifest.xml | head -1 | cut -d'"' -f2)
mkdir -p cfg/com/android/tools
cat > cfg/com/android/tools/test_config.properties <<CFG
android_merged_manifest=$OUT/app/manifest.xml
android_resource_apk=$APK
android_merged_assets=$OUT/app/assets/assets
android_custom_package=$PKG
CFG

# 3. Compile the harness.
CP=$(paste -sd: deps.txt)
rm -rf classes && mkdir -p classes/META-INF/services
javac -nowarn -d classes -cp "$CP:$AA:app/app.jar" $(find "$HERE/src" -name '*.java')
echo pisco.spike.DeadNet > classes/META-INF/services/java.net.spi.InetAddressResolverProvider

# 4. Run. Heap capped at 2 GiB; class loads logged for the census.
RUN=run && rm -rf $RUN && mkdir -p $RUN
set +e
java -Xmx2g -XX:+UseSerialGC \
  -Xlog:class+load=info:file=$RUN/class-load.log \
  -Dspike.out="$OUT/$RUN" -Dspike.activity="${ACTIVITY:-$PKG.MainActivity}" \
  -Drobolectric.offline=true -Drobolectric.dependency.dir="$OUT/android-all-dir" \
  -Drobolectric.logging=stdout -Drobolectric.logging.enabled=true \
  ${SPIKE_JAVA_OPTS:-} \
  -cp "classes:cfg:$CP:app/app.jar:$AA" pisco.spike.Harness 2>&1 | tee $RUN/console.txt
set -e

# 5. Census of what was loaded.
java -Xmx1g -cp "classes:$CP" pisco.spike.Census $RUN/class-load.log "$AA" "$AA_I" app/app.jar \
  "$(grep shadows-framework deps.txt)" > $RUN/census.txt
cat $RUN/census.txt
