#!/bin/bash
# The release test uses a temporary signing key and a stand-in for gh.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir -p src/core tools/windows out bin
cp "$repo"/tools/windows/{ci-publish,ci-retain,env}.sh tools/windows/
export SUMMIT_WINDOWS_ROOT="$work/cache" SUMMIT_SIGNING_DIR="$work"
export GH_TOKEN=offline GITHUB_REPOSITORY=example/summit GITHUB_RUN_ATTEMPT=1
export GITHUB_SHA=1111111111111111111111111111111111111111
export MOCK="$work" PATH="$work/bin:$PATH"
minisign -G -W -s summit-release.key -p release.pub >/dev/null
printf '"%s"\n' "$(tail -1 release.pub)" >src/core/ReleaseSignature.h
cat >bin/gh <<'MOCK'
#!/bin/bash
set -eu
echo "$@" >>"$MOCK/log"
case "$1 $2" in
    "release view") cat "$MOCK/assets" ;;
    "release create"|"release edit")
        while [[ $1 != --notes-file ]]; do shift; done
        cp "$2" "$MOCK/notes" ;;
    "release upload") [[ ${FAIL_UPLOAD:-} != 1 ]] ;;
    "release delete-asset") ;;
    "api --silent") [[ ${DENY_TAG:-} != 1 ]] ;;
    "api repos/example/summit/releases/tags/latest-windows") echo 42 ;;
    "api --paginate") cat "$MOCK/assets" ;;
    *) exit 1 ;;
esac
MOCK
chmod +x bin/gh
publish() {
    export GITHUB_RUN_NUMBER=$1
    local name="Summit-0.1.$1.1-x64-Setup.exe"
    echo "$name" >"out/$name"
    (cd out && sha256sum "$name" >SHA256SUMS)
    tools/windows/ci-publish.sh "$work/out"
}
publish 9
grep -q '^release create latest-windows ' log
echo Summit-0.1.9.1-x64-Setup.exe >assets
publish 10
grep -q '^release edit latest-windows ' log
grep -Fq "PATCH repos/example/summit/git/refs/tags/latest-windows -f sha=$GITHUB_SHA -F force=false" log
# A failed upload must stop publication. A denied tag move after the
# release is live must let the website job publish its verified links.
if FAIL_UPLOAD=1 publish 10 >failed 2>&1; then exit 1; fi
[[ $(grep -c '^release edit ' log) == 1 ]]
DENY_TAG=1 publish 10 >denied
grep -Fq "::warning::Published Summit-0.1.10.1-x64-Setup.exe from $GITHUB_SHA" denied
grep -Fq "Built from $GITHUB_SHA " notes
# Retrying only the publish job increments GITHUB_RUN_ATTEMPT, but the
# installer is the one that already passed the Windows job.
GITHUB_RUN_ATTEMPT=2 SUMMIT_BUILD_ATTEMPT=1 publish 10
grep -Fq "| Summit-0.1.10.1-x64-Setup.exe | \`$(cut -d' ' -f1 out/SHA256SUMS)\` |" notes
minisign -V -q -p release.pub -m out/SHA256SUMS
echo Summit-0.1.10.1-x64-Setup.exe >>assets
if publish 9 >rejected 2>&1; then exit 1; fi
grep -q 'Refusing to roll back' rejected
for i in {11..22}; do echo "Summit-0.1.$i.1-x64-Setup.exe"; done >>assets
printf '%s\n' unrelated.exe SHA256SUMS SHA256SUMS.minisig ffmpeg.tar.xz >>assets
for i in {1..8}; do echo "Summit-0.1.$i.1-x64-Setup.exe"; done >>assets
tools/windows/ci-retain.sh
if grep -q '^release delete-asset' log; then exit 1; fi
GITHUB_RUN_NUMBER=22 GITHUB_RUN_ATTEMPT=2 SUMMIT_BUILD_ATTEMPT=1 tools/windows/ci-retain.sh
[[ $(grep -c '^release delete-asset' log) == 2 ]]
grep -q '^release delete-asset latest-windows Summit-0.1.1.1-x64-Setup.exe ' log
grep -q '^release delete-asset latest-windows Summit-0.1.2.1-x64-Setup.exe ' log
echo 'Windows release creation, rollover, signature, rollback and retention tests passed.'
