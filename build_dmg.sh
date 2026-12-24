#!/bin/bash
# Usage: build_dmg.sh   builds the installer that people download and the archive the panel updates itself from; a release needs both. Needs rsvg-convert and uv.
set -euo pipefail
cd "$(dirname "$0")"
./build_app.sh
version=$(plutil -extract CFBundleShortVersionString raw app/Info.plist)
out="build/CSP-Mac-Turbo-$version.dmg"
work=build/installer
rm -rf "$work" "$out" && mkdir -p "$work"
rsvg-convert installer/open-anyway.svg -o "$work/打不开看这里.png"
rsvg-convert installer/background.svg -o "$work/background.png"
rsvg-convert -z 2 installer/background.svg -o "$work/background@2x.png"
uvx --quiet dmgbuild==2.0.0 -s installer/layout.py -D "app=build/CSP Mac Turbo.app" -D "help=$work/打不开看这里.png" \
    -D "background=$work/background.png" "CSP Mac Turbo" "$out"
archive="build/auto-update-$version.zip"
rm -f "$archive"
ditto -c -k --keepParent "build/CSP Mac Turbo.app" "$archive"
echo "built $out and $archive"
