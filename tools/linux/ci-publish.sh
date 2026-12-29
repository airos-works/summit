#!/bin/bash
# Publishes a CI build's Linux packages (tools/linux/ci-build.sh):
#   1. replaces the rolling GitHub release "latest-linux" (a prerelease whose
#      tag moves to the built commit) with DIR's .deb and .rpm packages, the
#      AppImages (and their .zsync files, for AppImageUpdate) and debug
#      information;
#      With SUMMIT_SIGNING_DIR (CI: the key store /data2/signing on the build
#      server), tools/linux/sign-repo.sh first signs the .rpm packages and
#      writes the signed apt repository (in latest-linux too), the dnf
#      repository's metadata (the release "repodata", recreated after
#      latest-linux) and SHA256SUMS with its minisign signature (#410, #481);
#   2. rewrites the README's "Latest Linux builds" section (between its
#      markers, after the Haiku builds) with links to them, and pushes that
#      as a "[skip ci]" commit.
#
#   tools/linux/ci-publish.sh DIR
#
# Needs GH_TOKEN (the job's GITHUB_TOKEN with contents: write), GITHUB_SHA,
# GITHUB_REPOSITORY and GITHUB_REF_NAME, as GitHub Actions sets them.
set -euo pipefail
export TZ=UTC  # README commits carry UTC, not the runner's clock
DIR="${1:?usage: tools/linux/ci-publish.sh DIR}"
: "${GITHUB_REPOSITORY:?}" "${GITHUB_SHA:?}" "${GITHUB_REF_NAME:?}"
TAG=latest-linux
short=${GITHUB_SHA:0:7}
date=$(date -u +%Y-%m-%d)
SIGNED=
if [ -n "${SUMMIT_SIGNING_DIR:-}" ]; then
    "$(dirname "$0")/sign-repo.sh" "$DIR"
    SIGNED=1
fi
mapfile -t FILES < <(find "$DIR" -maxdepth 1 -type f \( -name '*.deb' -o -name '*.rpm' -o -name '*.AppImage' -o -name '*.zsync' -o -name '*.tar.xz' \
    -o -name 'Packages*' -o -name 'Release*' -o -name InRelease -o -name 'SHA256SUMS*' -o -name 'summit-browser.*' \) | sort)
