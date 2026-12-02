#!/bin/zsh
# Renders the SPECTRA HARMONIQ demo video.
#   tools/demo-video/render.sh <input audio> <start seconds> [out dir]
# Needs CMake and Xcode. Output: <out dir>/spectra-harmoniq-demo.mp4 plus PNG stills.
set -euo pipefail

here=${0:A:h}
repo=${here:h:h}
input=$1
start=${2:-0}
out=${3:-$repo/demo-output}
cmake=${CMAKE:-$(command -v cmake || echo /Applications/CMake.app/Contents/bin/cmake)}
build=$repo/build-demo

mkdir -p "$out"
juce_src=$repo/build/_deps/juce-src
extra=()
[[ -d $juce_src ]] && extra+=(-DFETCHCONTENT_SOURCE_DIR_JUCE=$juce_src)

"$cmake" -S "$here" -B "$build" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release $extra
"$cmake" --build "$build" --target sh_demo_render -j 8
xcrun swiftc -O -swift-version 5 "$here/encode.swift" -o "$build/encode"

"$build/sh_demo_render" "$input" "$start" "$out/demo-audio.wav" "$out/stills" | "$build/encode" video "$out/demo-video-only.mp4"
afconvert -f m4af -d aac -b 256000 "$out/demo-audio.wav" "$out/demo-audio.m4a"
"$build/encode" mux "$out/demo-video-only.mp4" "$out/demo-audio.m4a" "$out/spectra-harmoniq-demo.mp4"
rm -f "$out/demo-video-only.mp4" "$out/demo-audio.m4a"
echo "Done: $out/spectra-harmoniq-demo.mp4"
