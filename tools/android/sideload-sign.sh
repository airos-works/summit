#!/bin/bash
# Signs a local release build with the side-load key, so that it installs over
# (and keeps the profile of) a Summit installed from a published APK (#482):
#
#   tools/android/sideload-sign.sh APP.apk [OUT.apk]
#
# The key never leaves the build server: the APK goes to airos-summit
# (SUMMIT_SIGNING_HOST) over ssh, tools/android/ci-sign.sh sideload signs it
# there as the key store's owner (ghrunner, through sudo) with the side-load
# key and its lineage, exactly as CI does, and the signed APK comes back
# (default OUT: APP-sideload.apk). Needs ssh to the server with sudo.
# APP.apk: a release build (assembleSideload's -unsigned.apk, or one signed
# with another key: its signature is replaced).
set -euo pipefail
IN="${1:?usage: tools/android/sideload-sign.sh APP.apk [OUT.apk]}"
OUT="${2:-${IN%.apk}-sideload.apk}"
HOST="${SUMMIT_SIGNING_HOST:-airos-summit}"
[ -f "$IN" ] || { echo "sideload-sign: no $IN" >&2; exit 1; }
HERE="$(cd "$(dirname "$0")" && pwd)"

dir="$(ssh "$HOST" 'cd / && sudo -u ghrunner mktemp -d /tmp/sideload-sign.XXXXXX')"
trap 'ssh "$HOST" "cd / && sudo find $dir -delete"' EXIT
ssh "$HOST" "sudo -u ghrunner tee $dir/ci-sign.sh > /dev/null" < "$HERE/ci-sign.sh"
ssh "$HOST" "sudo -u ghrunner tee $dir/summit-local-release-unsigned.apk > /dev/null" < "$IN"
ssh "$HOST" "cd / && sudo -u ghrunner env ANDROID_HOME=/data2/android/sdk PATH=/data2/android/jdk/bin:/usr/bin:/bin \
    SUMMIT_SIGNING_DIR=/data2/signing bash $dir/ci-sign.sh sideload $dir"
ssh "$HOST" "sudo cat $dir/summit-local-release.apk" > "$OUT"
echo "sideload-sign: $OUT"
