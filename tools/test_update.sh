#!/bin/bash
# Usage: tools/test_update.sh   updates a small stand-in app from a local release page, with good and bad releases.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'kill $server 2>/dev/null; wait $server 2>/dev/null || true; chmod -R u+w "$tmp"; rm -rf "$tmp"' EXIT
swiftc -parse-as-library app/{Updater,SHA256Sum}.swift tools/update_test.swift -o "$tmp/update_test" &

app() {  # app <folder> <version> <identifier>
    mkdir -p "$1/Stand-in.app/Contents/MacOS"
    cp /usr/bin/true "$1/Stand-in.app/Contents/MacOS/Stand-in"
    plutil -create xml1 "$1/Stand-in.app/Contents/Info.plist"
    for pair in "CFBundleExecutable Stand-in" "CFBundleIdentifier $3" "CFBundlePackageType APPL" "CFBundleShortVersionString $2"; do
        plutil -insert "${pair% *}" -string "${pair#* }" "$1/Stand-in.app/Contents/Info.plist"
    done
    codesign -s - --force "$1/Stand-in.app" 2>/dev/null
}
page() {  # page <name> <tag> <image> <sum>
    mkdir -p "$tmp/www"
    local digest=$4; [ "$digest" = right ] && digest="\"sha256:$(shasum -a 256 "$tmp/www/$3" | cut -d' ' -f1)\""
    echo "{\"tag_name\":\"$2\",\"assets\":[{\"name\":\"for people.dmg\",\"browser_download_url\":\"http://127.0.0.1:$port/x\"},{\"name\":\"$3\",\"browser_download_url\":\"http://127.0.0.1:$port/$3\",\"digest\":$digest}]}" > "$tmp/www/$1"
}
port=$((20000 + RANDOM % 20000))
mkdir -p "$tmp/www"
app "$tmp/good" 0.10.0 local.stand-in; app "$tmp/other" 0.10.0 local.other; app "$tmp/broken" 0.10.0 local.stand-in
echo changed >> "$tmp/broken/Stand-in.app/Contents/Info.plist"
for image in good other broken; do ditto -c -k --keepParent "$tmp/$image/Stand-in.app" "$tmp/www/$image.zip" & done
wait
page newer v0.10.0 good.zip right;  page same v0.9.0 good.zip right;    page older v0.8.9 good.zip right
page badsum v0.10.0 good.zip '"sha256:00"'; page nosum v0.10.0 good.zip null; page mislabelled v0.11.0 good.zip right
page other v0.10.0 other.zip right; page broken v0.10.0 broken.zip right; echo '<html>' > "$tmp/www/nonsense"
python3 -m http.server "$port" --bind 127.0.0.1 --directory "$tmp/www" >/dev/null 2>&1 & server=$!
until curl -s "http://127.0.0.1:$port/" >/dev/null; do sleep 0.1; done

status=0
try() {  # try <what> <page> <start of the expected answer> <expected version afterwards>
    rm -rf "$tmp/here"; app "$tmp/here" 0.9.0 local.stand-in
    [ "$2" = newer ] && [ "$3" != installed ] && chmod a-w "$tmp/here"
    local said now
    said=$("$tmp/update_test" "http://127.0.0.1:$port/$2" "$tmp/here/Stand-in.app" 0.9.0)
    now=$(plutil -extract CFBundleShortVersionString raw "$tmp/here/Stand-in.app/Contents/Info.plist")
    chmod u+w "$tmp/here"
    if [[ "$said" == "$3"* && "$now" == "$4" && $(ls "$tmp/here") == Stand-in.app ]] && codesign --verify --strict "$tmp/here/Stand-in.app"; then echo "PASS  $1 ($said)"
    else echo "FAIL  $1 ($said, now $now)"; status=1; fi
}
try "a newer release takes the old one's place" newer installed 0.10.0
try "the same version is left alone" same "nothing newer" 0.9.0
try "an older release is left alone" older "nothing newer" 0.9.0
try "no release yet" missing refused 0.9.0
try "an answer that is not a release" nonsense refused 0.9.0
try "a download that does not match its checksum" badsum "refused: damaged" 0.9.0
try "a release without a checksum" nosum "refused: damaged" 0.9.0
try "a version other than announced" mislabelled "refused: wrongApp" 0.9.0
try "a different app" other "refused: wrongApp" 0.9.0
try "an app changed after signing" broken "refused: damaged" 0.9.0
try "a folder without write access" newer "refused: folderLocked" 0.9.0
exit $status
