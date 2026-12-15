#!/bin/bash
# Run on the Linux host. Go cross-compiles both targets without a sysroot.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_linux_arch "${1:?usage: tools/linux/build-sync.sh x86_64|arm64}"
export SUMMIT_RCLONE_CACHE="${SUMMIT_RCLONE_CACHE:-$SUMMIT_LINUX_ROOT/rclone}"
exec "$SUMMIT_REPO/tools/sync/build-rclone.sh" linux "$SUMMIT_ARCH" "$SUMMIT_APP_BUILD/summit-rclone"
