#!/usr/bin/env bash
# Android dependencies, separate from the PortMaster toolchain.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/quest/deps
cd build/quest/deps
fetch() {
    local name=$1 url=$2 sha=$3 archive="$1.download"
    if ! echo "$sha  $archive" | sha256sum -c --status 2>/dev/null; then
        curl -fL --retry 3 "$url" -o "$archive.partial"
        echo "$sha  $archive.partial" | sha256sum -c
        mv "$archive.partial" "$archive"
    fi
    if [[ -f "$name/.digest" && $(cat "$name/.digest") == "$sha" ]]; then return; fi
    mkdir -p "$name"
    if [[ $name == loader ]]; then
        unzip -oq "$archive" -d "$name"
    else
        tar xf "$archive" --strip-components=1 -C "$name"
    fi
    echo "$sha" >"$name/.digest"
}
fetch SDL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-2.30.12 560da2e54dd8af933e35bd08fb1b6cf80d4f6938c67710fecf13b7e9bdd6c47e
fetch ttf https://www.libsdl.org/projects/SDL_ttf/release/SDL2_ttf-2.22.0.tar.gz d48cbd1ce475b9e178206bf3b72d56b66d84d44f64ac05803328396234d67723
fetch loader https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.43/openxr_loader_for_android-1.1.43.aar 7e1b36141f9a4f1fa4a7e061936344fd9fcd36bce6c47eae2ad09812736167b6
fetch ogg https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.xz c4d91be36fc8e54deae7575241e03f4211eb102afb3fc0775fbbc1b740016705
fetch vorbis https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b
fetch ffmpeg https://ffmpeg.org/releases/ffmpeg-7.1.3.tar.xz f0bf043299db9e3caacb435a712fc541fbb07df613c4b893e8b77e67baf3adbe
