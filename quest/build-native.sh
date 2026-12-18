#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
sdk=${ANDROID_HOME:-$HOME/Android/Sdk}
ndk=${ANDROID_NDK_HOME:-$sdk/ndk/29.0.14206865}
cmake="$sdk/cmake/3.22.1/bin/cmake"
out=build/quest/native
"$cmake" -S quest -B "$out" -G Ninja -DCMAKE_MAKE_PROGRAM="$(dirname "$cmake")/ninja" \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 -DCMAKE_BUILD_TYPE=Release
"$cmake" --build "$out" --target "${1:-main}" --parallel "${JOBS:-5}"
if [[ ${1:-main} == main ]]; then
    "$cmake" --install "$out" --component apk --strip
fi
