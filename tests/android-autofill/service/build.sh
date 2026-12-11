#!/bin/sh
# Builds the test autofill service APK with the SDK's tools (no Gradle): build.sh OUT_DIR
# Install: adb install -r OUT_DIR/autofilltest.apk
# Select:  adb shell settings put secure autofill_service works.airos.summit.autofilltest/.TestAutofillService
# Log:     adb logcat -s SummitAutofillTest
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-$HERE/out}
SDK=${ANDROID_HOME:-$HOME/android/sdk}
TOOLS=$SDK/build-tools/${BUILD_TOOLS:-36.0.0}
JAR=$SDK/platforms/android-36/android.jar
rm -rf "$OUT" && mkdir -p "$OUT/classes" "$OUT/res"
"$TOOLS/aapt2" compile --dir "$HERE/res" -o "$OUT/res.zip"
"$TOOLS/aapt2" link -I "$JAR" --manifest "$HERE/AndroidManifest.xml" -o "$OUT/base.apk" "$OUT/res.zip"
javac -source 17 -target 17 -cp "$JAR" -d "$OUT/classes" $(find "$HERE/src" -name '*.java')
"$TOOLS/d8" --min-api 33 --lib "$JAR" --output "$OUT" $(find "$OUT/classes" -name '*.class')
(cd "$OUT" && cp base.apk unsigned.apk && zip -q unsigned.apk classes.dex)
"$TOOLS/zipalign" -f 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
"$TOOLS/apksigner" sign --ks "$HOME/.android/debug.keystore" --ks-pass pass:android --out "$OUT/autofilltest.apk" "$OUT/aligned.apk"
echo "$OUT/autofilltest.apk"
