#!/usr/bin/env bash
# GTA III AML: re3 Android port + AML (AndroidModLoader) -> gta3aml/GTA3-AML.apk
#
# Needs: JAVA_HOME (17+), ANDROID_HOME (platform 35, build-tools 35, cmake 3.22.1), NDK_HOME (r27+, r30 tested),
#        git, python3. Optional: KEYSTORE + KEYPASS (+ KEYALIAS) to sign with your own key.
# Env:   VERSION (default 1.0.0), VERSION_CODE (default 1), WORK (default gta3aml/work), OUT_APK.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-$HERE/work}"
VERSION="${VERSION:-1.0.0}"
VERSION_CODE="${VERSION_CODE:-1}"
OUT_APK="${OUT_APK:-$HERE/GTA3-AML.apk}"
: "${NDK_HOME:?set NDK_HOME to an Android NDK (r27 or newer)}"

# Pinned sources (bump here when updating)
PORT_REPO=https://github.com/codepdbh/re3-android-port-evolved   # re3 (GTA III) Android port, SDL2 + touch controls
PORT_SHA=0219ec7dfc9a823afeab8a7cca6a7e1c6899e8cd                 # v1.0.7
AML_REPO=https://github.com/ThirtyFoxMCx00E1/AndroidModLoader
AML_SHA=3ef5c918ec855f3db5e3a216dcb176e209b89922                  # AML Core 1.4.1

fetch() { # dir repo sha
  if [ ! -d "$1/.git" ]; then
    git init -q "$1"; git -C "$1" remote add origin "$2"
  fi
  git -C "$1" fetch -q --depth 1 origin "$3"
  git -C "$1" checkout -q --force FETCH_HEAD
  git -C "$1" clean -qfdx
}
mkdir -p "$WORK"

echo "== 1/4 AML from $AML_REPO @ ${AML_SHA:0:7}"
fetch "$WORK/aml" "$AML_REPO" "$AML_SHA"
git -C "$WORK/aml" submodule update -q --init --recursive --depth 1
# NDK r27+/r30: no -mfloat-abi / -mthumb on arm64, no PAGE_SIZE macro on arm64 (16 KB pages)
for mk in "$WORK/aml/Android.mk" "$WORK/aml/ARMPatch/armpatch_src/Android.mk"; do
  sed -i 's/-mfloat-abi=softfp//g; s/ -mthumb//g' "$mk"
done
( cd "$WORK/aml"
  "$NDK_HOME/ndk-build" -s NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=ARMPatch/armpatch_src/Android.mk \
      NDK_APPLICATION_MK=ARMPatch/armpatch_src/Application.mk NDK_DEBUG=0 APP_CFLAGS=-DPAGE_SIZE=4096 -j"$(nproc)"
  "$NDK_HOME/ndk-build" -s NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk \
      NDK_APPLICATION_MK=Application.mk NDK_DEBUG=0 -j"$(nproc)" )

echo "== 2/4 re3 Android port from $PORT_REPO @ ${PORT_SHA:0:7}"
fetch "$WORK/re3" "$PORT_REPO" "$PORT_SHA"
git -C "$WORK/re3" submodule update -q --init --depth 1 vendor/librw

echo "== 3/4 GTA III AML overlay $VERSION ($VERSION_CODE)"
( cd "$WORK/re3" && python3 "$HERE/overlay.py" "$VERSION" "$VERSION_CODE" )
for abi in armeabi-v7a arm64-v8a; do
  cp "$WORK/aml/libs/$abi/libAML.so" "$WORK/re3/android/launcher/app/jniLibs/$abi/libAML.so"
done
cp "$HERE/mods_README.txt" "$WORK/re3/android/launcher/app/src/main/assets/AML_mods_README.txt"

echo "== 4/4 Gradle assembleStandardRelease"
( cd "$WORK/re3/android/launcher"
  chmod +x gradlew
  NDK_VER=$(sed -n 's/^Pkg.Revision *= *//p' "$NDK_HOME/source.properties" | tr -d ' \r')
  GTA3AML_NDK="$NDK_HOME" GTA3AML_NDK_VER="$NDK_VER" ./gradlew -q --no-daemon assembleStandardRelease )
APK=$(ls "$WORK"/re3/android/launcher/app/build/outputs/apk/standard/release/*.apk | head -1)

if [ -n "${KEYSTORE:-}" ] && [ -n "${KEYPASS:-}" ]; then
  BT=$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1)
  "$BT/apksigner" sign --ks "$KEYSTORE" --ks-pass "pass:$KEYPASS" ${KEYALIAS:+--ks-key-alias "$KEYALIAS"} \
      --out "$OUT_APK" "$APK"
  echo "signed with KEYSTORE"
else
  cp "$APK" "$OUT_APK"   # Gradle debug key
fi
ls -la "$OUT_APK"
