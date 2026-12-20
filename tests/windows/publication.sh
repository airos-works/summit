#!/bin/bash
# The release test uses a temporary signing key and a stand-in for gh.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir -p src/core tools/windows windows out bin
cp "$repo"/tools/windows/{ci-publish,ci-retain,env}.sh tools/windows/
cp "$repo"/tools/windows/authenticode.py tools/windows/
echo '{"mode":"unsigned"}' >windows/Authenticode.json
export SUMMIT_TESTED_PUBLISHER=''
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
    "release download")
        [[ $4 == --dir ]]
        dir=$5
        shift 5
        while [[ $# != 0 ]]; do
            [[ $1 == --pattern ]]
            cp "$2" "$dir/$2"
            shift 2
        done
        if [[ -n ${CORRUPT:-} ]]; then echo altered >>"$dir/$CORRUPT"; fi ;;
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
    python3 tools/windows/authenticode.py --prepare "out/$name" || return 1
    (cd out && sha256sum "$name" >SHA256SUMS)
    export SUMMIT_TESTED_INSTALLER_SHA256
    SUMMIT_TESTED_INSTALLER_SHA256=$(cut -d' ' -f1 out/SHA256SUMS)
    tools/windows/ci-publish.sh "$work/out"
}
publish 9
grep -q '^release create latest-windows ' log
grep -Fq 'The installer is not Authenticode signed.' notes
grep -Fq "[Code signing policy](https://github.com/$GITHUB_REPOSITORY/blob/$GITHUB_SHA/docs/windows.md#code-signing-policy)" notes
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

# A stub records the byte order. The Windows job checks the actual signature.
export GITHUB_REPOSITORY=airos-works/summit GITHUB_REF=refs/heads/main
printf '{"mode":"required","publisher":"Test Publisher","certificateSha256":"%s"}\n' \
    "$(printf 'a%.0s' {1..64})" >windows/Authenticode.json
export SUMMIT_TESTED_PUBLISHER='Test Publisher'
if publish 23 >failed 2>&1; then exit 1; fi
cat >summit-authenticode <<'MOCK'
#!/bin/bash
set -eu
cp "$1" "$2"
if [[ ${SKIP_SIGNATURE:-} != 1 ]]; then echo signed >>"$2"; fi
MOCK
chmod +x summit-authenticode
if GITHUB_REF=refs/heads/test publish 23 >failed 2>&1; then exit 1; fi
if GITHUB_REPOSITORY=example/summit publish 23 >failed 2>&1; then exit 1; fi
if SKIP_SIGNATURE=1 publish 23 >failed 2>&1; then exit 1; fi
if SUMMIT_TESTED_PUBLISHER=Other publish 23 >failed 2>&1; then exit 1; fi
publish 23
grep -Fq 'timestamped Authenticode signature from **Test Publisher**.' notes
grep -q '^release download latest-windows ' log
name=Summit-0.1.23.1-x64-Setup.exe
grep -qx signed "out/$name"
(cd out && sha256sum -c SHA256SUMS)
minisign -V -q -p release.pub -m out/SHA256SUMS
# Replacing both Setup and its checksum after the test must still fail.
echo changed >>"out/$name"
(cd out && sha256sum "$name" >SHA256SUMS)
if tools/windows/ci-publish.sh "$work/out" >failed 2>&1; then exit 1; fi
grep -Fq 'differs from the installer tested on Windows' failed
for changed in "$name" SHA256SUMS SHA256SUMS.minisig; do
    if CORRUPT=$changed publish 23 >failed 2>&1; then exit 1; fi
    grep -q "$changed" failed
done
echo '{"mode":"required"}' >windows/Authenticode.json
if publish 23 >failed 2>&1; then exit 1; fi
echo '{"mode":"unsignd"}' >windows/Authenticode.json
if publish 23 >failed 2>&1; then exit 1; fi
echo 'Windows signing, installation digest, publication, rollback and retention tests passed.'
