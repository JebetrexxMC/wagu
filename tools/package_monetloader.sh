#!/usr/bin/env bash
# MP 5.02.83: MP + separate MonetLoader package (MP-<ver>-MonetLoader.zip).
# libMP32.so / libMP64.so are copied unchanged from the GitHub release. libMonetLoader32.so / libMonetLoader64.so are
# MonetLoaderOSS built locally with the Android NDK (no CI). moonloader/ is the whole folder from the release's full zip.
# Usage: ANDROID_NDK_HOME=/path/to/android-ndk-r27c tools/package_monetloader.sh 5.02.83
set -euo pipefail
VER=${1:?version, e.g. 5.02.83}
NDK=${ANDROID_NDK_HOME:?set ANDROID_NDK_HOME (NDK r27c)}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d)
for ABI in arm64-v8a armeabi-v7a; do
  cmake -S "$ROOT/MonetLoaderOSS" -B "$W/ml-$ABI" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=$ABI -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  cmake --build "$W/ml-$ABI" --target monetloader
done
gh release download "v$VER" -R ThirtyFoxMCx00E1/wagu -D "$W" -p libMP32.so -p libMP64.so -p "MP-$VER-full.zip"
P="$W/MP-$VER-MonetLoader"
mkdir -p "$P/libs/armeabi-v7a" "$P/libs/arm64-v8a"
cp "$W/libMP32.so" "$P/libs/armeabi-v7a/"
cp "$W/libMP64.so" "$P/libs/arm64-v8a/"
cp "$W/ml-armeabi-v7a/libmonetloader.so" "$P/libs/armeabi-v7a/libMonetLoader32.so"
cp "$W/ml-arm64-v8a/libmonetloader.so"   "$P/libs/arm64-v8a/libMonetLoader64.so"
unzip -q "$W/MP-$VER-full.zip" "MP-$VER/assets/MP/moonloader/*" -d "$W/full"
mv "$W/full/MP-$VER/assets/MP/moonloader" "$P/moonloader"
cp "$ROOT/tools/monetloader_install.txt" "$P/install.txt"
(cd "$W" && zip -qr9 "$ROOT/MP-$VER-MonetLoader.zip" "MP-$VER-MonetLoader")
cp "$P/libs/armeabi-v7a/libMonetLoader32.so" "$P/libs/arm64-v8a/libMonetLoader64.so" "$ROOT/bin/"
sha256sum "$P"/libs/*/*.so "$ROOT/MP-$VER-MonetLoader.zip"
rm -rf "$W"
