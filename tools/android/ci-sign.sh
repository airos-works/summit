#!/bin/bash
# Signs the release APKs and the app bundle that tools/android/ci-build-apk.sh left
# in OUT_DIR with Summit's upload key (Play App Signing: Google re-signs what is
# installed from the store with the app signing key; this key only proves the
# upload is ours).
#
#   tools/android/ci-sign.sh OUT_DIR
#
# Environment (CI: the repository's secrets):
#   SUMMIT_UPLOAD_KEYSTORE           the keystore (PKCS12), base64; or
#   SUMMIT_UPLOAD_KEYSTORE_FILE      its path
#   SUMMIT_UPLOAD_KEYSTORE_PASSWORD  its password
#   SUMMIT_UPLOAD_KEY_ALIAS          the key's alias
#   SUMMIT_UPLOAD_KEY_PASSWORD       the key's password (default: the keystore's)
#
# summit-<abi>-release-unsigned.apk becomes summit-<abi>-release.apk (zipaligned,
# APK signature schemes v2/v3), summit-release-unsigned.aab becomes
# summit-release.aab (jarsigner, as Play wants bundles signed). Without a key the
# unsigned files stay as they are, and the script says so.
set -euo pipefail

OUT="${1:?output directory}"
if [ -z "${SUMMIT_UPLOAD_KEYSTORE:-}" ] && [ -z "${SUMMIT_UPLOAD_KEYSTORE_FILE:-}" ]; then
    echo "ci-sign: no upload key (SUMMIT_UPLOAD_KEYSTORE): release files stay unsigned"
    exit 0
fi
: "${SUMMIT_UPLOAD_KEYSTORE_PASSWORD:?}" "${SUMMIT_UPLOAD_KEY_ALIAS:?}"
export SUMMIT_UPLOAD_KEY_PASSWORD="${SUMMIT_UPLOAD_KEY_PASSWORD:-$SUMMIT_UPLOAD_KEYSTORE_PASSWORD}"

# A named version of the SDK's build tools (#482), not whatever is newest in
# a shared SDK (CI installs it with sdkmanager before signing).
SUMMIT_BUILD_TOOLS_VERSION="${SUMMIT_BUILD_TOOLS_VERSION:-36.0.0}"
BUILD_TOOLS="${ANDROID_HOME:?}/build-tools/$SUMMIT_BUILD_TOOLS_VERSION"
[ -x "$BUILD_TOOLS/apksigner" ] || { echo "ci-sign: no build tools $SUMMIT_BUILD_TOOLS_VERSION in $ANDROID_HOME" >&2; exit 1; }

keystore="${SUMMIT_UPLOAD_KEYSTORE_FILE:-}"
cleanup() { :; }
if [ -z "$keystore" ]; then
    # Only in this run's temporary directory, gone when the script ends.
    keystore="$(mktemp "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/summit-upload.XXXXXX")"
    chmod 600 "$keystore"
    cleanup() { rm -f "$keystore"; }
    printf '%s' "$SUMMIT_UPLOAD_KEYSTORE" | base64 -d > "$keystore"
fi
trap cleanup EXIT

shopt -s nullglob
for unsigned in "$OUT"/summit-*-release-unsigned.apk; do
    signed="${unsigned%-unsigned.apk}.apk"
    aligned="$(mktemp "$OUT/aligned.XXXXXX.apk")"
    "$BUILD_TOOLS/zipalign" -P 16 -f 4 "$unsigned" "$aligned"
    "$BUILD_TOOLS/apksigner" sign --ks "$keystore" --ks-key-alias "$SUMMIT_UPLOAD_KEY_ALIAS" \
        --ks-pass env:SUMMIT_UPLOAD_KEYSTORE_PASSWORD --key-pass env:SUMMIT_UPLOAD_KEY_PASSWORD \
        --out "$signed" "$aligned"
    rm -f "$aligned" "$signed.idsig"
    "$BUILD_TOOLS/apksigner" verify "$signed"
    rm -f "$unsigned"
    echo "ci-sign: $(basename "$signed")"
done
for unsigned in "$OUT"/summit-release-unsigned.aab; do
    signed="$OUT/summit-release.aab"
    jarsigner -keystore "$keystore" -storepass:env SUMMIT_UPLOAD_KEYSTORE_PASSWORD \
        -keypass:env SUMMIT_UPLOAD_KEY_PASSWORD -signedjar "$signed" "$unsigned" "$SUMMIT_UPLOAD_KEY_ALIAS" > /dev/null
    jarsigner -verify "$signed" > /dev/null
    rm -f "$unsigned"
    echo "ci-sign: $(basename "$signed")"
done
