#!/bin/bash
# Signs what tools/android/ci-build-apk.sh left in OUT_DIR (#482):
#
#   tools/android/ci-sign.sh bundle OUT_DIR
#       summit-release-unsigned.aab -> summit-release.aab, with Summit's Play
#       upload key (jarsigner, as Play wants bundles signed; Play App Signing
#       re-signs what the store installs with Google's app signing key). In
#       CI on a GitHub-hosted runner, the key from the repository's secrets:
#         SUMMIT_UPLOAD_KEYSTORE           the keystore (PKCS12), base64; or
#         SUMMIT_UPLOAD_KEYSTORE_FILE      its path
#         SUMMIT_UPLOAD_KEYSTORE_PASSWORD  its password
#         SUMMIT_UPLOAD_KEY_ALIAS          the key's alias
#         SUMMIT_UPLOAD_KEY_PASSWORD       the key's password (default: the keystore's)
#
#   tools/android/ci-sign.sh sideload OUT_DIR
#       summit-<abi>-release-unsigned.apk -> summit-<abi>-release.apk
#       (zipaligned for 16 KB pages), with the side-load key and its v3
#       rotation lineage from the key store SUMMIT_SIGNING_DIR (CI: the build
#       server's /data2/signing: summit-sideload.p12, .pass, .lineage; its
#       README says what each is). APK Signature Scheme v3 only (minSdk 33):
#       the lineage lets installs from APKs signed with the upload key (until
#       Dec 2026) take these as updates, without the upload key.
#
# Both use a named version of the SDK's build tools (SUMMIT_BUILD_TOOLS_VERSION,
# 36.0.0) under ANDROID_HOME, never "the newest" of a shared SDK. Without a key
# the files stay unsigned, and the script says so.
set -euo pipefail

MODE="${1:?usage: ci-sign.sh bundle|sideload OUT_DIR}"
OUT="${2:?usage: ci-sign.sh bundle|sideload OUT_DIR}"
SUMMIT_BUILD_TOOLS_VERSION="${SUMMIT_BUILD_TOOLS_VERSION:-36.0.0}"
BUILD_TOOLS="${ANDROID_HOME:?}/build-tools/$SUMMIT_BUILD_TOOLS_VERSION"
[ -x "$BUILD_TOOLS/apksigner" ] || { echo "ci-sign: no build tools $SUMMIT_BUILD_TOOLS_VERSION in $ANDROID_HOME" >&2; exit 1; }
shopt -s nullglob

# The side-load key's certificate and the upload key's (the lineage's first),
# so a wrong keystore or lineage is never published.
SIDELOAD_CERT=a882957347b8cb4d579c68b84fa7f1d348d20543b1c8aa1f78633d4f90f8e458
UPLOAD_CERT=f363ff5b7b58cc4f37a0bc84b3f687aeb8fc6c471b87d596f2bdd13f0979a009

case "$MODE" in
bundle)
    if [ -z "${SUMMIT_UPLOAD_KEYSTORE:-}" ] && [ -z "${SUMMIT_UPLOAD_KEYSTORE_FILE:-}" ]; then
        echo "ci-sign: no upload key (SUMMIT_UPLOAD_KEYSTORE): the bundle stays unsigned"
        exit 0
    fi
    : "${SUMMIT_UPLOAD_KEYSTORE_PASSWORD:?}" "${SUMMIT_UPLOAD_KEY_ALIAS:?}"
    export SUMMIT_UPLOAD_KEY_PASSWORD="${SUMMIT_UPLOAD_KEY_PASSWORD:-$SUMMIT_UPLOAD_KEYSTORE_PASSWORD}"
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
    for unsigned in "$OUT"/summit-release-unsigned.aab; do
        signed="$OUT/summit-release.aab"
        jarsigner -keystore "$keystore" -storepass:env SUMMIT_UPLOAD_KEYSTORE_PASSWORD \
            -keypass:env SUMMIT_UPLOAD_KEY_PASSWORD -signedjar "$signed" "$unsigned" "$SUMMIT_UPLOAD_KEY_ALIAS" > /dev/null
        jarsigner -verify "$signed" > /dev/null
        rm -f "$unsigned"
        echo "ci-sign: $(basename "$signed")"
    done
    ;;
sideload)
    KEYS="${SUMMIT_SIGNING_DIR:-}"
    if [ -z "$KEYS" ]; then
        echo "ci-sign: no key store (SUMMIT_SIGNING_DIR): the APKs stay unsigned"
        exit 0
    fi
    for f in summit-sideload.p12 summit-sideload.pass summit-sideload.lineage; do
        [ -r "$KEYS/$f" ] || { echo "ci-sign: no $KEYS/$f" >&2; exit 1; }
    done
    for unsigned in "$OUT"/summit-*-release-unsigned.apk; do
        signed="${unsigned%-unsigned.apk}.apk"
        aligned="$(mktemp "$OUT/aligned.XXXXXX.apk")"
        "$BUILD_TOOLS/zipalign" -P 16 -f 4 "$unsigned" "$aligned"
        "$BUILD_TOOLS/apksigner" sign --ks "$KEYS/summit-sideload.p12" --ks-key-alias sideload \
            --ks-pass "file:$KEYS/summit-sideload.pass" --lineage "$KEYS/summit-sideload.lineage" \
            --rotation-min-sdk-version 33 --v1-signing-enabled false --v2-signing-enabled false \
            --out "$signed" "$aligned"
        rm -f "$aligned" "$signed.idsig"
        certs="$("$BUILD_TOOLS/apksigner" verify -v --print-certs "$signed")"
        grep -q "Signer #1 certificate SHA-256 digest: $SIDELOAD_CERT" <<< "$certs" \
            || { echo "ci-sign: $(basename "$signed") is not signed with the side-load key" >&2; exit 1; }
        "$BUILD_TOOLS/apksigner" lineage --in "$signed" --print-certs | grep -q "$UPLOAD_CERT" \
            || { echo "ci-sign: $(basename "$signed") has no lineage from the upload key" >&2; exit 1; }
        rm -f "$unsigned"
        echo "ci-sign: $(basename "$signed")"
    done
    ;;
*)
    echo "usage: ci-sign.sh bundle|sideload OUT_DIR" >&2
    exit 2
    ;;
esac
