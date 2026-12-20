#!/bin/bash
# Publish the installer first. Retaining earlier assets keeps the previous
# site's link valid while the release API and GitHub Pages catch up.
set -euo pipefail
. "$(dirname "$0")/env.sh"
cd "${1:?Usage: ci-publish.sh BUILD_DIRECTORY}"
: "${GH_TOKEN:?GitHub release token is required}" "${GITHUB_SHA:?}" "${GITHUB_REPOSITORY:?}"
tag=latest-windows
# A retry of a downstream job still consumes the original build artifact.
version="0.1.${GITHUB_RUN_NUMBER:?}.${SUMMIT_BUILD_ATTEMPT:-${GITHUB_RUN_ATTEMPT:?}}"
installer="Summit-$version-x64-Setup.exe"
export GH_REPO="$GITHUB_REPOSITORY"
tested="${SUMMIT_TESTED_INSTALLER_SHA256:?Missing Windows test result}  $installer"
if [[ $(sha256sum "$installer") != "$tested" ]] || ! cmp -s SHA256SUMS <(printf '%s\n' "$tested"); then
    echo "Setup or SHA256SUMS differs from the installer tested on Windows." >&2
    exit 1
fi
publisher=$(python3 "$repo/tools/windows/authenticode.py" --tested-publisher)
key="${SUMMIT_SIGNING_DIR:-/data2/signing}/summit-release.key"
minisign -S -s "$key" -m SHA256SUMS -t "summit release $tag ${GITHUB_SHA:0:10} $version"
# A misplaced key must never publish an update the browser cannot verify.
verified=false
while read -r public; do
    if minisign -V -q -m SHA256SUMS -P "$public"; then verified=true; break; fi
done < <(grep -oE '"RW[A-Za-z0-9+/]{54}"' "$repo/src/core/ReleaseSignature.h" | tr -d '"')
$verified || { echo "The release key is not in Summit's key ring." >&2; exit 1; }
title="Summit for Windows $version (${GITHUB_SHA:0:7})"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
notes=$work/notes
identity='The installer is not Authenticode signed.'
if [[ -n $publisher ]]; then
    identity="The installer has a timestamped Authenticode signature from **$publisher**."
fi
cat >"$notes" <<EOF
Built from $GITHUB_SHA for 64-bit Windows 10 and 11.

Download **$installer**. Run it to install for your Windows account. Summit checks for signed updates automatically.

$identity

| Installer | SHA-256 |
| --- | --- |
| $installer | \`$(cut -d' ' -f1 SHA256SUMS)\` |

You can verify SHA256SUMS with Summit's [release key](https://github.com/$GH_REPO/blob/$GITHUB_SHA/src/core/ReleaseSignature.h).
[Code signing policy](https://github.com/$GH_REPO/blob/$GITHUB_SHA/docs/windows.md#code-signing-policy)

See the [build instructions and media library sources](https://github.com/$GH_REPO/blob/$GITHUB_SHA/docs/windows.md).
EOF
assets=(ffmpeg-9.1.tar.xz nv-codec-headers-13.0.19.1.tar.gz)
if current=$(gh release view "$tag" --json assets --jq '.assets[].name' 2>/dev/null); then
    newest=$(printf '%s\n' "$current" "$installer" | grep -E '^Summit-[0-9]+(\.[0-9]+){3}-x64-Setup\.exe$' | sort -V | tail -1)
    [[ "$newest" == "$installer" ]] || { echo "Refusing to roll back $newest." >&2; exit 1; }
    for file in "${assets[@]}"; do
        grep -Fxq "$file" <<<"$current" || gh release upload "$tag" "$file"
    done
    gh release upload "$tag" "$installer" --clobber
    gh release upload "$tag" SHA256SUMS SHA256SUMS.minisig --clobber
    gh release edit "$tag" --title "$title" --notes-file "$notes" --prerelease
    # The workflow token can publish the release but lose permission to
    # tag an older commit if main's workflows changed during the build.
    # Keep the release and its URLs intact. The website validates the exact
    # commit and installer in the notes. The next build can advance the tag.
    if ! gh api --silent -X PATCH "repos/$GH_REPO/git/refs/tags/$tag" -f sha="$GITHUB_SHA" -F force=false; then
        echo "::warning::Published $installer from $GITHUB_SHA but could not advance the $tag source tag."
    fi
else
    gh release create "$tag" --target "$GITHUB_SHA" --title "$title" --notes-file "$notes" --prerelease \
        "$installer" SHA256SUMS SHA256SUMS.minisig "${assets[@]}"
fi

# The website job only runs after the public copy matches the Windows
# test run, including the manifest and signature already verified above.
if [[ -n $publisher ]]; then
    gh release download "$tag" --dir "$work" --pattern "$installer" \
        --pattern SHA256SUMS --pattern SHA256SUMS.minisig
    for asset in "$installer" SHA256SUMS SHA256SUMS.minisig; do
        cmp "$asset" "$work/$asset"
    done
fi
