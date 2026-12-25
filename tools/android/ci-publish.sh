#!/bin/bash
# Publishes a CI build's signed Android APKs (tools/android/ci-build-apk.sh, then
# tools/android/ci-sign.sh):
#   1. replaces the rolling GitHub release "latest-android" (a prerelease whose
#      tag moves to the built commit) with the universal APK (every ABI, the
#      download page's), the per-ABI APKs and the app bundle, named after the
#      version (summit-0.1.0.git20261205.0100-universal.apk), with their SHA-256
#      in the notes;
#   2. rewrites the README's "Latest Android build" section (between its
#      markers, after the Linux builds) with links to them, and pushes that as a
#      "[skip ci]" commit on the branch's newest commit.
# summitbrowser.works reads the release (its scripts/sync.py); the workflow
# then pushes the site's new snapshot (airos-ci summit/update-website.sh).
#
#   tools/android/ci-publish.sh DIR
#
# With SUMMIT_SIGNING_DIR (CI: the build server's key store /data2/signing),
# the release also gets SHA256SUMS of its files and SHA256SUMS.minisig, signed
# with Summit's release key (#410), as the air/OS and Linux releases have.
#
# Needs GH_TOKEN (the job's GITHUB_TOKEN with contents: write), GITHUB_SHA,
# GITHUB_REPOSITORY and GITHUB_REF_NAME, as GitHub Actions sets them. Refuses
# unsigned APKs: Android installs nothing unsigned, and a different key on every
# build would stop each one installing over the one before.
set -euo pipefail
export TZ=UTC  # README commits carry UTC, not the runner's clock
DIR="${1:?usage: tools/android/ci-publish.sh DIR}"
: "${GITHUB_REPOSITORY:?}" "${GITHUB_SHA:?}" "${GITHUB_REF_NAME:?}"
TAG=latest-android
short=${GITHUB_SHA:0:7}
date=$(date -u +%Y-%m-%d)

[ -f "$DIR/summit-universal-release.apk" ] || {
    echo "ci-publish: no signed universal APK in $DIR (summit-universal-release.apk): both ABIs and the upload key are needed" >&2
    exit 1
}
version=$(sed -n 's/^version \([^ ]*\) .*/\1/p' "$DIR/build-info.txt")
code=$(sed -n 's/^version [^ ]* (\([0-9]*\))/\1/p' "$DIR/build-info.txt")
[ -n "$version" ] || { echo "ci-publish: no version in $DIR/build-info.txt" >&2; exit 1; }

# The files under their published names.
stage=$(mktemp -d)
trap 'rm -rf "$stage" "${notes:-}" "${section:-}"' EXIT
FILES=()
for abi in universal arm64-v8a x86_64; do
    [ -f "$DIR/summit-$abi-release.apk" ] || continue
    ln "$DIR/summit-$abi-release.apk" "$stage/summit-$version-$abi.apk" 2>/dev/null \
        || cp "$DIR/summit-$abi-release.apk" "$stage/summit-$version-$abi.apk"
    FILES+=("$stage/summit-$version-$abi.apk")
done
if [ -f "$DIR/summit-release.aab" ]; then
    cp "$DIR/summit-release.aab" "$stage/summit-$version.aab"
    FILES+=("$stage/summit-$version.aab")
fi

notes=$(mktemp)
{
    echo "Built by CI from $short on $date."
    echo
    echo "Summit for Android 13 and later, version $version (version code $code). The APKs are signed"
    echo "with Summit's side-load key (certificate SHA-256 a882957347b8…f8e458), which takes over from the"
    echo "upload key (f363ff5b7b58…79a009) through a v3 rotation lineage, so earlier installs update."
    echo "The .aab, for Google Play, is signed with the upload key."
    echo
    echo "The universal APK holds every ABI (arm64-v8a phones and tablets, x86_64"
    echo "emulators and Chromebooks); the per-ABI APKs are smaller. Each build installs over the one"
    echo "before."
    echo
    echo "| File | SHA-256 |"
    echo "|---|---|"
    for f in "${FILES[@]}"; do
        echo "| $(basename "$f") | \`$(sha256sum "$f" | cut -d' ' -f1)\` |"
    done
} > "$notes"
if [ -n "${SUMMIT_SIGNING_DIR:-}" ]; then
    (cd "$stage" && sha256sum "${FILES[@]##*/}") > "$stage/SHA256SUMS"
    minisign -S -s "$SUMMIT_SIGNING_DIR/summit-release.key" -m "$stage/SHA256SUMS" \
        -t "summit release $TAG ${GITHUB_SHA:0:10} $(date -u +%Y-%m-%dT%H:%MZ)" > /dev/null
    FILES+=("$stage/SHA256SUMS" "$stage/SHA256SUMS.minisig")
    printf '\n`SHA256SUMS.minisig` is the minisign signature of `SHA256SUMS` with Summit'"'"'s release key.\n' >> "$notes"
