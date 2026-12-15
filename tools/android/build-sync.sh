#!/bin/bash
# Like Tor, the helper is an executable installed in nativeLibraryDir.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_android_arch "${1:?usage: tools/android/build-sync.sh x86_64|arm64}"
main="$SUMMIT_REPO/android/app/src/main"
mkdir -p "$main/assets"
export SUMMIT_RCLONE_CACHE="${SUMMIT_RCLONE_CACHE:-$SUMMIT_ANDROID_ROOT/rclone}"
export SUMMIT_ANDROID_NDK="${SUMMIT_ANDROID_NDK:-$SUMMIT_CERBERO_HOME/android-ndk-29}"
export SUMMIT_GO="${SUMMIT_GO:-${SUMMIT_ANDROID_GO:-}}"
export SUMMIT_SYNC_NOTICES="$main/assets/summit-rclone-notices.txt"
exec "$SUMMIT_REPO/tools/sync/build-rclone.sh" android "$SUMMIT_ARCH" "$main/jniLibs/$ANDROID_ABI/libsummit_rclone.so"
