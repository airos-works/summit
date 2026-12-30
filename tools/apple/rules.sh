#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
input=resources/content-blocker
crypto=$(tools/apple/crypto.sh macosx)
system=${1:-Darwin}
key=$({ echo "$system"; cat tools/apple/{rules.sh,build-rules.cpp} src/core/ContentBlocker.{cpp,h} "$input"/*; } | shasum -a 256 | cut -d' ' -f1)
root="$PWD/.cache/apple"
output="$root/rules-$key"
if [[ ! -f "$output/TrackerRules.txt" ]]; then
    work=$(mktemp -d "$root/convert.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
    mkdir "$work/rules"
    SDKROOT=$(xcrun --sdk macosx --show-sdk-path) xcrun --sdk macosx clang++ -std=c++20 -O1 \
        -Isrc -Ivendor -I"$crypto/include" tools/apple/build-rules.cpp src/core/ContentBlocker.cpp \
        "$crypto/lib/libcrypto.a" -o "$work/convert"
    "$work/convert" "$input" "$work/rules" "$system" >&2
    mv "$work/rules" "$output"
fi
echo "$output"
