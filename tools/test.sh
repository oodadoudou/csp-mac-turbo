#!/bin/bash
# Usage: test.sh   tests against the CSP that CSP_BINARY names, or the installed one.
# Compares every replacement with CSP's own code, then runs the real bundle through install and switching.
set -euo pipefail
cd "$(dirname "$0")/.."
csp=${CSP_BINARY:-/Applications/CLIP STUDIO 1.5/App/CLIP STUDIO PAINT.app/Contents/MacOS/CLIP STUDIO PAINT}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
lipo "$csp" -thin arm64 -output "$tmp/csp" 2>/dev/null || cp "$csp" "$tmp/csp"
uuid=$(dwarfdump --uuid "$tmp/csp" | awk '{print $2}')
targets=$(grep -l "$uuid" targets/*.txt) || { echo "this CSP is not in targets/"; exit 2; }
version=$(basename "$targets" .txt)
CSP_BINARY=$tmp/csp ./build.sh dev "$version"
swiftc -O -parse-as-library app/{LocalCode,Plugin,Language,Settings}.swift tools/complete.swift -o "$tmp/complete"
"$tmp/complete" "build/$version/CSPMacTurbo.bundle" "$csp" "$tmp/CSPMacTurbo.bundle"
flags=(-std=c++20 -O3 -mcpu=apple-m1 -Wall "-Ibuild/$version/gen")
clang++ "${flags[@]}" tools/oracle.cpp src/kernels.cpp src/pool.cpp src/log.cpp -o "$tmp/oracle" &
clang++ "${flags[@]}" tools/oracle_tips.cpp src/tips.cpp src/texture.cpp -o "$tmp/oracle_tips" &
clang++ "${flags[@]}" tools/oracle_mix.cpp src/mix.cpp src/texture.cpp -o "$tmp/oracle_mix" &
clang++ "${flags[@]}" tools/oracle_smear.cpp src/mix.cpp src/tips.cpp src/smear.cpp src/blurred.cpp src/pickup.cpp src/pool.cpp src/log.cpp src/texture.cpp -o "$tmp/oracle_smear" &
clang++ "${flags[@]}" tools/oracle_blur.cpp src/blur.cpp src/pool.cpp src/log.cpp -o "$tmp/oracle_blur" &
clang++ "${flags[@]}" tools/oracle_liquify.cpp src/liquify.cpp src/pool.cpp src/log.cpp -o "$tmp/oracle_liquify" &
clang++ "${flags[@]}" tools/oracle_paint.cpp src/paint.cpp src/edge.cpp src/texture.cpp src/pool.cpp src/log.cpp -o "$tmp/oracle_paint" &
clang++ "${flags[@]}" -fobjc-arc tools/hook_host.mm -framework AppKit -o "$tmp/hook_host" &
clang++ "${flags[@]}" tools/colour_test.cpp src/colour.cpp src/hsv.cpp src/pigment.cpp -o "$tmp/colour_test" &
clang++ "${flags[@]}" tools/spacing_test.cpp src/spacing.cpp -o "$tmp/spacing_test" &
swiftc -parse-as-library app/{Plugin,LocalCode,Language,Settings}.swift tools/host_test.swift -o "$tmp/host_test" &
wait
# side by side on separate cores; each prints when it is done
status=0
echo "CSP $version"
run() { "$@" > "$tmp/$(basename "$1").txt" 2>&1; }
run "$tmp/oracle" "$tmp/csp" & a=$!
run "$tmp/oracle_tips" "$tmp/csp" & b=$!
run "$tmp/oracle_paint" "$tmp/csp" & c=$!
run "$tmp/hook_host" "$tmp/csp" "$tmp/CSPMacTurbo.bundle/Contents/MacOS/CSPMacTurbo" & d=$!
run "$tmp/colour_test" & e=$!
run "$tmp/spacing_test" & f=$!
run "$tmp/host_test" & g=$!
run "$tmp/oracle_mix" "$tmp/csp" & h=$!
run "$tmp/oracle_smear" "$tmp/csp" & i=$!
run "$tmp/oracle_blur" "$tmp/csp" & j=$!
run "$tmp/oracle_liquify" "$tmp/csp" & k=$!
for job in $a $b $c $d $e $f $g $h $i $j $k; do wait "$job" || status=1; done
cat "$tmp"/{oracle,oracle_tips,oracle_mix,oracle_smear,oracle_blur,oracle_liquify,oracle_paint,colour_test,spacing_test,host_test,hook_host}.txt
exit $status
