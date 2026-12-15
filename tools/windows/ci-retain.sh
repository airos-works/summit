#!/bin/bash
# The Windows release rolls forward on every publish. Leave recent links
# usable while Pages and browser caches expire, without accumulating all of
# the installers forever. Run only after the website update has succeeded.
set -euo pipefail
: "${GH_TOKEN:?}" "${GITHUB_REPOSITORY:?}" "${GITHUB_RUN_NUMBER:?}" "${GITHUB_RUN_ATTEMPT:?}"
current="Summit-0.1.$GITHUB_RUN_NUMBER.${SUMMIT_BUILD_ATTEMPT:-$GITHUB_RUN_ATTEMPT}-x64-Setup.exe"
release=$(gh api "repos/$GITHUB_REPOSITORY/releases/tags/latest-windows" --jq .id)
[[ $release =~ ^[0-9]+$ ]] || exit 1
names=$(gh api --paginate "repos/$GITHUB_REPOSITORY/releases/$release/assets?per_page=100" \
    --jq '.[] | select(.uploader.login == "github-actions[bot]" and .state == "uploaded") | .name')
mapfile -t builds < <(grep -Ex 'Summit-0\.1\.[0-9]+\.[0-9]+-x64-Setup\.exe' <<<"$names" | sort -Vru)
# An out-of-date API response or an unexpected publisher must never remove a file.
[[ ${builds[0]:-} == "$current" ]] || exit 0
for old in "${builds[@]:20}"; do
    gh release delete-asset latest-windows "$old" --repo "$GITHUB_REPOSITORY" --yes
done
