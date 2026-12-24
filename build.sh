#!/bin/bash
# Usage: build.sh [dev]   dev adds the in-process profiler and stroke benchmark.
set -euo pipefail
cd "$(dirname "$0")"
csp=${CSP_BINARY:-/Applications/CLIP STUDIO 1.5/App/CLIP STUDIO PAINT.app/Contents/MacOS/CLIP STUDIO PAINT}
out=build/CSPMacTurbo.bundle
rm -rf "$out" && mkdir -p "$out/Contents/MacOS"
python3 tools/make_patch.py "$csp" targets.txt build/gen
flags=(-arch arm64 -mmacosx-version-min=13.0 -mcpu=apple-m1 -O3 -std=c++20 -fobjc-arc -fvisibility=hidden -Ibuild/gen -Wall -Wextra -Wno-unused-parameter)
if [[ "${1:-}" == dev ]]; then flags+=(-DTURBO_DEV=1); fi
clang -arch arm64 -mmacosx-version-min=13.0 -c build/gen/patch.s -o build/gen/patch.o
clang++ "${flags[@]}" -bundle src/*.cpp src/*.mm build/gen/patch.o -framework AppKit -o "$out/Contents/MacOS/CSPMacTurbo"
cp Info.plist "$out/Contents/"
plutil -replace CFBundleVersion -string "$(date +%Y%m%d.%H%M%S)" "$out/Contents/Info.plist"
plutil -insert CSPBuild -string "$(awk '$1 == "uuid" {print $2}' targets.txt)" "$out/Contents/Info.plist"
codesign -s - --force "$out"
echo "built $out"
