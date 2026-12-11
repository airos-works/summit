#!/usr/bin/env bash
# sign-release.sh TAG [KEY]: (re)sign a Summit release's SHA256SUMS with the
# release key (#410) and attach the signature, SHA256SUMS.minisig.
#
# CI signs every release it publishes (airos-ci apps/publish.sh); this is for
# a release whose signature must be made again (a new key, or one published
# before signing). KEY is the minisign secret key: a local path, or HOST:PATH
# for a key on another machine, by default
# airos-summit:/data2/signing/summit-release.key, the key store on the Summit
# build server. A remote key never leaves its host: SHA256SUMS goes there over
# ssh, minisign runs there as the key's owner (SIGN_USER, ghrunner) through
# sudo, and only the signature comes back. Needs gh (signed in, with write
# access to the releases) and, for a local key, minisign. YES=1 skips the
# question.
#
# Before signing it checks that SHA256SUMS lists every package of the release
# and that each matches the SHA-256 GitHub reports for the file (its
# "digest"), so a signature never vouches for a file that is not in the
# release. Read the trusted comment it signs: it names the release's commit.
set -euo pipefail
REPO=${REPO:-airos-works/summit}
TAG=${1:?usage: sign-release.sh TAG [KEY]}
KEY=${2:-airos-summit:/data2/signing/summit-release.key}
SIGN_USER=${SIGN_USER:-ghrunner}
if [[ $KEY != *:* ]]; then
	command -v minisign >/dev/null || { echo "minisign is not installed" >&2; exit 1; }
	[[ -f $KEY ]] || { echo "no secret key at $KEY" >&2; exit 1; }
fi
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
if [[ ${YES:-} != 1 ]]; then
	read -r -p "Sign these for release $TAG (commit ${commit:0:10})? [y/N] " answer
	[[ $answer == y || $answer == Y ]] || exit 1
fi
# The trusted comment CI writes too (apps/publish.sh).
comment="summit release $TAG ${commit:0:10} $(date -u +%Y-%m-%dT%H:%MZ)"
if [[ $KEY == *:* ]]; then
	host=${KEY%%:*} path=${KEY#*:}
	ssh "$host" "set -euo pipefail; cd /; d=\$(sudo -u $SIGN_USER mktemp -d); trap 'sudo find \"\$d\" -delete' EXIT
		sudo -u $SIGN_USER tee \"\$d/SHA256SUMS\" >/dev/null
		sudo -u $SIGN_USER minisign -S -s $(printf '%q' "$path") -m \"\$d/SHA256SUMS\" -t $(printf '%q' "$comment") >/dev/null
		sudo cat \"\$d/SHA256SUMS.minisig\"" < "$work/SHA256SUMS" > "$work/SHA256SUMS.minisig"
else
	minisign -S -s "$KEY" -m "$work/SHA256SUMS" -t "$comment"
fi
grep -q '^trusted comment: ' "$work/SHA256SUMS.minisig" || { echo "no signature came back" >&2; exit 1; }
gh release upload "$TAG" -R "$REPO" --clobber "$work/SHA256SUMS.minisig"
echo "Signed: $TAG"