fi
# The commit to tag. GitHub refuses the workflow token a tag on a commit whose
# workflow files differ from the default branch's ("HTTP 403: Resource not
# accessible by integration"), which happens when .github/workflows changed on
# main while this build waited or ran. A draft release on a probe tag finds
# that out before the old release is deleted; then the release is tagged at
# the default branch's head instead (its notes still name the built commit).
release_target() {
    local repo=$1 probe id branch
    probe="publish-probe-${GITHUB_RUN_ID:-0}-$$"
    if id=$(gh api -X POST "repos/$repo/releases" -f tag_name="$probe" -f target_commitish="$GITHUB_SHA" \
        -F draft=true --jq .id 2>/dev/null); then
        gh api -X DELETE "repos/$repo/releases/$id" >/dev/null 2>&1 || true
        echo "$GITHUB_SHA"
        return
    fi
    branch=$(gh api "repos/$repo" --jq .default_branch)
    gh api "repos/$repo/commits/$branch" --jq .sha
    echo "release: the workflow token may not tag ${GITHUB_SHA:0:7} (workflow files changed on $branch since); tagging $branch's head" >&2
}
target=$(release_target "$GITHUB_REPOSITORY")
gh release delete "$TAG" --repo "$GITHUB_REPOSITORY" --yes --cleanup-tag 2>/dev/null || true
gh release create "$TAG" --repo "$GITHUB_REPOSITORY" --prerelease --target "$target" \
    --title "Latest Android build ($short)" --notes-file "$notes" "${FILES[@]}"

# The README section.
base="https://github.com/$GITHUB_REPOSITORY/releases/download/$TAG"
section=$(mktemp)
{
    echo "<!-- summit-android:builds:start -->"
    echo "## Latest Android build"
    echo
    echo "Built automatically by CI from commit \`$short\` on $date ([all files](https://github.com/$GITHUB_REPOSITORY/releases/tag/$TAG))."
    echo
    echo "| APK | For |"
    echo "|---|---|"
    for f in "${FILES[@]}"; do
        name=$(basename "$f")
        case $name in
            *-universal.apk) what="Every Android 13+ device (all ABIs)" ;;
            *-arm64-v8a.apk) what="ARM64 phones and tablets" ;;
            *-x86_64.apk) what="x86_64 emulators and Chromebooks" ;;
            *) continue ;;
        esac
        echo "| [$name]($base/$name) | $what |"
    done
    echo
    echo "Open the APK on the device and allow installing from that app, or \`adb install summit-*-universal.apk\` ([Summit for Android](docs/android.md))."
    echo "<!-- summit-android:builds:end -->"
} > "$section"

# The README commit is made on the branch's newest commit, not on the built
# one, and pushed without touching the checkout: other README commits (the
# air/OS, Haiku and Linux builds', or the section of an Android build that ran
# while this one was queued behind it) land while a build runs, and rebasing
# this section over another Android build's conflicted (run 50542384000,
# 2026-12-20). Each try fetches the branch again and rewrites its README.
readme=$(mktemp)
index=$(mktemp -u)
trap 'rm -rf "$stage" "${notes:-}" "${section:-}" "$readme" "$index"' EXIT
# The bot's name for the commit (the runner's user has none).
export GIT_AUTHOR_NAME="github-actions[bot]" GIT_COMMITTER_NAME="github-actions[bot]"
export GIT_AUTHOR_EMAIL="41898282+github-actions[bot]@users.noreply.github.com"
export GIT_COMMITTER_EMAIL="$GIT_AUTHOR_EMAIL"
for attempt in 1 2 3 4 5; do
    [ "$attempt" = 1 ] || sleep $((attempt * 5))
    git fetch -q --depth=1 origin "refs/heads/$GITHUB_REF_NAME" || continue
    head=$(git rev-parse FETCH_HEAD)
    git show "$head:README.md" > "$readme"
    python3 - "$readme" "$section" <<'EOF'
import pathlib, re, sys
readme = pathlib.Path(sys.argv[1])
text = readme.read_text()
section = pathlib.Path(sys.argv[2]).read_text().rstrip('\n')
pattern = re.compile(r'<!-- summit-android:builds:start -->.*?<!-- summit-android:builds:end -->', re.S)
if pattern.search(text):
    text = pattern.sub(lambda _: section, text)
else:
    for anchor in ('<!-- summit-linux:builds:end -->', '<!-- airos-ci:haiku-builds:end -->'):
        at = text.find(anchor)
        if at >= 0:
            at += len(anchor)
            text = text[:at] + '\n\n' + section + text[at:]
            break
    else:
        at = text.find('\n## ')
        text = text[:at] + '\n\n' + section + '\n' + text[at:]
readme.write_text(text)
EOF
    blob=$(git hash-object -w "$readme")
    if [ "$blob" = "$(git rev-parse "$head:README.md")" ]; then
        echo "README already up to date"
        exit 0
    fi
    rm -f "$index"
    GIT_INDEX_FILE=$index git read-tree "$head"
    GIT_INDEX_FILE=$index git update-index --cacheinfo "100644,$blob,README.md"
    tree=$(GIT_INDEX_FILE=$index git write-tree)
    commit=$(git commit-tree "$tree" -p "$head" -m "README: latest Android build ($short) [skip ci]")
    git push -q origin "$commit:refs/heads/$GITHUB_REF_NAME" && exit 0
done
echo "could not push the README" >&2
exit 1
