#!/bin/bash
# Usage: build_app.sh   builds the plug-in and the control panel that installs it.
set -euo pipefail
cd "$(dirname "$0")"
./build.sh
out="build/CSP Mac Turbo.app"
rm -rf "$out" && mkdir -p "$out/Contents/MacOS" "$out/Contents/Resources"
swiftc -O -parse-as-library -target arm64-apple-macos13.0 app/*.swift -o "$out/Contents/MacOS/CSP Mac Turbo"
swift tools/make_icon.swift build/Icon.iconset
iconutil -c icns build/Icon.iconset -o "$out/Contents/Resources/Icon.icns"
cp app/Info.plist "$out/Contents/"
for file in $(grep -L "^unproven" targets/*.txt); do
    version=$(basename "$file" .txt)
    mkdir -p "$out/Contents/Resources/Plugins/$version"
    cp -R "build/$version/CSPMacTurbo.bundle" "$out/Contents/Resources/Plugins/$version/"
done
codesign -s - --force "$out"
echo "built $out"
