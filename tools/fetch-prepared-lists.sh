#!/bin/bash
# Fetches the content blocker's default lists as the Linux build compiled them
# (#747, tools/linux/prepare-lists.sh), for the packages of the other platforms:
#
#   tools/fetch-prepared-lists.sh OUT_DIR
#
# From the latest Linux release, checked against its SHA256SUMS and that file's
# signature by Summit's release key (docs/updates.md). OUT_DIR gets settings.json
# and Store/. A build goes on without them (the first start of a new profile
# compiles the lists then), so what fails is said and OUT_DIR is left away. Lists
# from an older commit are fine: Summit uses them at once and brings them up to
# date in the background.
set -euo pipefail
OUT="${1:?usage: tools/fetch-prepared-lists.sh OUT_DIR}"
KEY=RWQvd1LpxGX0J0EqlvasMMYZlrBeGmBlsXqqv1cVCRGwQfdgzfuVevtO
URL="${SUMMIT_PREPARED_LISTS_URL:-https://github.com/airos-works/summit/releases/download/latest-linux}"
NAME=summit-content-blocker-lists.tar.xz
rm -rf "$OUT"
without() { echo "warning: no compiled lists for this package: $1" >&2; exit 0; }
command -v minisign >/dev/null || without "minisign is not installed"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for file in SHA256SUMS SHA256SUMS.minisig "$NAME"; do
    curl -fsSL --proto '=https' --retry 3 --max-time 300 -o "$work/$file" "$URL/$file" || without "$file could not be downloaded"
done
minisign -Vq -P "$KEY" -m "$work/SHA256SUMS" -x "$work/SHA256SUMS.minisig" || without "the signature of SHA256SUMS is wrong"
sum=$(sha256sum "$work/$NAME" | cut -d' ' -f1)
grep -qxF "$sum  $NAME" "$work/SHA256SUMS" || without "$NAME is not the file SHA256SUMS lists"
mkdir -p "$work/lists"
tar -C "$work/lists" --no-same-owner --no-same-permissions -xJf "$work/$NAME"
[ -f "$work/lists/settings.json" ] && [ -d "$work/lists/Store" ] || without "the archive is not what it should be"
mkdir -p "$(dirname "$OUT")"
cp -r "$work/lists" "$OUT"
echo "compiled lists: $(du -sh "$OUT" | cut -f1) in $OUT"
