#!/bin/bash
# Usage: build.sh [dev] [version ...]   dev adds the in-process profiler and stroke benchmark.
# One bundle for every CSP version in targets/. They have none of CSP's code yet; app/LocalCode.swift adds it from the
# installed CSP. The CSP that CSP_BINARY names is used to check the file of its version.
set -euo pipefail
cd "$(dirname "$0")"
csp=${CSP_BINARY:-/Applications/CLIP STUDIO 1.5/App/CLIP STUDIO PAINT.app/Contents/MacOS/CLIP STUDIO PAINT}
flags=(-arch arm64 -mmacosx-version-min=13.0 -mcpu=apple-m1 -O3 -std=c++20 -fobjc-arc -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter)
if [[ "${1:-}" == dev ]]; then flags+=(-DTURBO_DEV=1); shift; fi
versions=("$@")
if [[ $# == 0 ]]; then for file in targets/*.txt; do versions+=("$(basename "$file" .txt)"); done; fi
number=$(date +%Y%m%d.%H%M%S)
present=$(dwarfdump --uuid "$csp" 2>/dev/null | awk '/arm64/ {print $2}' || true)

build() {  # build <version>
    local targets=targets/$1.txt work=build/$1 out=build/$1/CSPMacTurbo.bundle uuid
    uuid=$(awk '$1 == "uuid" {print $2}' "$targets")
    rm -rf "$work" && mkdir -p "$out/Contents/MacOS" "$out/Contents/Resources"
    if [[ "$present" == "$uuid" ]]; then python3 tools/make_patch.py "$targets" "$work/gen" "$csp"
    else python3 tools/make_patch.py "$targets" "$work/gen"; fi
    clang -arch arm64 -mmacosx-version-min=13.0 -c "$work/gen/patch.s" -o "$work/gen/patch.o"
    clang++ "${flags[@]}" -I"$work/gen" -bundle src/*.cpp src/*.mm "$work/gen/patch.o" -framework AppKit -framework CoreImage -o "$out/Contents/MacOS/CSPMacTurbo"
    python3 tools/copy_list.py "$out/Contents/MacOS/CSPMacTurbo" "$work/gen/copies.json" "$out/Contents/Resources/LocalCode.plist"
    cp Info.plist "$out/Contents/"
    cp licenses/spectral.js.txt "$out/Contents/Resources/"
    plutil -replace CFBundleVersion -string "$number" "$out/Contents/Info.plist"
    plutil -insert CSPVersion -string "$1" "$out/Contents/Info.plist"
    plutil -insert CSPBuild -string "$uuid" "$out/Contents/Info.plist"
    plutil -insert CSPHasGrey -bool "$(grep -qE '^(layout ownCanvas 1|use canvasTable )' "$targets" && echo YES || echo NO)" "$out/Contents/Info.plist"
    codesign -s - --force "$out"
    echo "built $out"
}
jobs=()
for version in "${versions[@]}"; do build "$version" & jobs+=($!); done
for job in "${jobs[@]}"; do wait "$job"; done
