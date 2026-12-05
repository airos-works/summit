#!/usr/bin/env bash
# sign-release.sh TAG [SECRET_KEY]: sign a Summit release's SHA256SUMS with the
# offline release key (#410) and attach the signature, SHA256SUMS.minisig.
#
# Run by the owner on the machine that holds the key (never a build machine,
# never CI): an offline computer, or the owner's own with the key on removable
# storage. Needs gh (signed in, with write access to the releases) and
# minisign. TAG: latest, latest-haiku, ... SECRET_KEY defaults to
# ~/.minisign/summit-release.key.
#
# Before signing it checks that SHA256SUMS lists every package of the release
# and that each matches the SHA-256 GitHub reports for the file (its
# "digest"), so a signature never vouches for a file that is not in the
# release. Read the trusted comment it signs: it names the release's commit.
set -euo pipefail
REPO=${REPO:-airos-works/summit}
TAG=${1:?usage: sign-release.sh TAG [SECRET_KEY]}
KEY=${2:-$HOME/.minisign/summit-release.key}
command -v minisign >/dev/null || { echo "minisign is not installed" >&2; exit 1; }
[[ -f $KEY ]] || { echo "no secret key at $KEY" >&2; exit 1; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
gh release download "$TAG" -R "$REPO" -p SHA256SUMS -D "$work"
gh release view "$TAG" -R "$REPO" --json assets,targetCommitish \
	--jq '"commit \(.targetCommitish)", (.assets[] | "\(.name)\t\(.digest)")' > "$work/assets"
python3 - "$work/SHA256SUMS" "$work/assets" <<'PY'
import re, sys
sums = {}
for line in open(sys.argv[1]):
    m = re.match(r'^([0-9a-f]{64})  (\S+)$', line.rstrip('\n'))
    if not m:
        sys.exit(f"SHA256SUMS: unexpected line {line!r}")
    sums[m.group(2)] = m.group(1)
# GitHub names files with '.' where package versions have '~'.
by_asset = {name.replace('~', '.'): digest for name, digest in sums.items()}
packages = 0
for line in open(sys.argv[2]):
    if line.startswith('commit '):
        continue
    name, digest = line.rstrip('\n').split('\t')
    if not name.endswith(('.hpkg', '.apk', '.deb', '.rpm')):
        continue
    packages += 1
    if name not in by_asset:
        sys.exit(f"SHA256SUMS does not list {name}")
    if digest and digest != 'null' and digest != 'sha256:' + by_asset[name]:
        sys.exit(f"{name}: GitHub's digest {digest} differs from SHA256SUMS")
if packages != len(sums):
    sys.exit(f"SHA256SUMS lists {len(sums)} files, the release has {packages} packages")
print(f"SHA256SUMS matches the release's {packages} packages")
PY
commit=$(sed -n 's/^commit //p' "$work/assets")
cat "$work/SHA256SUMS"
read -r -p "Sign these for release $TAG (commit ${commit:0:10})? [y/N] " answer
[[ $answer == y || $answer == Y ]] || exit 1
minisign -S -s "$KEY" -m "$work/SHA256SUMS" -t "summit release $TAG ${commit:0:10} $(date -u +%Y-%m-%dT%H:%MZ)"
gh release upload "$TAG" -R "$REPO" --clobber "$work/SHA256SUMS.minisig"
echo "Signed: $TAG"