[ ${#FILES[@]} -gt 0 ] || { echo "no packages in $DIR" >&2; exit 1; }

notes=$(mktemp)
cat > "$notes" <<EOF
Built by CI from $short on $date.

For Debian 13, Ubuntu 24.04 and later (.deb) and Fedora 42 and later (.rpm), x86_64 and arm64.
Install \`summit-browser\` with the interface for your desktop, \`summit-browser-gnome\` or
\`summit-browser-kde\` (or both): see docs/linux.md.

For other distributions (Arch, openSUSE and others with glibc 2.39 or later), the AppImages
(\`Summit-*-x86_64.AppImage\`, \`Summit-*-aarch64.AppImage\`) carry both interfaces: make one
executable and start it.
EOF
if [ -n "$SIGNED" ]; then
    cat >> "$notes" <<EOF

The packages are also a signed apt and dnf repository, which the summit-browser package
adds when it is installed (docs/linux.md, "Package repositories"); key
\`$(gpg --show-keys --with-colons "$DIR/summit-browser.asc" 2>/dev/null | awk -F: '/^fpr/ { print $10; exit }')\`.
\`SHA256SUMS.minisig\` is the minisign signature of \`SHA256SUMS\` with Summit's release key.
EOF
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
    --title "Latest Linux build ($short)" --notes-file "$notes" "${FILES[@]}"
# The dnf repository's metadata, after the packages it names are up.
if [ -n "$SIGNED" ]; then
    gh release delete repodata --repo "$GITHUB_REPOSITORY" --yes --cleanup-tag 2>/dev/null || true
    gh release create repodata --repo "$GITHUB_REPOSITORY" --prerelease --target "$target" \
        --title "dnf repository metadata (Summit for Linux)" \
        --notes "The dnf repository of Summit for Linux (docs/linux.md, \"Package repositories\"): with baseurl https://github.com/$GITHUB_REPOSITORY/releases/download/ dnf reads repodata/repomd.xml here; the packages are in latest-linux. Written by CI from $short (tools/linux/sign-repo.sh)." \
        "$DIR"/repodata/*
fi

# The README section.
base="https://github.com/$GITHUB_REPOSITORY/releases/download/$TAG"
section=$(mktemp)
appimages=()
{
    echo "<!-- summit-linux:builds:start -->"
    echo "## Latest Linux builds"
    echo
    echo "Built automatically by CI from commit \`$short\` on $date ([all files](https://github.com/$GITHUB_REPOSITORY/releases/tag/$TAG))."
    echo
    echo "| Architecture | Debian, Ubuntu | Fedora |"
    echo "|---|---|---|"
    for arch in x86_64 arm64; do
        case $arch in x86_64) deb=amd64 rpm=x86_64 ;; arm64) deb=arm64 rpm=aarch64 ;; esac
        for name in summit-browser summit-browser-gnome summit-browser-kde; do
            d=$(printf '%s\n' "${FILES[@]}" | xargs -n1 basename | grep -E "^${name}_[^_]*_${deb}\.deb$" | head -1 || true)
            r=$(printf '%s\n' "${FILES[@]}" | xargs -n1 basename | grep -E "^${name}-[0-9][^-]*-[0-9]+\.${rpm}\.rpm$" | head -1 || true)
            [ -n "$d$r" ] || continue
            echo "| $arch | ${d:+[$d]($base/$d)} | ${r:+[$r]($base/$r)} |"
        done
    done
    for arch in x86_64 arm64; do
        case $arch in x86_64) name=x86_64 ;; arm64) name=aarch64 ;; esac
        a=$(printf '%s\n' "${FILES[@]}" | xargs -n1 basename | grep -E "^Summit-.*-${name}\.AppImage$" | head -1 || true)
        [ -n "$a" ] && appimages+=("[$arch]($base/$a)")
    done
    if [ ${#appimages[@]} -gt 0 ]; then
        echo
        echo "Other distributions (Arch, openSUSE and others with glibc 2.39 or later): AppImage $(IFS='·'; echo "${appimages[*]}" | sed 's/·/ · /g'),"
        echo "with both interfaces: \`chmod +x Summit-*.AppImage\` and start it."
    fi
    echo
    echo "Choose the [install command for your desktop](https://summitbrowser.works/download/#linux)."
    echo "On Fedora Workstation, choose GNOME. With both interfaces installed, Summit"
    echo "selects one at launch. See [Summit for Linux](docs/linux.md)."
    echo "<!-- summit-linux:builds:end -->"
} > "$section"
# Puts the section into the README file given (replacing the old one, or after
# the Haiku builds when there is none).
rewrite_readme() {
    python3 - "$section" "$1" <<'EOF'
import pathlib, re, sys
section = pathlib.Path(sys.argv[1]).read_text().rstrip('\n')
readme = pathlib.Path(sys.argv[2])
text = readme.read_text()
pattern = re.compile(r'<!-- summit-linux:builds:start -->.*?<!-- summit-linux:builds:end -->', re.S)
if pattern.search(text):
    text = pattern.sub(lambda _: section, text)
else:
    anchor = '<!-- airos-ci:haiku-builds:end -->'
    at = text.find(anchor)
    if at < 0:
        at = text.find('\n## ')
        text = text[:at] + '\n\n' + section + '\n' + text[at:]
    else:
        at += len(anchor)
        text = text[:at] + '\n\n' + section + text[at:]
readme.write_text(text)
EOF
}

# The bot's name for the commit (the runner's user has none).
export GIT_AUTHOR_NAME="github-actions[bot]" GIT_COMMITTER_NAME="github-actions[bot]"
export GIT_AUTHOR_EMAIL="41898282+github-actions[bot]@users.noreply.github.com"
export GIT_COMMITTER_EMAIL="$GIT_AUTHOR_EMAIL"
# The commit goes on the branch as it is now, not on the built commit: by the
# time a build is published, main often has newer commits, among them other
# builds' README updates of these same lines (a queued Linux build, which
# rebasing could not resolve), or air/OS's and Haiku's. So each attempt takes
# the README of main's tip, rewrites the section there and commits that on
# top, without touching the checkout.
readme=$(mktemp) index=$(mktemp -u)
trap 'rm -f "$readme" "$index" "$section"' EXIT
for attempt in 1 2 3 4 5; do
    git fetch -q --depth=1 origin "$GITHUB_REF_NAME"
    tip=$(git rev-parse FETCH_HEAD)
    git show "$tip:README.md" > "$readme"
    before=$(git hash-object "$readme")
    rewrite_readme "$readme"
    blob=$(git hash-object -w "$readme")
    if [ "$blob" = "$before" ]; then
        echo "README already up to date"
        exit 0
    fi
    GIT_INDEX_FILE="$index" git read-tree "$tip"
    GIT_INDEX_FILE="$index" git update-index --cacheinfo "100644,$blob,README.md"
    tree=$(GIT_INDEX_FILE="$index" git write-tree)
    rm -f "$index"
    commit=$(git commit-tree "$tree" -p "$tip" -m "README: latest Linux builds ($short) [skip ci]")
    git push -q origin "$commit:refs/heads/$GITHUB_REF_NAME" && exit 0
    sleep $((attempt * 5))
done
echo "could not push the README" >&2
exit 1
